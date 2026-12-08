/* ZERO-OS — original C bridge over the vendored physical-modeling DSP
 * (third_party/phys-dsp/phys_dsp.c, MIT). One C99 translation unit: the
 * upstream file is included here; all its functions are static, so the only
 * externally visible symbols are the phys_* API.
 *
 * Instance-local state: every voice keeps its own px_modal_t / px_string_t,
 * so two instances never share state. Per 32-sample block each sounding
 * voice gets px_*_block() (coefficients) then px_*_run() (samples).
 */
#include "phys_bridge.h"

#include <stdlib.h>
#include <string.h>

#include "../../../third_party/phys-dsp/phys_dsp.c"

#define PHYS_FS 44100
#define PHYS_BLK 32
#define PHYS_LOGF0 50857777 /* log2 of MIDI note 0's frequency, Q24 (as in the FM6 core) */

#define PHYS_REAP_PEAK 512

typedef struct phys_voice {
    px_modal_t modal;   /* MODAL and MEMB state */
    px_string_t string; /* STRING state (only one of the two is used per model) */
    int32_t pitch16;    /* 1/16 st, incl. transpose */
    uint8_t vel;
    uint8_t live;
    uint8_t bow;
    uint8_t quiet;      /* consecutive blocks below the silence floor */
} phys_voice_t;

struct phys_inst {
    phys_voice_t v[PHYS_NVOICE];
    int32_t p[PHYS_P_COUNT]; /* Q16 */
    int model;
    int32_t acc[PHYS_BLK];
    uint32_t acc_fill;
};

phys_inst_t* phys_create(void)
{
    phys_inst_t* inst = (phys_inst_t*)calloc(1, sizeof(phys_inst_t));
    if (!inst)
        return 0;
    inst->model = PHYS_MODEL_MODAL;
    /* defaults: a struck bar, medium brightness, medium decay */
    inst->p[PHYS_P_STRUCTURE] = 32768;
    inst->p[PHYS_P_BRIGHTNESS] = 39322;  /* 0.6 */
    inst->p[PHYS_P_DECAY] = 32768;       /* 0.5 */
    inst->p[PHYS_P_ACCENT] = 32768;
    inst->p[PHYS_P_POS] = 32768;         /* 0.5 */
    inst->p[PHYS_P_BOW] = 0;
    inst->p[PHYS_P_HARM] = 32768;        /* 0.5 */
    return inst;
}

void phys_destroy(phys_inst_t* inst) { free(inst); }

void phys_set_model(phys_inst_t* inst, int model)
{
    if (!inst || model < 0 || model >= PHYS_MODEL_COUNT)
        return;
    inst->model = model;
    phys_panic(inst);
}

int phys_model(const phys_inst_t* inst) { return inst ? inst->model : -1; }

void phys_set_param(phys_inst_t* inst, int pidx, int32_t value)
{
    if (!inst || pidx < 0 || pidx >= PHYS_P_COUNT)
        return;
    inst->p[pidx] = value < 0 ? 0 : value > 65536 ? 65536 : value;
}

int32_t phys_get_param(const phys_inst_t* inst, int pidx)
{
    if (!inst || pidx < 0 || pidx >= PHYS_P_COUNT)
        return 0;
    return inst->p[pidx];
}

/* log2 frequency (Q24) of a pitch in 1/16 st, then the cycles-per-sample
 * Q32 the DSP wants: f0 = 2^lf / FS * 2^32 = (exp2(lf) Q16) << 16 / FS. */
static uint32_t phys_f0(int32_t pitch16, int32_t bend16)
{
    int64_t lf = PHYS_LOGF0 + (int64_t)(pitch16 + bend16) * 87381; /* 2^24/192 per 1/16 st */
    uint32_t e = px_exp2((int32_t)(lf >> 8)); /* 2^lf, Q16 (octaves Q16 = lf Q24 >> 8) */
    return (uint32_t)(((uint64_t)e << 16) / PHYS_FS);
}

void phys_note_on(phys_inst_t* inst, int slot, int32_t pitch16, uint8_t vel)
{
    phys_voice_t* v;
    if (!inst || slot < 0 || slot >= PHYS_NVOICE)
        return;
    v = &inst->v[slot];
    v->pitch16 = pitch16;
    v->vel = vel;
    v->live = 1;
    v->quiet = 0;
    if (inst->model == PHYS_MODEL_STRING)
        v->string.trig = 1;
    else
        v->modal.trig = 1;
}

void phys_note_off(phys_inst_t* inst, int slot)
{
    if (inst && slot >= 0 && slot < PHYS_NVOICE)
        inst->v[slot].bow = 0;
}

