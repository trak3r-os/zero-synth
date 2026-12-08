/* ZERO-OS — narrow original C API over the vendored physical-modeling DSP
 * (third_party/phys-dsp/phys_dsp.c, MIT: DaisySP resonator/string port).
 * One opaque instance holds per-voice state for the selected model, so a
 * control worker can prepare a second instance while another plays.
 * Fixed-point at FS = 44100 Hz, 32-sample control block; phys_render()
 * accepts arbitrary caller block sizes and buffers to the block. No
 * allocation, no library calls in the render path.
 */
#ifndef ZERO_PHYS_BRIDGE_H
#define ZERO_PHYS_BRIDGE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct phys_inst phys_inst_t;

#define PHYS_NVOICE 6

/* Models (per instance). */
enum { PHYS_MODEL_MODAL = 0, PHYS_MODEL_MEMB = 1, PHYS_MODEL_STRING = 2, PHYS_MODEL_COUNT };

/* Track parameters, all Q16 in 0..65536 unless noted. */
enum {
    PHYS_P_STRUCTURE = 0, /* stiffness / non-linearity */
    PHYS_P_BRIGHTNESS,    /* exciter brightness */
    PHYS_P_DECAY,         /* damping: mode Q / decay time */
    PHYS_P_ACCENT,        /* strike accent (velocity also feeds this) */
    PHYS_P_POS,           /* strike/pluck position 0..1 */
    PHYS_P_BOW,           /* sustain level: bowed excitation while held */
    PHYS_P_HARM,          /* MEMB only: ideal vs loaded head blend */
    PHYS_P_COUNT
};

phys_inst_t* phys_create(void);
void phys_destroy(phys_inst_t* inst);

void phys_set_model(phys_inst_t* inst, int model); /* resets all voices */
int phys_model(const phys_inst_t* inst);

void phys_set_param(phys_inst_t* inst, int pidx, int32_t value); /* Q16 */
int32_t phys_get_param(const phys_inst_t* inst, int pidx);

/* pitch16: the note's pitch in 1/16 semitone (note * 16, incl. transpose).
 * Starts a strike; retrigger of a sounding voice re-strikes it. */
void phys_note_on(phys_inst_t* inst, int slot, int32_t pitch16, uint8_t vel);
void phys_note_off(phys_inst_t* inst, int slot);
void phys_set_bow(phys_inst_t* inst, int slot, int on); /* sustain pedal */
void phys_panic(phys_inst_t* inst);

/* Render n samples (any n) into out[] (adds; out holds n int32, Q20 where
 * PX_ONE = 1<<20 is full scale). bend16 = pitch bend in 1/16 semitone.
 * Returns the number of sounding voices. */
uint32_t phys_render(phys_inst_t* inst, int32_t* out, uint32_t n, int32_t bend16);

uint32_t phys_active_voices(const phys_inst_t* inst);

#ifdef __cplusplus
}
#endif

#endif /* ZERO_PHYS_BRIDGE_H */
