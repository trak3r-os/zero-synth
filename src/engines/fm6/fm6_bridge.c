/* ZERO-OS — original C bridge over the vendored FM6 core
 * (third_party/fm6-core/fm6_core.c, Apache-2.0). Compiled as one C99
 * translation unit: host definitions, the MIT Felucca-Engines 44.1 kHz SINE
 * table, our generated FM6 tables, then the upstream core. All core functions
 * are static; the only externally visible symbols are the fm6_* API.
 *
 * Instance-local state: the core keeps its mutable fm6_bus scratch on the
 * stack of fm6_core_render() (FELUCCA_CPU2 = 0 keeps the .bss buffer off), and
 * every note/LFO state lives in the fm6_inst passed to each call, so two
 * instances never share state.
 */
#include "fm6_bridge.h"

#include <stdlib.h>
#include <string.h>

#define FELUCCA_CPU2 0

#include "../../../third_party/felucca-engines/fe_tables_44100.h" /* FS, CTL, SINE */
#include "../../../third_party/fm6-core/fm6_tables_44100.h"
#include "../../../third_party/fm6-core/fm6_core.c"

struct fm6_inst {
    uint8_t patch[FM6_PATCH_SIZE];
    fm6_note_t note[FM6_NVOICE];
    int32_t pitch16[FM6_NVOICE]; /* note pitch in 1/16 st, incl. transpose */
    uint8_t live[FM6_NVOICE];
    fm6_lfo_t lfo;
    int32_t acc[CTL];            /* partial-quantum accumulator */
    uint32_t acc_fill;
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
        op[FM6_FP_L1] = 99; op[FM6_FP_L2] = 99; op[FM6_FP_L3] = 70; op[FM6_FP_L4] = 0;
        op[FM6_FP_BP] = 60;
        op[FM6_FP_KVS] = 2;
        op[FM6_FP_OL] = k == 0 ? 99 : 60; /* op 0 (the sixth) is the default carrier */
        op[FM6_FP_FC] = 1;                /* ratio 1.00 */
        op[FM6_FP_DET] = 7;               /* detune center */
    }
    inst->patch[FM6_FP_ALG] = 0;          /* single carrier with feedback path */
    inst->patch[FM6_FP_FB] = 3;
    inst->patch[FM6_FP_OKS] = 1;
    inst->patch[FM6_FP_LFS] = 30;
    inst->patch[FM6_FP_TRNSP] = 60;
    /* pitch envelope: level 50 is the center (PENV_TAB[50] = 0, no offset);
     * level 0 would be -128 units = four octaves down */
    inst->patch[FM6_FP_PR1] = 50; inst->patch[FM6_FP_PR2] = 50;
    inst->patch[FM6_FP_PR3] = 50; inst->patch[FM6_FP_PR4] = 50;
    inst->patch[FM6_FP_PL1] = 50; inst->patch[FM6_FP_PL2] = 50;
    inst->patch[FM6_FP_PL3] = 50; inst->patch[FM6_FP_PL4] = 50;
    memcpy(inst->patch + FM6_FP_NAME, "INIT VOICE", 10);
    fm6_lfo_reset(&inst->lfo, inst->patch);
}

uint8_t fm6_patch_get(const fm6_inst_t* inst, int byte)
{
    if (byte < 0 || byte >= FM6_PATCH_SIZE)
        return 0;
    return inst->patch[byte];
}

void fm6_patch_set(fm6_inst_t* inst, int byte, uint8_t value)
{
    if (byte < 0 || byte >= FM6_PATCH_SIZE)
        return;
    inst->patch[byte] = value;
    if (byte >= FM6_FP_LFS && byte <= FM6_FP_LPMS) /* LFO section: re-derive the rate */
        fm6_lfo_reset(&inst->lfo, inst->patch);
}

void fm6_note_on(fm6_inst_t* inst, int slot, uint8_t note, uint8_t vel, int32_t pitch16)
{
    fm6_note_t* n;
    if (!inst || slot < 0 || slot >= FM6_NVOICE)
        return;
    n = &inst->note[slot];
    inst->pitch16[slot] = pitch16;
    fm6_lfo_reset(&inst->lfo, inst->patch);
    fm6_lfo_key(&inst->lfo); /* key sync */
    fm6_note_init(n, inst->patch, note, vel, inst->live[slot] ? 0 : 1);
    fm6_note_key(n, inst->patch, 1);
    inst->live[slot] = 1;
}

void fm6_note_off(fm6_inst_t* inst, int slot)
{
    if (!inst || slot < 0 || slot >= FM6_NVOICE || !inst->live[slot])
        return;
    fm6_note_key(&inst->note[slot], inst->patch, 0);
}

void fm6_panic(fm6_inst_t* inst)
{
    uint32_t k;
    if (!inst)
        return;
    for (k = 0; k < FM6_NVOICE; k++)
        inst->live[k] = 0;
    inst->acc_fill = 0;
}

/* One 32-sample control quantum into out (Q24, adds). */
static void fm6_render_quantum(fm6_inst_t* inst, int32_t* out, int32_t bend16)
{
    int32_t lfo_val = fm6_lfo_sample(&inst->lfo);
    int32_t lfo_delay = fm6_lfo_delay(&inst->lfo);
    uint32_t alg = inst->patch[FM6_FP_ALG];
    int32_t fb = inst->patch[FM6_FP_FB];
    int32_t dt[6] = {0, 0, 0, 0, 0, 0};
    uint32_t k, i;
    for (k = 0; k < FM6_NVOICE; k++) {
        int32_t tmp[CTL];
        int32_t logfreq;
        if (!inst->live[k])
            continue;
        logfreq = fm6_note_logfreq(inst->pitch16[k] + bend16, 0);
        if (fm6_note_compute(&inst->note[k], inst->patch, tmp, lfo_val, lfo_delay,
                             logfreq, alg, fb, dt, 0)) {
            for (i = 0; i < CTL; i++)
                out[i] += tmp[i];
        }
        if (fm6_note_done(&inst->note[k], inst->patch, alg))
            inst->live[k] = 0;
    }
}

uint32_t fm6_render(fm6_inst_t* inst, int32_t* out, uint32_t n, int32_t bend16)
{
    uint32_t done = 0, voices = 0, k;
    if (!inst || !out)
        return 0;
    for (k = 0; k < FM6_NVOICE; k++)
        if (inst->live[k])
            voices++;
    while (done < n) {
        uint32_t take, i;
        if (inst->acc_fill == 0) { /* start a fresh 32-sample quantum */
            memset(inst->acc, 0, sizeof inst->acc);
            fm6_render_quantum(inst, inst->acc, bend16);
        }
        take = n - done;
        if (take > CTL - inst->acc_fill)
            take = CTL - inst->acc_fill;
        for (i = 0; i < take; i++)
            out[done + i] += inst->acc[inst->acc_fill + i];
        inst->acc_fill += take;
        if (inst->acc_fill == CTL)
            inst->acc_fill = 0;
        done += take;
    }
    return voices;
}

uint32_t fm6_active_voices(const fm6_inst_t* inst)
{
    uint32_t k, v = 0;
    if (!inst)
        return 0;
    for (k = 0; k < FM6_NVOICE; k++)
        if (inst->live[k])
            v++;
    return v;
}
