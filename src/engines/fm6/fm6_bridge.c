/* ZERO-OS — original C bridge over the vendored FM6 core
 * (third_party/fm6-core/fm6_core.c, Apache-2.0). Compiled as one C99
 * translation unit: host definitions, the MIT Felucca-Engines 44.1 kHz SINE
 * table, our generated FM6 tables, then the upstream core. All core functions
 * are static; the only externally visible symbols are the fm6_* API.
 *
 * Instance-local state: FELUCCA_CPU2 = 1 makes the core keep its two operator
 * buses on the stack of fm6_core_render() (with 0 they are a static buffer
 * shared by every instance), and every note/LFO state lives in the fm6_inst
 * passed to each call, so two instances never share state.
 */
#include "fm6_bridge.h"

#include <stdlib.h>
#include <string.h>

#define FELUCCA_CPU2 1

#include "../../../third_party/felucca-engines/fe_tables_44100.h" /* FS, CTL, SINE */
#include "../../../third_party/fm6-core/fm6_tables_44100.h"
#include "../../../third_party/fm6-core/fm6_core.c"

#if FM6_QUANTUM != CTL
#error "FM6_QUANTUM must match the core's control block"
#endif

struct fm6_inst {
    uint8_t patch[FM6_PATCH_SIZE];
    fm6_note_t note[FM6_NVOICE][2]; /* [1] is the detuned double */
    fm6_lfo_t lfo[FM6_NVOICE];      /* per voice: LFO DELAY starts again for each key only */
    uint8_t key[FM6_NVOICE], vel[FM6_NVOICE];
    uint8_t live[FM6_NVOICE];
};

fm6_inst_t* fm6_create(void)
{
    fm6_inst_t* inst = (fm6_inst_t*)calloc(1, sizeof(fm6_inst_t));
    if (inst)
        fm6_load_default_patch(inst);
    return inst;
}

void fm6_destroy(fm6_inst_t* inst) { free(inst); }

void fm6_load_default_patch(fm6_inst_t* inst)
{
    uint32_t k;
    memset(inst->patch, 0, sizeof inst->patch);
    for (k = 0; k < 6u; k++) {
        uint8_t* op = inst->patch + k * FM6_FP_OP;
        op[FM6_FP_R1] = 90; op[FM6_FP_R2] = 40; op[FM6_FP_R3] = 40; op[FM6_FP_R4] = 50;
        op[FM6_FP_L1] = 99; op[FM6_FP_L2] = 70; op[FM6_FP_L3] = 70; op[FM6_FP_L4] = 0;
        op[FM6_FP_BP] = 60;
        op[FM6_FP_AMS] = 1;
        op[FM6_FP_KVS] = 3;
        op[FM6_FP_OL] = 80;
        op[FM6_FP_FC] = 1;                /* ratio 1.00, see fm6_patch_set() */
        op[FM6_FP_DET] = 7;               /* detune center */
    }
    inst->patch[FM6_FP_FB] = 3;
    inst->patch[FM6_FP_OKS] = 1;
    inst->patch[FM6_FP_LFS] = 30;
    inst->patch[FM6_FP_LPMS] = 3;         /* 0 would disconnect the LFO from pitch */
    inst->patch[FM6_FP_LFW] = 4;          /* sine */
    inst->patch[FM6_FP_TRNSP] = 60;
    /* pitch envelope: level 50 is the center (PENV_TAB[50] = 0, no offset);
     * level 0 would be -128 units = four octaves down */
    inst->patch[FM6_FP_PR1] = 50; inst->patch[FM6_FP_PR2] = 50;
    inst->patch[FM6_FP_PR3] = 50; inst->patch[FM6_FP_PR4] = 50;
    inst->patch[FM6_FP_PL1] = 50; inst->patch[FM6_FP_PL2] = 50;
    inst->patch[FM6_FP_PL3] = 50; inst->patch[FM6_FP_PL4] = 50;
    memcpy(inst->patch + FM6_FP_NAME, "INIT VOICE", 10);
    for (k = 0; k < FM6_NVOICE; k++)
        fm6_lfo_reset(&inst->lfo[k], inst->patch);
}

uint8_t fm6_patch_get(const fm6_inst_t* inst, int byte)
{
    if (byte < 0 || byte >= FM6_PATCH_SIZE)
        return 0;
    return inst->patch[byte];
}

/* The output level (microsteps) of operator op for a key and velocity, as
 * fm6_note_init() computes it. */
static int32_t fm6_outlevel(const uint8_t* op, int32_t key, int32_t vel)
{
    int32_t ol = fm6_scaleout(op[FP_OL]) + fm6_scale_level(key, op);
    ol = (ol > 127 ? 127 : ol) << 5;
    ol += fm6_scale_vel(vel, op[FP_KVS]);
    return ol < 0 ? 0 : ol;
}

