/* neon_instr.c — regression test for individual NEON/scalar instructions that
 * were previously undecoded. Written with intrinsics so the compiler emits the
 * exact instruction family; each check validates lane selection, signedness,
 * element width and (for 128-bit forms) the upper half.
 *
 * Covered: UADDW2 (widening add), EXT, ADDV (horizontal add), CMEQ,
 * SCVTF (scalar), UZP1, FMUL by element, plus UZP/ZIP/TRN combinations.
 */
#include <arm_neon.h>
#include "arm64_test.h"

static mb_u32 fail_at = 0;

static void check(mb_u32 n, int ok) {
    if (!ok && !fail_at) fail_at = n;
}

int main(void) {
    /* UADDW2: 4x32 -> 2x64 widening unsigned add (upper half of source). */
    {
        uint32_t a[4] = {0xffffffffu, 5, 7, 9};
        uint64_t b[2] = {10, 0x100000000ULL};
        uint32x4_t va = vld1q_u32(a);
        uint64x2_t vb = vld1q_u64(b);
        uint64x2_t r = vaddw_high_u32(vb, va);
        uint64_t out[2];
        vst1q_u64(out, r);
        check(1, out[0] == 17 && out[1] == 0x100000009ULL);
    }

    /* EXT: byte extraction across two vectors (immediate 8). */
    {
        uint8_t a[16], b[16], out[16];
        for (int i = 0; i < 16; i++) { a[i] = (uint8_t)i; b[i] = (uint8_t)(0x80 + i); }
        uint8x16_t va = vld1q_u8(a), vb = vld1q_u8(b);
        uint8x16_t r = vextq_u8(va, vb, 8);
        vst1q_u8(out, r);
        check(2, out[0] == 8 && out[7] == 15 && out[8] == 0x80 && out[15] == 0x87);
    }

    /* ADDV: horizontal add of 4x32 lanes. */
    {
        uint32_t a[4] = {1, 2, 3, 4};
        uint32x4_t va = vld1q_u32(a);
        uint32_t sum = vaddvq_u32(va);
        check(3, sum == 10);
    }

    /* CMEQ: element-wise equality producing all-ones lanes. */
    {
        int32_t x[4] = {1, 2, 3, 4};
        int32_t y[4] = {1, 9, 3, 0};
        int32x4_t vx = vld1q_s32(x), vy = vld1q_s32(y);
        uint32x4_t r = vceqq_s32(vx, vy);
        uint32_t out[4];
        vst1q_u32(out, r);
        check(4, out[0] == 0xffffffffu && out[1] == 0 && out[2] == 0xffffffffu && out[3] == 0);
    }

    /* SCVTF: signed integer -> double, scalar (int64x1_t -> float64x1_t). */
    {
        volatile int64_t v = -42;
        int64x1_t input = vdup_n_s64(v);
        float64x1_t result = vcvt_f64_s64(input);
        double d = vget_lane_f64(result, 0);
        check(5, d == -42.0);
    }

    /* UZP1: de-interleave even elements of two vectors (8x16). */
    {
        uint16_t a[8] = {0, 1, 2, 3, 4, 5, 6, 7};
        uint16_t b[8] = {100, 101, 102, 103, 104, 105, 106, 107};
        uint16x8_t va = vld1q_u16(a), vb = vld1q_u16(b);
        uint16x8_t r = vuzp1q_u16(va, vb);
        uint16_t out[8];
        vst1q_u16(out, r);
        check(6, out[0] == 0 && out[1] == 2 && out[2] == 4 && out[3] == 6 &&
                 out[4] == 100 && out[5] == 102 && out[6] == 104 && out[7] == 106);
    }

    /* FMUL by element: 2x64 vector times lane 0. */
    {
        double a[2] = {1.5, -2.0};
        double s[2] = {3.0, 99.0};
        float64x2_t va = vld1q_f64(a);
        float64x2_t vs = vld1q_f64(s);
        float64x2_t r = vmulq_laneq_f64(va, vs, 0);
        double out[2];
        vst1q_f64(out, r);
        check(7, out[0] == 4.5 && out[1] == -6.0);
    }

    /* UZP2/ZIP1/TRN1 sanity: even/odd shuffles round-trip. */
    {
        uint32_t a[4] = {10, 11, 12, 13};
        uint32_t b[4] = {20, 21, 22, 23};
        uint32x4_t va = vld1q_u32(a), vb = vld1q_u32(b);
        uint32_t z[4], t[4];
        vst1q_u32(z, vzip1q_u32(va, vb));
        vst1q_u32(t, vuzp2q_u32(va, vb));
        check(8, z[0] == 10 && z[1] == 20 && z[2] == 11 && z[3] == 21);
        check(9, t[0] == 11 && t[1] == 13 && t[2] == 21 && t[3] == 23);
    }

    /* ADD/SUB across register combinations (Rn, Rm, Rd all distinct and
     * including a case where Rd == Rm and where Rn == Rd). */
    {
        int32_t a[4] = {1, 2, 3, 4}, b[4] = {10, 20, 30, 40};
        int32x4_t va = vld1q_s32(a), vb = vld1q_s32(b);
        int32_t o1[4], o2[4], o3[4];
        vst1q_s32(o1, vaddq_s32(va, vb));      /* add vD, vA, vB */
        vst1q_s32(o2, vsubq_s32(vb, va));      /* sub vD, vB, vA */
        int32x4_t acc = va;
        for (int i = 0; i < 4; i++) acc = vaddq_s32(acc, vb);  /* Rd == Rn */
        vst1q_s32(o3, acc);
        check(10, o1[0] == 11 && o1[3] == 44);
        check(11, o2[0] == 9 && o2[3] == 36);
        check(12, o3[0] == 41 && o3[3] == 164);
    }

    /* Scalar element extraction: mov d, v.d[1] (DUP scalar). */
    {
        double src[2] = {1.25, -9.0};
        float64x2_t v = vld1q_f64(src);
        double hi = vgetq_lane_f64(v, 1);
        check(13, hi == -9.0);
    }

    /* MVN/NOT vector, FMUL vector (2D), FADDP scalar (2D). */
    {
        uint8_t src[16];
        for (int i = 0; i < 16; i++) src[i] = (uint8_t)i;
        uint8x16_t v = vld1q_u8(src);
        uint8_t inv[16];
        vst1q_u8(inv, vmvnq_u8(v));
        check(14, inv[0] == 0xff && inv[1] == 0xfe && inv[15] == 0xf0);

        double fa[2] = {1.5, 4.0}, fb[2] = {2.0, -0.5};
        float64x2_t va = vld1q_f64(fa), vb = vld1q_f64(fb);
        double prod[2];
        vst1q_f64(prod, vmulq_f64(va, vb));
        check(15, prod[0] == 3.0 && prod[1] == -2.0);

        double pair = vaddvq_f64(va);
        check(16, pair == 5.5);
    }

    if (fail_at) mb_fail("neon_instr", (int)fail_at);
    return mb_pass("neon_instr");
}
