/* ZERO-OS — narrow C API over the vendored Felucca-Engines (MIT) cores:
 * ANALOG, PHASE, LOFI, TRIO, NOISE and WHEEL. One opaque instance holds all
 * voice and patch state, so a control worker can prepare a second instance
 * while another plays.
 * The DSP is fixed-point C99 at FS = 44100 Hz with a 32-sample render
 * quantum (FE_QUANTUM). The caller keeps that clock: every quantum it calls
 * fe_begin_quantum() once and fe_render_slot() for each sounding slot, so it
 * can detune, pan and filter the slots of a key separately. No allocation, no
 * library calls in the render path.
 */
#ifndef ZERO_FELUCCA_BRIDGE_H
#define ZERO_FELUCCA_BRIDGE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct fe_inst fe_inst_t;

enum {
    FE_ENGINE_ANALOG = 0, FE_ENGINE_PHASE = 1, FE_ENGINE_LOFI = 2,
    FE_ENGINE_TRIO = 3, FE_ENGINE_NOISE = 4, FE_ENGINE_WHEEL = 5,
    FE_ENGINE_COUNT
};

/* Bridge track parameter indices (the engines' own P_* layout). */
enum {
    FE_P_ATK = 0, FE_P_DEC, FE_P_SUS, FE_P_REL, FE_P_FTYPE,
    FE_P_E0, FE_P_E1, FE_P_E2, FE_P_E3, FE_P_E4, FE_P_E5, FE_P_E6, FE_P_E7,
    FE_P_COUNT
};

#define FE_NVOICE 32   /* 8 keys, up to 4 slots stacked on each */
#define FE_QUANTUM 32

fe_inst_t* fe_create(void);
void fe_destroy(fe_inst_t* inst);

/* Select the active engine (per-instance). Resets the eight EDIT params and
 * FTYPE to the selected engine's own defaults (each ZERO-OS engine id owns a
 * dedicated instance, so a select happens once, before any user value). */
void fe_select_engine(fe_inst_t* inst, int engine);

/* Start / release a voice in `slot` (0..FE_NVOICE-1). fine = residual pitch
 * in 1/4096. Retrigger of a sounding voice keeps phases and the engine's
 * `keep` slots, per the upstream contract. */
void fe_note_on(fe_inst_t* inst, int slot, uint8_t note, uint8_t vel, int32_t fine);
void fe_note_off(fe_inst_t* inst, int slot);
void fe_panic(fe_inst_t* inst); /* all sound off immediately */

/* Set/get a track parameter (FE_P_*). Values are the engines' own int16
 * ranges (0..127 for most, enums as indices). */
void fe_set_param(fe_inst_t* inst, int pidx, int16_t value);
int16_t fe_get_param(const fe_inst_t* inst, int pidx);

void fe_kill_slot(fe_inst_t* inst, int slot); /* one slot off immediately */

/* Moves the oscillator phases of a slot (after fe_note_on), so that stacked
 * slots do not start in step. */
void fe_shift_phase(fe_inst_t* inst, int slot, uint32_t phase);

/* Another note for a sounding slot without a new attack (legato). */
void fe_set_note(fe_inst_t* inst, int slot, uint8_t note);

/* Once per quantum, before its slots: what the core runs per part (rotor). */
void fe_begin_quantum(fe_inst_t* inst);

typedef struct {
    int32_t pitch16;    /* pitch in 1/16 semitone */
    int32_t fine;       /* and above it: increment * (1 + fine / 4096) */
    int32_t cutoff_mod; /* offset of the core's cutoff, DCW or tone, +-127 << 8 */
    int32_t shape_mod;  /* offset of its shape (pulse width, sync, colour), +-64 << 8 */
} fe_mod_t;

/* Renders FE_QUANTUM samples of one slot, adding into out[]. amp[] receives the
 * voice level at the start and the end of the quantum (Q15, with velocity).
 * Returns 0 when the slot was silent. */
int fe_render_slot(fe_inst_t* inst, int slot, int32_t* out, const fe_mod_t* mod, int32_t amp[2]);

int fe_slot_active(const fe_inst_t* inst, int slot);

/* The engines' parameter descriptors for UI/presets (per engine):
 * label + range of the eight EDIT params. Returns count (8). */
void fe_edit_desc(int engine, int idx, const char** label, int16_t* min, int16_t* max,
                  int16_t* def);

/* The EDIT param's format (the upstream F_* enum) and, for F_ENUM, its value
 * names (NOT 0-terminated: max-min+1 entries), else 0. fe_edit_is_enum: 1 when
 * the param is F_ENUM. */
int fe_edit_fmt(int engine, int idx);
int fe_edit_is_enum(int engine, int idx);
const char* const* fe_edit_names(int engine, int idx);

/* Title of EDIT page 0 (params 0..3) or 1 (params 4..7). */
const char* fe_page_title(int engine, int page);

/* The engine's display name ("LOFI", "TRIO", ...), 0 for an invalid index. */
const char* fe_engine_name(int engine);

#ifdef __cplusplus
}
#endif

#endif /* ZERO_FELUCCA_BRIDGE_H */