void phys_set_bow(phys_inst_t* inst, int slot, int on)
{
    if (inst && slot >= 0 && slot < PHYS_NVOICE)
        inst->v[slot].bow = on ? 1 : 0;
}

void phys_panic(phys_inst_t* inst)
{
    uint32_t k;
    if (!inst)
        return;
    for (k = 0; k < PHYS_NVOICE; k++)
        inst->v[k].live = 0;
    inst->acc_fill = 0;
}

/* One 32-sample block into out (Q20, adds). */
static void phys_block(phys_inst_t* inst, int32_t* out, int32_t bend16)
{
    uint32_t k, i;
    int32_t structure = inst->p[PHYS_P_STRUCTURE];
    int32_t brightness = inst->p[PHYS_P_BRIGHTNESS];
    int32_t decay = inst->p[PHYS_P_DECAY];
    int32_t pos = inst->p[PHYS_P_POS];
    int32_t bowp = inst->p[PHYS_P_BOW];
    for (k = 0; k < PHYS_NVOICE; k++) {
        phys_voice_t* v = &inst->v[k];
        int32_t accent, peak = 0;
        uint32_t f0;
        if (!v->live)
            continue;
        f0 = phys_f0(v->pitch16, bend16);
        accent = inst->p[PHYS_P_ACCENT] + (int32_t)(((int64_t)v->vel * (65536 - inst->p[PHYS_P_ACCENT])) >> 8);
        if (inst->model == PHYS_MODEL_STRING) {
            px_string_blk_t B;
            int32_t aux[PHYS_BLK], vout[PHYS_BLK];
            int32_t bow = v->bow ? bowp : 0;
            px_string_block(&B, &v->string, f0, structure, brightness, decay, accent, bow, pos);
            px_string_excite(&B, &v->string, aux, PHYS_BLK);
            px_string_run(&B, &v->string, aux, vout, PHYS_BLK);
            for (i = 0; i < PHYS_BLK; i++) {
                out[i] += vout[i];
                int32_t a = vout[i] < 0 ? -vout[i] : vout[i];
                if (a > peak) peak = a;
            }
        } else {
            px_modal_blk_t B;
            int32_t vout[PHYS_BLK], aux[PHYS_BLK];
            int32_t bow = v->bow ? bowp : 0;
            if (inst->model == PHYS_MODEL_MEMB)
                px_memb_block(&B, &v->modal, f0, inst->p[PHYS_P_HARM], brightness, decay, accent, pos, bow);
            else
                px_modal_block(&B, &v->modal, f0, structure, brightness, decay, accent, pos, bow);
            px_modal_run(&B, &v->modal, vout, aux, PHYS_BLK);
            for (i = 0; i < PHYS_BLK; i++) {
                out[i] += vout[i];
                int32_t a = vout[i] < 0 ? -vout[i] : vout[i];
                if (a > peak) peak = a;
            }
        }
        /* Reap voices rung out below PHYS_REAP_PEAK (Q20) for ~23 ms. The fixed-point
         * string/modal loops settle on a rounding-noise floor of about 6e-5..1.3e-4
         * of full scale instead of decaying to zero, so a threshold below that
         * (the old 64, -84 dBFS) never fired and one note kept a voice, and the
         * CPU, busy forever. 512 is about -66 dBFS internal (-72 dBFS at the output): inaudible, above the floor. */
        if (peak < PHYS_REAP_PEAK) {
            if (++v->quiet >= 32)
                v->live = 0;
        } else {
            v->quiet = 0;
        }
    }
}

uint32_t phys_render(phys_inst_t* inst, int32_t* out, uint32_t n, int32_t bend16)
{
    uint32_t done = 0, voices = 0, k;
    if (!inst || !out)
        return 0;
    for (k = 0; k < PHYS_NVOICE; k++)
        if (inst->v[k].live)
            voices++;
    while (done < n) {
        uint32_t take, i;
        if (inst->acc_fill == 0) {
            memset(inst->acc, 0, sizeof inst->acc);
            phys_block(inst, inst->acc, bend16);
        }
        take = n - done;
        if (take > PHYS_BLK - inst->acc_fill)
            take = PHYS_BLK - inst->acc_fill;
        for (i = 0; i < take; i++)
            out[done + i] += inst->acc[inst->acc_fill + i];
        inst->acc_fill += take;
        if (inst->acc_fill == PHYS_BLK)
            inst->acc_fill = 0;
        done += take;
    }
    return voices;
}

uint32_t phys_active_voices(const phys_inst_t* inst)
{
    uint32_t k, v = 0;
    if (!inst)
        return 0;
    for (k = 0; k < PHYS_NVOICE; k++)
        if (inst->v[k].live)
            v++;
    return v;
}
