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

struct fe_inst {
    track_t trk[NPART];
    uint32_t vage;
    int engine;                 /* FE_ENGINE_* */
    int32_t last_amp[NVOICE];   /* env Q15 at the previous block, per voice */
};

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

void fe_kill_slot(fe_inst_t* inst, int slot)
{
    voice_t* v;
    if (!inst || slot < 0 || slot >= NVOICE)
        return;
    v = &inst->trk[0].v[slot];
    v->active = 0;
    v->gate = 0;
    v->stage = 0;
    v->env = 0;
    v->env_out = 0;
    memset(v->ph, 0, sizeof v->ph);
    memset(v->s, 0, sizeof v->s);
    inst->last_amp[slot] = 0;
}

void fe_panic(fe_inst_t* inst)
{
    int k;
    for (k = 0; k < NVOICE; k++)
        fe_kill_slot(inst, k);
}

void fe_shift_phase(fe_inst_t* inst, int slot, uint32_t phase)
{
    voice_t* v;
    if (!inst || slot < 0 || slot >= NVOICE)
        return;
    v = &inst->trk[0].v[slot];
    v->ph[0] += phase;
    if (inst->engine == FE_ENGINE_NOISE)
        return; /* its other two words are a register and a filter state */
    v->ph[1] += phase;
    v->ph[2] += phase;
}

void fe_set_note(fe_inst_t* inst, int slot, uint8_t note)
{
    if (!inst || slot < 0 || slot >= NVOICE)
        return;
    inst->trk[0].v[slot].note = note;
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

int fe_slot_active(const fe_inst_t* inst, int slot)
{
    return inst && slot >= 0 && slot < NVOICE && inst->trk[0].v[slot].active;
}

void fe_begin_quantum(fe_inst_t* inst)
{
    const engine_t* e;
    if (!inst)
        return;
    e = fe_engine(inst->engine);
    if (e && e->block)
        e->block(&inst->trk[0]);
}

int fe_render_slot(fe_inst_t* inst, int slot, int32_t* out, const fe_mod_t* mod, int32_t amp[2])
{
    const engine_t* e;
    track_t* t;
    voice_t* v;
    vmod_t m;
    int32_t a;
    uint32_t base;
    amp[0] = amp[1] = 0;
    if (!inst || !fe_slot_active(inst, slot))
        return 0;
    e = fe_engine(inst->engine);
    t = &inst->trk[0];
    v = &t->v[slot];
    a = fe_env_tick(inst, v);
    if (e->amp)
        /* LOFI's stepped envelope: replaces the ADSR curve as the voice
         * amplitude and may end the voice itself (one-shot decay done) */
        a = e->amp(t, v, a);
    /* A voice that ends in this quantum still renders it, fading to zero. */
    a = v->active ? (int32_t)(((int64_t)a * v->vel) / 127) : 0;
    v->pitch16 = mod->pitch16;
    v->fine = mod->fine;
    base = pitch_inc((uint32_t)clamp(mod->pitch16, 0, 2047));
    memset(&m, 0, sizeof m);
    m.pitch16 = mod->pitch16;
    m.inc = base + (uint32_t)((int32_t)(base >> 12) * mod->fine);
    m.fine = mod->fine;
    m.amp0 = inst->last_amp[slot];
    m.amp1 = a;
    m.envq15 = v->active ? a : m.amp0; /* the timbre holds still while the last quantum fades */
    m.cutoff = mod->cutoff_mod;
    m.shape = (64 << 8) + mod->shape_mod;
    inst->last_amp[slot] = v->active ? a : 0;
    e->render(t, v, out, CTL, &m);
    amp[0] = m.amp0;
    amp[1] = a;
    return 1;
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

const char* fe_page_title(int engine, int page)
{
    const engine_t* e = fe_engine(engine);
    return e && page >= 0 && page < 2 ? e->page_title[page] : 0;
}

const char* fe_engine_name(int engine)
{
    const engine_t* e = fe_engine(engine);
    return e ? e->name : 0;
}
