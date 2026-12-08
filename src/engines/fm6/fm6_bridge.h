/* ZERO-OS — narrow original C API over the vendored FM6 core
 * (third_party/fm6-core/fm6_core.c, Apache-2.0, a C port of msfa). One opaque
 * instance holds the 155-byte patch, six notes and the LFO, so a control
 * worker can prepare a second instance while another plays.
 * The DSP is fixed-point C99 at FS = 44100 Hz with a 32-sample render quantum
 * (CTL); fm6_render() accepts arbitrary caller block sizes and buffers to the
 * quantum. No allocation, no library calls in the render path.
 */
#ifndef ZERO_FM6_BRIDGE_H
#define ZERO_FM6_BRIDGE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct fm6_inst fm6_inst_t;

#define FM6_NVOICE 6
#define FM6_PATCH_SIZE 155

/* Patch byte offsets (the 155-byte single-voice layout, operator 0 = the
 * sixth operator first, as msfa). */
enum {
    FM6_FP_R1 = 0, FM6_FP_R2, FM6_FP_R3, FM6_FP_R4,
    FM6_FP_L1 = 4, FM6_FP_L2, FM6_FP_L3, FM6_FP_L4,
    FM6_FP_BP = 8, FM6_FP_LD, FM6_FP_RD, FM6_FP_LC,
    FM6_FP_RC, FM6_FP_RS, FM6_FP_AMS, FM6_FP_KVS, FM6_FP_OL, FM6_FP_MODE,
    FM6_FP_FC, FM6_FP_FF, FM6_FP_DET, FM6_FP_OP = 21,
    FM6_FP_PR1 = 126, FM6_FP_PR2, FM6_FP_PR3, FM6_FP_PR4,
    FM6_FP_PL1 = 130, FM6_FP_PL2, FM6_FP_PL3, FM6_FP_PL4,
    FM6_FP_ALG = 134, FM6_FP_FB, FM6_FP_OKS,
    FM6_FP_LFS, FM6_FP_LFD, FM6_FP_LPMD, FM6_FP_LAMD, FM6_FP_LKS, FM6_FP_LFW,
    FM6_FP_LPMS, FM6_FP_TRNSP, FM6_FP_NAME
};

fm6_inst_t* fm6_create(void);
void fm6_destroy(fm6_inst_t* inst);

/* Load the built-in default patch ("INIT") into the instance. */
void fm6_load_default_patch(fm6_inst_t* inst);

/* Raw patch access: byte 0..154 of the single-voice layout. Parameter changes
 * take effect on sounding notes at the next control tick. */
uint8_t fm6_patch_get(const fm6_inst_t* inst, int byte);
void fm6_patch_set(fm6_inst_t* inst, int byte, uint8_t value);

/* Start / release a voice in `slot` (0..FM6_NVOICE-1). pitch16 is the note's
 * pitch in 1/16 semitone including transpose (note * 16 + transpose * 16).
 * Retrigger of a sounding voice keeps phases, as msfa does. */
void fm6_note_on(fm6_inst_t* inst, int slot, uint8_t note, uint8_t vel, int32_t pitch16);
void fm6_note_off(fm6_inst_t* inst, int slot);
void fm6_panic(fm6_inst_t* inst); /* all sound off immediately */

/* Render n samples (any n) into out[] (adds, never overwrites; out must hold
 * n int32, Q24). bend16 = pitch bend in 1/16 semitone. Returns the number of
 * sounding voices this call. */
uint32_t fm6_render(fm6_inst_t* inst, int32_t* out, uint32_t n, int32_t bend16);

/* Number of currently sounding voices. */
uint32_t fm6_active_voices(const fm6_inst_t* inst);

#ifdef __cplusplus
}
#endif

#endif /* ZERO_FM6_BRIDGE_H */
