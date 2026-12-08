/* SPDX-License-Identifier: MIT
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 *
 * ZERO-OS adaptation (attributed, MIT terms preserved): upstream eng_wheel.c
 * keeps the drawbar/rotor state in the file-scope arrays
 *     static drw_trk_t drw_t[NPART];
 *     static drw_vc_t drw_v[NPART][NVOICE];
 * and finds a part's index as `t - trk` against the host's `trk` array.
 * ZERO-OS runs one part per engine instance (NPART = 1) and needs two live
 * instances to be fully independent, so the state types are declared here
 * and each engine instance carries them inside its own track_t
 * (fields `wheel` and `wheel_v`); the vendored eng_wheel.c accesses them as
 * t->wheel / t->wheel_v[voice] instead of the file-scope arrays, and the
 * part index is always 0. No DSP arithmetic is changed.
 */
#ifndef ZERO_FELUCCA_ENG_WHEEL_STATE_H
#define ZERO_FELUCCA_ENG_WHEEL_STATE_H

#include <stdint.h>

#define DRW_NP 9                 /* partials */

typedef struct {                 /* per part, once per block (wheel_block) */
    int32_t g[DRW_NP];           /* bar gains, Q15, normalised */
    int32_t pk, plev;            /* percussion: partial (DRW_NP = off), level Q15 */
    uint32_t pdec;               /* its decay per block, Q16 */
    int32_t clk;                 /* click level Q15 */
    int32_t dg, dcomp;           /* drive gain, Q8; output compensation, Q8 (0 = no drive) */
    uint32_t rph[2];             /* rotor phases (0 high, 1 low) */
    int32_t rsp[2];              /* rotor speeds (phase increment per block) */
    int32_t rwet;                /* rotary amount, Q15 (ramps on / off) */
    int32_t am[2];               /* this block's amplitude, Q15, per rotor */
    int32_t fm[2];               /* this block's pitch offset, Q16 of the increment, per rotor */
} drw_trk_t;

typedef struct {                 /* per voice */
    uint32_t ph[DRW_NP];
    int32_t gp[DRW_NP];          /* each partial's gain at the end of the last block (the ramp start) */
    int32_t perc;                /* percussion envelope, Q15 */
    int32_t clk;                 /* click envelope, Q15 */
    int32_t nz, hp;              /* click noise state, its high-pass state */
    uint8_t gate, init;
} drw_vc_t;

#endif /* ZERO_FELUCCA_ENG_WHEEL_STATE_H */