/* Move a sounding envelope to a new output level. Levels are logarithmic and
 * the output level is an offset, so shifting level and target is exact. */
static void fm6_env_shift(fm6_env_t* e, int32_t outlevel)
{
    const int32_t d = (outlevel - e->outlevel) * (1 << 16), low = 16 << 16;
    if (!d)
        return;
    e->outlevel = (int16_t)outlevel;
    e->level = e->level + d < low ? low : e->level + d;
    e->target = e->target + d < low ? low : e->target + d;
    e->rising = (uint8_t)(e->target > e->level);
}

void fm6_patch_set(fm6_inst_t* inst, int byte, uint8_t value)
{
    uint32_t v;
    if (byte < 0 || byte >= FM6_PATCH_SIZE || inst->patch[byte] == value)
        return;
    inst->patch[byte] = value;
    if (byte >= FM6_FP_LFS && byte <= FM6_FP_LPMS) { /* LFO section: re-derive the rate */
        for (v = 0; v < FM6_NVOICE; v++)
            fm6_lfo_reset(&inst->lfo[v], inst->patch);
    } else if (byte < 6 * FM6_FP_OP && byte % FM6_FP_OP == FM6_FP_OL) {
        const uint32_t k = (uint32_t)(byte / FM6_FP_OP);
        const uint8_t* op = inst->patch + k * FM6_FP_OP;
        for (v = 0; v < FM6_NVOICE; v++) {
            if (!inst->live[v])
                continue;
            fm6_env_shift(&inst->note[v][0].env[k], fm6_outlevel(op, inst->key[v], inst->vel[v]));
            fm6_env_shift(&inst->note[v][1].env[k], fm6_outlevel(op, inst->key[v], inst->vel[v]));
        }
    }
}

uint32_t fm6_carrier_mask(uint32_t alg) { return fm6_carriers(alg); }

void fm6_voice_on(fm6_inst_t* inst, int slot, uint8_t note, uint8_t vel)
{
    int fresh, i;
    if (!inst || slot < 0 || slot >= FM6_NVOICE)
        return;
    fresh = !inst->live[slot];
    fm6_lfo_key(&inst->lfo[slot]); /* restarts the delay; the phase only with key sync on */
    for (i = 0; i < 2; i++) {
        fm6_note_init(&inst->note[slot][i], inst->patch, note, vel, fresh);
        fm6_note_key(&inst->note[slot][i], inst->patch, 1);
    }
    inst->key[slot] = note;
    inst->vel[slot] = vel;
    inst->live[slot] = 1;
}

void fm6_voice_off(fm6_inst_t* inst, int slot)
{
    if (!inst || slot < 0 || slot >= FM6_NVOICE || !inst->live[slot])
        return;
    fm6_note_key(&inst->note[slot][0], inst->patch, 0);
    fm6_note_key(&inst->note[slot][1], inst->patch, 0);
}

void fm6_voice_kill(fm6_inst_t* inst, int slot)
{
    if (inst && slot >= 0 && slot < FM6_NVOICE)
        inst->live[slot] = 0;
}

int fm6_voice_live(const fm6_inst_t* inst, int slot)
{
    return inst && slot >= 0 && slot < FM6_NVOICE && inst->live[slot];
}

void fm6_voice_render(fm6_inst_t* inst, int slot, int32_t* out, int32_t* out2, int32_t logfreq,
                      int32_t double_offset, const int32_t ratio[6], int32_t modlevel)
{
    fm6_note_t* n = inst->note[slot];
    const uint32_t alg = inst->patch[FM6_FP_ALG];
    const int32_t fb = inst->patch[FM6_FP_FB];
    const int32_t lfo = fm6_lfo_sample(&inst->lfo[slot]);
    const int32_t delay = fm6_lfo_delay(&inst->lfo[slot]);
    uint32_t k;
    /* Both notes run even without the double, so that switching it on in the
     * middle of a note finds its envelopes in the right place; without out2
     * only the envelopes advance. */
    if (!fm6_note_compute(&n[0], inst->patch, out, lfo, delay, logfreq, alg, fb, ratio, modlevel))
        memset(out, 0, FM6_QUANTUM * sizeof *out);
    if (out2) {
        if (!fm6_note_compute(&n[1], inst->patch, out2, lfo, delay, logfreq + double_offset, alg, fb, ratio, modlevel))
            memset(out2, 0, FM6_QUANTUM * sizeof *out2);
    } else {
        for (k = 0; k < 6u; k++) {
            n[1].env[k] = n[0].env[k];
            n[1].op[k] = n[0].op[k];
        }
        n[1].fb[0] = n[0].fb[0];
        n[1].fb[1] = n[0].fb[1];
    }
    if (fm6_note_done(&n[0], inst->patch, alg))
        inst->live[slot] = 0;
}
