/* ZERO-OS — C bridge over the vendored Felucca-Engines ANALOG / PHASE / LOFI /
 * TRIO / NOISE / WHEEL cores. Compiled as one C99 translation unit: host
 * definitions first, then the generated 44.1 kHz tables, the engine interface,
 * dsp.c and the six engine sources (the order the upstream README requires).
 * All engine functions are static; the only externally visible symbols are the
 * fe_* API.
 *
 * Instance-local state: the vendored engine sources only ever touch the
 * `track_t* t` passed to them, so no file-scope "current instance" pointer
 * exists — every API call works on the `inst` argument, and two instances
 * never share state. WHEEL's drawbar/rotor and per-voice state (file-scope in
 * upstream) live in each instance's track_t via the attributed adaptation in
 * third_party/felucca-engines/src/eng_wheel_state.h; the vendored eng_wheel.c
 * renders bit-identically to upstream (checked against tests/golden.txt).
 */
#include "felucca_bridge.h"

#include <stdlib.h>
#include <string.h>

#define NVOICE FE_NVOICE
#define NPART 1

#include "../../../third_party/felucca-engines/fe_tables_44100.h"
#include "../../../third_party/felucca-engines/src/felucca_engine.h"
#include "../../../third_party/felucca-engines/src/eng_wheel_state.h"

enum { P_ATK, P_DEC, P_SUS, P_REL, P_FTYPE, P_E0, P_E1, P_E2, P_E3, P_E4, P_E5, P_E6, P_E7, P_COUNT };

typedef struct track {
    int16_t p[P_COUNT];
    voice_t v[NVOICE];
    drw_trk_t wheel;            /* WHEEL per-part state (instance-local adaptation) */
    drw_vc_t wheel_v[NVOICE];   /* WHEEL per-voice state */
} track_t;

typedef struct fe_inst {
    track_t trk[NPART];
    uint32_t vage;
    int engine;                 /* FE_ENGINE_* */
    int32_t last_amp[NVOICE];   /* env Q15 at the previous block, per voice */
    int32_t acc[CTL];           /* partial-quantum accumulator */
    uint32_t acc_fill;
    int32_t pitch16_cur[NVOICE];/* glide state (1/16 st) */
} fe_inst_t;

#include "../../../third_party/felucca-engines/src/dsp.c"
#include "../../../third_party/felucca-engines/src/eng_analog.c"
#include "../../../third_party/felucca-engines/src/eng_phase.c"
#include "../../../third_party/felucca-engines/src/eng_lofi.c"
#include "../../../third_party/felucca-engines/src/eng_trio.c"
#include "../../../third_party/felucca-engines/src/eng_noise.c"
#include "../../../third_party/felucca-engines/src/eng_wheel.c"

static const engine_t* const FE_ENGINES[FE_ENGINE_COUNT] = {
    &ENG_ANALOG, &ENG_PHASE, &ENG_LOFI, &ENG_TRIO, &ENG_NOISE, &ENG_WHEEL,
};

static const engine_t* fe_engine(int e)
{
    if (e < 0 || e >= FE_ENGINE_COUNT)
        return 0;
    return FE_ENGINES[e];
}

fe_inst_t* fe_create(void)
{
    fe_inst_t* inst = (fe_inst_t*)calloc(1, sizeof(fe_inst_t));
    if (!inst)
        return 0;
    inst->engine = FE_ENGINE_ANALOG;
    /* defaults: the ANALOG EDIT defaults + middle envelope; fe_select_engine
     * applies the selected engine's own defaults */
    const engine_t* ea = &ENG_ANALOG;
    int k;
    for (k = 0; k < 8; k++)
        inst->trk[0].p[P_E0 + k] = ea->edit[k].def;
    inst->trk[0].p[P_ATK] = 8;
    inst->trk[0].p[P_DEC] = 40;
    inst->trk[0].p[P_SUS] = 100;
    inst->trk[0].p[P_REL] = 40;
    inst->trk[0].p[P_FTYPE] = 0;
    return inst;
}

void fe_destroy(fe_inst_t* inst) { free(inst); }

void fe_select_engine(fe_inst_t* inst, int engine)
{
    const engine_t* e;
    int k;
    if (!inst || engine < 0 || engine >= FE_ENGINE_COUNT)
        return;
    e = fe_engine(engine);
    if (!e)
        return;
    inst->engine = engine;
    /* Each ZERO-OS engine id owns a dedicated instance, so a select happens
     * once before any user value: load the selected engine's EDIT defaults. */
    for (k = 0; k < 8; k++)
        inst->trk[0].p[P_E0 + k] = e->edit[k].def;
    inst->trk[0].p[P_FTYPE] = 0;
}

