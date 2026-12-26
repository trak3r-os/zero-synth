/* ZERO-OS — narrow original C API over the vendored FM6 core
 * (third_party/fm6-core/fm6_core.c, Apache-2.0, a C port of msfa). One opaque
 * instance holds the 155-byte patch and, per voice slot, two notes (the second
 * one is the optional detuned double) and an LFO, so a control worker can
 * prepare a second instance while another plays.
 * The DSP is fixed-point C99 at FS = 44100 Hz. fm6_voice_render() produces one
 * 32-sample quantum of one voice; the caller owns buffering, pitch, glide,
 * gain and panning. No allocation, no library calls in the render path.
 */
#ifndef ZERO_FM6_BRIDGE_H
#define ZERO_FM6_BRIDGE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct fm6_inst fm6_inst_t;

#define FM6_NVOICE 10
#define FM6_QUANTUM 32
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

/* Raw patch access: byte 0..154 of the single-voice layout. Algorithm,
 * feedback, LFO and operator output levels act on sounding voices at once;
 * envelope rates and levels from their next stage; the rest from the next
 * note. The coarse/fine frequency bytes stay at ratio 1.00: the caller passes
 * exact ratios to fm6_voice_render(). (The core's coarse table is linear,
 * 0.5, 1, 2, 3, 4 ..., so a power-of-two step written there is wrong from
 * ratio 4 up.) */
uint8_t fm6_patch_get(const fm6_inst_t* inst, int byte);
void fm6_patch_set(fm6_inst_t* inst, int byte, uint8_t value);

/* Bit k set: operator k (0 = the sixth) is a carrier of algorithm 0..31. */
uint32_t fm6_carrier_mask(uint32_t alg);

/* Start / release / silence a voice in `slot` (0..FM6_NVOICE-1). `note` only
 * drives rate scaling. A retrigger of a sounding voice keeps phases and
 * gains, as msfa does, so it does not click. */
void fm6_voice_on(fm6_inst_t* inst, int slot, uint8_t note, uint8_t vel);
void fm6_voice_off(fm6_inst_t* inst, int slot);
void fm6_voice_kill(fm6_inst_t* inst, int slot);
int fm6_voice_live(const fm6_inst_t* inst, int slot);

/* Render one quantum of a live voice.
 *   logfreq   log2 of the note's frequency in Hz, Q24
 *   ratio     per operator: log2 of its frequency ratio, Q24
 *   modlevel  level offset of the modulators, Q24 log2 (2^24 = 6 dB)
 *   out, out2 FM6_QUANTUM samples each, Q24 (one full-level carrier = 2^25);
 *             out2 receives the double, `double_offset` (Q24 log2) higher; pass
 *             NULL to leave the double silent. */
void fm6_voice_render(fm6_inst_t* inst, int slot, int32_t* out, int32_t* out2, int32_t logfreq,
                      int32_t double_offset, const int32_t ratio[6], int32_t modlevel);

#ifdef __cplusplus
}
#endif

#endif /* ZERO_FM6_BRIDGE_H */
