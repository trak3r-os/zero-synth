// ZERO-OS — a row of waveguide joints, eight at a time.
// `r` holds the waves that arrive from the left, `l` those from the right. At
// each joint a share `k` of the difference crosses over:
//     d = k (r - l);   r += d;   l += d
// which is Kelly and Lochbaum's junction with one multiplication, in place.
// Every fourth `l` is multiplied by `loss` before that: the walls. Joints with
// k = 0 change nothing, so a row can be padded to a multiple of eight.
//
// The FPU of the Pi Zero (VFP11) starts one operation per cycle and finishes
// it eight cycles later. The compiler puts each multiplication right behind
// the subtraction it waits for, which halves the speed; the kernel below keeps
// the four steps of eight joints apart. The portable version computes the same
// numbers in the same order.
#pragma once

#include <cstdint>
#include <cstring>

namespace zero::dsp {

inline void waveJointsPlain(float* r, float* l, const float* k, unsigned groups, float loss) {
    for (; groups > 0; --groups, r += 8, l += 8, k += 8) {
        l[0] *= loss;
        l[4] *= loss;
        for (unsigned i = 0; i < 8; ++i) {
            const float d = (r[i] - l[i]) * k[i];
            r[i] += d;
            l[i] += d;
        }
    }
}

// `groups` of eight joints, at least one.
inline void waveJoints(float* r, float* l, const float* k, unsigned groups, float loss) {
#if defined(__arm__) && defined(__GNUC__) && !defined(__thumb__) && defined(__ARM_PCS_VFP)
    std::uint32_t bits;
    std::memcpy(&bits, &loss, sizeof(bits));
    asm volatile("1:\n\t"
                 "vldmia %[l], {s8-s15}\n\t"
                 "vmov s24, %[loss]\n\t"
                 "vldmia %[r], {s0-s7}\n\t"
                 "vmul.f32 s8, s8, s24\n\t"
                 "vmul.f32 s12, s12, s24\n\t"
                 "vldmia %[k]!, {s16-s23}\n\t"
                 "vsub.f32 s25, s1, s9\n\t" // the two that wait for the loss go last
                 "vsub.f32 s26, s2, s10\n\t"
                 "vsub.f32 s27, s3, s11\n\t"
                 "vsub.f32 s29, s5, s13\n\t"
                 "vsub.f32 s30, s6, s14\n\t"
                 "vsub.f32 s31, s7, s15\n\t"
                 "vsub.f32 s24, s0, s8\n\t"
                 "vsub.f32 s28, s4, s12\n\t"
                 "vmul.f32 s25, s25, s17\n\t"
                 "vmul.f32 s26, s26, s18\n\t"
                 "vmul.f32 s27, s27, s19\n\t"
                 "vmul.f32 s29, s29, s21\n\t"
                 "vmul.f32 s30, s30, s22\n\t"
                 "vmul.f32 s31, s31, s23\n\t"
                 "vmul.f32 s24, s24, s16\n\t"
                 "vmul.f32 s28, s28, s20\n\t"
                 "vadd.f32 s1, s1, s25\n\t"
                 "vadd.f32 s2, s2, s26\n\t"
                 "vadd.f32 s3, s3, s27\n\t"
                 "vadd.f32 s5, s5, s29\n\t"
                 "vadd.f32 s6, s6, s30\n\t"
                 "vadd.f32 s7, s7, s31\n\t"
                 "vadd.f32 s0, s0, s24\n\t"
                 "vadd.f32 s4, s4, s28\n\t"
                 "vadd.f32 s9, s9, s25\n\t"
                 "vadd.f32 s10, s10, s26\n\t"
                 "vadd.f32 s11, s11, s27\n\t"
                 "vadd.f32 s8, s8, s24\n\t"
                 "vadd.f32 s13, s13, s29\n\t"
                 "vadd.f32 s14, s14, s30\n\t"
                 "vadd.f32 s15, s15, s31\n\t"
                 "vadd.f32 s12, s12, s28\n\t"
                 "vstmia %[r]!, {s0-s7}\n\t"
                 "subs %[n], %[n], #1\n\t"
                 "vstmia %[l]!, {s8-s11}\n\t"
                 "vstmia %[l]!, {s12-s15}\n\t"
                 "bne 1b\n\t"
                 : [r] "+r"(r), [l] "+r"(l), [k] "+r"(k), [n] "+r"(groups)
                 : [loss] "r"(bits)
                 : "cc", "memory", "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11", "s12", "s13", "s14",
                   "s15", "s16", "s17", "s18", "s19", "s20", "s21", "s22", "s23", "s24", "s25", "s26", "s27", "s28", "s29", "s30",
                   "s31");
#else
    waveJointsPlain(r, l, k, groups, loss);
#endif
}

} // namespace zero::dsp