static void fe_voice_on(fe_inst_t* inst, int slot, uint8_t note, uint8_t vel, int32_t fine)
{
    track_t* t = &inst->trk[0];
    const engine_t* e = fe_engine(inst->engine);
    voice_t* v = &t->v[slot];
    int sounding = v->active && v->stage != 0;
    uint32_t ph0 = v->ph[0], ph1 = v->ph[1], ph2 = v->ph[2];
    int32_t s[8];
    memcpy(s, v->s, sizeof s);
    v->note = note;
    v->vel = vel;
    v->mvel = vel;
    v->gate = 1;
    v->active = 1;
    v->stage = 1;
    v->age = ++inst->vage;
    v->pitch16 = v->pitch_cur = (int32_t)note * 16;
    inst->pitch16_cur[slot] = (int32_t)note * 16;
    v->fine = fine;
    if (!sounding)
        v->env = v->env_out = 0;
    e->note_on(t, v);
    if (sounding) { /* retrigger keeps phases and the engine's keep slots */
        uint32_t k;
        v->ph[0] = ph0;
        v->ph[1] = ph1;
        v->ph[2] = ph2;
        for (k = 0; k < 8u; k++)
            if (k != 2u && k != 3u && (e->keep >> k & 1u))
                v->s[k] = s[k];
    }
}

void fe_note_on(fe_inst_t* inst, int slot, uint8_t note, uint8_t vel, int32_t fine)
{
    if (!inst || slot < 0 || slot >= NVOICE)
        return;
    fe_voice_on(inst, slot, note, vel, fine);
}

void fe_note_off(fe_inst_t* inst, int slot)
{
    if (!inst || slot < 0 || slot >= NVOICE)
        return;
    voice_t* v = &inst->trk[0].v[slot];
    v->gate = 0;
    if (v->active && v->stage != 3)
        v->stage = 3;
}

void fe_panic(fe_inst_t* inst)
{
    int k;
    if (!inst)
        return;
    for (k = 0; k < NVOICE; k++) {
        voice_t* v = &inst->trk[0].v[k];
        v->active = 0;
        v->gate = 0;
        v->stage = 0;
        v->env = 0;
        v->env_out = 0;
        memset(v->s, 0, sizeof v->s);
        inst->last_amp[k] = 0;
        inst->pitch16_cur[k] = 0;
    }
    inst->acc_fill = 0;
}

void fe_set_param(fe_inst_t* inst, int pidx, int16_t value)
{
    if (!inst || pidx < 0 || pidx >= P_COUNT)
        return;
    inst->trk[0].p[pidx] = value;
}

int16_t fe_get_param(const fe_inst_t* inst, int pidx)
{
    if (!inst || pidx < 0 || pidx >= P_COUNT)
        return 0;
    return inst->trk[0].p[pidx];
}

/* block-rate ADSR, once per 32-sample block; returns env Q15 and ends the
 * voice when the release is done. Times come from P_ATK/P_DEC/P_SUS/P_REL
 * (0..127) mapped to blocks. */
static int32_t fe_env_tick(fe_inst_t* inst, voice_t* v)
{
    int32_t sus;
    if (!v->active)
        return 0;
    sus = ((int32_t)inst->trk[0].p[P_SUS] * (1 << 24)) / 127;
    switch (v->stage) {
    case 1: { /* attack: 1 .. 513 blocks */
        int32_t blocks = 1 + inst->trk[0].p[P_ATK] * 4;
        v->env += (int32_t)((1ll << 24) / blocks);
        if (v->env >= (1 << 24)) {
            v->env = 1 << 24;
            v->stage = 2;
        }
        break;
    }
    case 2: { /* decay towards sustain; P_DEC 0..127 -> 1..509 blocks, like
               * attack/release: higher DEC = longer decay to the sustain level */
        int32_t blocks = 1 + inst->trk[0].p[P_DEC] * 4;
        int32_t d = v->env - sus;
        v->env -= d / blocks;
        if ((d > 0 && v->env <= sus) || (d < 0 && v->env >= sus))
            v->env = sus; /* sustain held in stage 2 */
        break;
    }
    case 3: { /* release: 1 .. 513 blocks to (near) zero */
        int32_t blocks = 1 + inst->trk[0].p[P_REL] * 4;
        v->env -= (1 << 24) / blocks; /* linear release: zero in ~blocks blocks */
        if (v->env < (1 << 24) / 1000) {
            v->env = 0;
            v->stage = 0;
            v->active = 0;
        }
        break;
    }
    default:
        break;
    }
    return v->env >> 9; /* Q15 */
}

uint32_t fe_active_voices(const fe_inst_t* inst)
{
    uint32_t n = 0;
    int k;
    if (!inst)
        return 0;
    for (k = 0; k < NVOICE; k++)
        if (inst->trk[0].v[k].active)
            ++n;
    return n;
}

