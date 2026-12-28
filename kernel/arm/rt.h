// What the C from mir2c.py needs beside itself. It is for gcc: it uses statement expressions and overflow builtins.
// A fault is what MIR calls undefined behavior. The proofs rule faults out of the Rattle source, and this C stops on
// one instead of going on. The platform supplies rt_fault and rt_abort, and neither may return.
#ifndef MIR2C_RT
#define MIR2C_RT
#include <stdint.h>

_Noreturn void rt_fault(void);
_Noreturn void rt_abort(int kind);

// What a check does when it fails. `rt_` stops. `rtp_` is for the crates that mir2c.py was told are only called by proven code
// (--proven): there the compiler takes it that the check can't fail, which is what the proofs say, and leaves the check out.
#define rt_FAULT() rt_fault()
#define rtp_FAULT() __builtin_unreachable()

#define RT_INTEGER(P, N, T, BITS) \
    static inline T P##_add_##N(T a, T b) { T r; if (__builtin_add_overflow(a, b, &r)) P##_FAULT(); return r; } \
    static inline T P##_sub_##N(T a, T b) { T r; if (__builtin_sub_overflow(a, b, &r)) P##_FAULT(); return r; } \
    static inline T P##_mul_##N(T a, T b) { T r; if (__builtin_mul_overflow(a, b, &r)) P##_FAULT(); return r; } \
    static inline T P##_div_##N(T a, T b) { if (b == 0 || ((T)-1 < 0 && b == (T)-1 && a == (T)((uint64_t)1 << (BITS - 1)))) P##_FAULT(); return (T)(a / b); } \
    static inline T P##_rem_##N(T a, T b) { if (b == 0 || ((T)-1 < 0 && b == (T)-1 && a == (T)((uint64_t)1 << (BITS - 1)))) P##_FAULT(); return (T)(a % b); } \
    static inline T P##_shl_strict_##N(T a, uint64_t by) { if (by >= BITS) P##_FAULT(); return (T)((uint64_t)a << by); } \
    static inline T P##_shr_strict_##N(T a, uint64_t by) { if (by >= BITS) P##_FAULT(); return (T)(a >> by); }
#define RT_WRAPPING(N, T, BITS) \
    static inline T rt_shl_wrapping_##N(T a, uint64_t by) { return (T)((uint64_t)a << (by & (BITS - 1))); } \
    static inline T rt_shr_wrapping_##N(T a, uint64_t by) { return (T)(a >> (by & (BITS - 1))); }

#define RT_BOTH(N, T, BITS) RT_INTEGER(rt, N, T, BITS) RT_INTEGER(rtp, N, T, BITS) RT_WRAPPING(N, T, BITS)
RT_BOTH(u8, uint8_t, 8)
RT_BOTH(u16, uint16_t, 16)
RT_BOTH(u32, uint32_t, 32)
RT_BOTH(u64, uint64_t, 64)
RT_BOTH(i8, int8_t, 8)
RT_BOTH(i16, int16_t, 16)
RT_BOTH(i32, int32_t, 32)
RT_BOTH(i64, int64_t, 64)

// What is left of `length` after `index`, which has to be inside. Two checks in MIR, one here.
static inline uint64_t rt_after_u64(uint64_t length, uint64_t index) { if (index >= length) rt_fault(); return length - index - 1; }
static inline uint64_t rtp_after_u64(uint64_t length, uint64_t index) { if (index >= length) rtp_FAULT(); return length - index - 1; }

// A cast that has to keep the number.
#define RT_CAST(TO, value) ({ TO rt_r; if (__builtin_add_overflow((value), 0, &rt_r)) rt_fault(); rt_r; })
#define RTP_CAST(TO, value) ({ TO rt_r; if (__builtin_add_overflow((value), 0, &rt_r)) rtp_FAULT(); rt_r; })

// The variant that a field is read from has to be the one that the value has.
#define RT_VARIANT(pointer, variant) ({ __typeof__(pointer) rt_p = (pointer); if (rt_p->tag != (variant)) rt_fault(); rt_p; })
#define RTP_VARIANT(pointer, variant) ({ __typeof__(pointer) rt_p = (pointer); if (rt_p->tag != (variant)) rtp_FAULT(); rt_p; })

// An array of `count` copies.
#define RT_REPEAT(TYPE, value, count) ({ TYPE rt_a; for (uint64_t rt_i = 0; rt_i < (count); rt_i++) rt_a.a[rt_i] = (value); rt_a; })

// A strict shift by a signed amount.
static inline uint64_t rt_amount(int64_t by) { if (by < 0) rt_fault(); return (uint64_t)by; }

static inline uint64_t rt_index(uint64_t index, uint64_t length) { if (index >= length) rt_fault(); return index; }