/* render one full CTL chunk into out; the chunk is then normalized in fixed
 * point so the sounding-voice sum peaks near 0.9 regardless of how many
 * voices are active — and identically for every caller block size, because
 * normalization happens per 32-frame quantum, not per caller block. */
static void fe_render_chunk(fe_inst_t* inst, int32_t* out, int32_t bend16, int32_t cutoff_mod,
                            int32_t shape_mod)
{
    track_t* t = &inst->trk[0];
    const engine_t* e = fe_engine(inst->engine);
    uint32_t k, act = 0;
    if (e->block)
        e->block(t);
    memset(out, 0, CTL * sizeof(int32_t));
    for (k = 0; k < NVOICE; k++) {
        voice_t* v = &t->v[k];
        vmod_t m;
        int32_t a, base;
        if (!v->active)
            continue;
        ++act;
        a = fe_env_tick(inst, v);
        if (e->amp)
            /* LOFI's stepped envelope: replaces the ADSR curve as the voice
             * amplitude and may end the voice itself (one-shot decay done) */
            a = e->amp(t, v, a);
        if (!v->active)
            continue;
        a = (int32_t)(((int64_t)a * v->vel) / 127); /* velocity -> level */
        if (!v->active)
            continue;
        v->pitch16 = (int32_t)v->note * 16 + bend16;
        inst->pitch16_cur[k] = v->pitch16;
        base = pitch_inc((uint32_t)clamp(v->pitch16, 0, 2047));
        memset(&m, 0, sizeof m);
        m.pitch16 = v->pitch16;
        m.inc = base + (uint32_t)((int32_t)(base >> 12) * v->fine);
        m.fine = v->fine;
        m.amp0 = inst->last_amp[k];
        m.amp1 = a;
        m.envq15 = a;
        m.cutoff = cutoff_mod;
        m.shape = (64 << 8) + shape_mod;
        inst->last_amp[k] = a;
        e->render(t, v, out, CTL, &m);
    }
    if (act) {
        /* One voice peaks near 2*VOICE_FS = 48000 (Q15-ish). Scale the chunk
         * sum so `act` voices peak near 0.9 * 32768:
         *   gain(Q15) = 0.9 * 32768^2 / 48000 / act = 20132 / act
         * applied as out[i] = (out[i] * gain) >> 15. */
        int32_t gain = (int32_t)(20132ll / act); /* Q15 */
        uint32_t i;
        for (i = 0; i < CTL; i++)
            out[i] = (int32_t)(((int64_t)out[i] * gain) >> 15);
    }
}

uint32_t fe_render(fe_inst_t* inst, int32_t* out, uint32_t n, int32_t bend16, int32_t cutoff_mod,
                   int32_t shape_mod)
{
    uint32_t done = 0, act;
    if (!inst || !out)
        return 0;
    act = fe_active_voices(inst);
    while (done < n) {
        uint32_t space = CTL - inst->acc_fill;
        uint32_t take = n - done < space ? n - done : space;
        uint32_t i;
        if (inst->acc_fill == 0 && take == CTL) {
            fe_render_chunk(inst, out + done, bend16, cutoff_mod, shape_mod);
            done += CTL;
            continue;
        }
        /* buffer into the 32-frame quantum, preserving control timing */
        if (inst->acc_fill == 0)
            fe_render_chunk(inst, inst->acc, bend16, cutoff_mod, shape_mod);
        for (i = 0; i < take; i++)
            out[done + i] += inst->acc[inst->acc_fill + i];
        inst->acc_fill += take;
        done += take;
        if (inst->acc_fill == CTL)
            inst->acc_fill = 0;
    }
    return act;
}

void fe_edit_desc(int engine, int idx, const char** label, int16_t* min, int16_t* max, int16_t* def)
{
    const engine_t* e = fe_engine(engine);
    if (!e || idx < 0 || idx > 7) {
        *label = 0;
        return;
    }
    *label = e->edit[idx].label;
    *min = e->edit[idx].min;
    *max = e->edit[idx].max;
    *def = e->edit[idx].def;
}

int fe_edit_fmt(int engine, int idx)
{
    const engine_t* e = fe_engine(engine);
    if (!e || idx < 0 || idx > 7)
        return -1;
    return e->edit[idx].fmt;
}

int fe_edit_is_enum(int engine, int idx)
{
    return fe_edit_fmt(engine, idx) == F_ENUM;
}

const char* const* fe_edit_names(int engine, int idx)
{
    const engine_t* e = fe_engine(engine);
    if (!e || idx < 0 || idx > 7)
        return 0;
    return e->edit[idx].names;
}

const char* fe_engine_name(int engine)
{
    const engine_t* e = fe_engine(engine);
    return e ? e->name : 0;
}