static inline void rt_copy(uint8_t *to, const uint8_t *from, uint64_t size)
{
    if (to <= from) { for (uint64_t i = 0; i < size; i++) to[i] = from[i]; }
    else { for (uint64_t i = size; i > 0; i--) to[i - 1] = from[i - 1]; }
}

static inline void rt_copy_apart(uint8_t *to, const uint8_t *from, uint64_t size)
{
    if (size != 0 && (uintptr_t)to < (uintptr_t)from + size && (uintptr_t)from < (uintptr_t)to + size) rt_fault();
    for (uint64_t i = 0; i < size; i++) to[i] = from[i];
}

static inline void rt_fill(uint8_t *to, uint8_t byte, uint64_t size)
{
    for (uint64_t i = 0; i < size; i++) to[i] = byte;
}

// The same bytes as another type. mir2c.py allows it only between types that differ by wrappers of one field.
#define RT_TRANSMUTE(TO, FROM, value) ({ FROM rt_f = (value); TO rt_t; _Static_assert(sizeof(TO) == sizeof(FROM), "transmute"); \
    rt_copy((uint8_t *)&rt_t, (const uint8_t *)&rt_f, sizeof(TO)); rt_t; })

static inline float rt_f32_of_bits(uint32_t bits) { union { uint32_t u; float f; } x = { .u = bits }; return x.f; }
static inline uint32_t rt_bits_of_f32(float value) { union { uint32_t u; float f; } x = { .f = value }; return x.u; }

// Arithmetic on `maybe_nan` floats. MIR has one NaN there, and any bits may stand for it once it becomes bytes. So the processor's own
// choice is right, and ARM64 and x86-64 choose differently. With RT_NAN_AS_X86 the choice is x86-64's on every processor, which is only
// for comparing the two: the first operand's NaN if it is one, else the second's, made quiet, and else FFC00000.
#ifdef RT_NAN_AS_X86
static inline float rt_nan(float a, float b, float r)
{
    if (r == r) return r;
    if (a != a) return rt_f32_of_bits(rt_bits_of_f32(a) | 0x00400000ul);
    if (b != b) return rt_f32_of_bits(rt_bits_of_f32(b) | 0x00400000ul);
    return rt_f32_of_bits(0xFFC00000ul);
}
#else
static inline float rt_nan(float a, float b, float r) { (void)a; (void)b; return r; }
#endif
static inline float rt_add_n32(float a, float b) { return rt_nan(a, b, a + b); }
static inline float rt_sub_n32(float a, float b) { return rt_nan(a, b, a - b); }
static inline float rt_mul_n32(float a, float b) { return rt_nan(a, b, a * b); }
static inline float rt_div_n32(float a, float b) { return rt_nan(a, b, a / b); }
static inline float rt_sqrt_n32(float a) { return rt_nan(a, a, __builtin_sqrtf(a)); }

static inline uint32_t rt_clz_u64(uint64_t a) { return a ? (uint32_t)__builtin_clzll(a) : 64; }
static inline uint32_t rt_ctz_u64(uint64_t a) { return a ? (uint32_t)__builtin_ctzll(a) : 64; }
static inline uint32_t rt_ones_u64(uint64_t a) { return (uint32_t)__builtin_popcountll(a); }
static inline double rt_f64_of_bits(uint64_t bits) { union { uint64_t u; double f; } x = { .u = bits }; return x.f; }
static inline uint64_t rt_bits_of_f64(double value) { union { uint64_t u; double f; } x = { .f = value }; return x.u; }
// Toward zero, to the nearest end if it does not fit, and 0 for a NaN.
static inline int32_t rt_saturate_f64_i32(double value)
{
    if (value != value) return 0;
    if (value <= -2147483648.0) return INT32_MIN;
    if (value >= 2147483648.0) return INT32_MAX;
    return (int32_t)value;
}
static inline uint32_t rt_saturate_f64_u32(double value)
{
    if (value != value || value <= 0.0) return 0;
    if (value >= 4294967296.0) return UINT32_MAX;
    return (uint32_t)value;
}
static inline int64_t rt_saturate_f64_i64(double value)
{
    if (value != value) return 0;
    if (value <= -9223372036854775808.0) return INT64_MIN;
    if (value >= 9223372036854775808.0) return INT64_MAX;
    return (int64_t)value;
}
static inline uint64_t rt_saturate_f64_u64(double value)
{
    if (value != value || value <= 0.0) return 0;
    if (value >= 18446744073709551616.0) return UINT64_MAX;
    return (uint64_t)value;
}

// Toward zero, to the nearest end if it does not fit, and 0 for a NaN.
static inline int32_t rt_saturate_f32_i32(float value)
{
    if (value != value) return 0;
    if (value <= -2147483648.0f) return INT32_MIN;
    if (value >= 2147483648.0f) return INT32_MAX;
    return (int32_t)value;
}
#endif
