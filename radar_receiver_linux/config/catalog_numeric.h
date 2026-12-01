#ifndef RADAR_CATALOG_NUMERIC_H
#define RADAR_CATALOG_NUMERIC_H

#include "catalog_types.h"
#include <float.h>
#include <math.h>
#include <string.h>

static inline double radar_number_at(const RadarNumbers *numbers, size_t index)
{
    double code;
    switch (numbers->format) {
    case RADAR_I16: code = ((const int16_t *)numbers->data)[index]; break;
    case RADAR_I32: code = ((const int32_t *)numbers->data)[index]; break;
    case RADAR_I64: code = (double)((const int64_t *)numbers->data)[index]; break;
    case RADAR_IQ16: {
        const RadarComplexI16 *iq = (const RadarComplexI16 *)numbers->data + index / 2;
        code = index % 2 ? iq->im : iq->re;
        break;
    }
    case RADAR_F64: return ((const double *)numbers->data)[index];
    default: return NAN;
    }
    return ldexp(code, numbers->exponent);
}

/* Validate shape, storage and scale before reading components. Only extreme
 * positive exponents can make a fixed code overflow binary64 on decoding. */
static inline int radar_numbers_valid(const RadarNumbers *numbers, size_t expected)
{
    if (!numbers || numbers->count != expected || (expected && !numbers->data)) return 0;
    if (numbers->format == RADAR_F64) return numbers->exponent == 0;
    if (numbers->format != RADAR_I16 && numbers->format != RADAR_I32 &&
        numbers->format != RADAR_I64 && numbers->format != RADAR_IQ16) return 0;
    if (numbers->format == RADAR_IQ16 && (expected % 2 != 0 || numbers->exponent < -15)) return 0;
    if (numbers->exponent < DBL_MIN_EXP - DBL_MANT_DIG || numbers->exponent >= DBL_MAX_EXP) return 0;
    if (numbers->exponent >= DBL_MAX_EXP - 63) {
        for (size_t i = 0; i < expected; i++)
            if (!isfinite(radar_number_at(numbers, i))) return 0;
    }
    return 1;
}

/* Shared exponent for W. Keep Q1.15 for normalized coefficients, including
 * +1, whose closest positive code is 32767. Outside the normalized interval,
 * coarsen the scale until the nearest integer fits both signed endpoints. */
static inline int radar_iq16_scale(const double *values, size_t count, int *exponent)
{
    if (count % 2) return 0;
    double low = 0.0, high = 0.0;
    for (size_t i = 0; i < count; i++) {
        if (!isfinite(values[i])) return 0;
        if (values[i] < low) low = values[i];
        if (values[i] > high) high = values[i];
    }
    *exponent = -15;
    if (low >= -1.0 && high <= 1.0) return 1;
    /* Start close to the required scale, even for large custom coefficients. */
    int binaryExponent;
    frexp(fmax(high, -low), &binaryExponent);
    *exponent = binaryExponent - 16;
    if (*exponent < -15) *exponent = -15;
    while (round(ldexp(low, -*exponent)) < INT16_MIN || round(ldexp(high, -*exponent)) > INT16_MAX)
        ++*exponent;
    return isfinite(ldexp(round(ldexp(low, -*exponent)), *exponent)) &&
           isfinite(ldexp(round(ldexp(high, -*exponent)), *exponent));
}

/* For a coefficient and exponent accepted together by radar_iq16_scale. */
static inline int16_t radar_iq16_quantize(double value, int exponent)
{
    const double code = round(ldexp(value, -exponent));
    if (exponent == -15 && value <= 1.0 && code == 32768.0) return INT16_MAX;
    return (int16_t)code;
}

/* Smallest power of two needed to express a nonzero finite binary64 exactly. */
static inline int radar_lsb_exponent(double value)
{
    int exponent;
    const double magnitude = frexp(fabs(value), &exponent);
    uint64_t mantissa = (uint64_t)ldexp(magnitude, DBL_MANT_DIG);
    exponent -= DBL_MANT_DIG;
    while (!(mantissa & 1u)) { mantissa >>= 1; ++exponent; }
    return exponent;
}

/* Select the narrowest lossless integer width for the chosen exponent.
 * Upper bounds are exclusive powers of two: INT64_MAX rounds up in double. */
static inline RadarNumberFormat radar_fixed_width(const double *values, size_t count, int exponent)
{
    RadarNumberFormat width = RADAR_I16;
    for (size_t i = 0; i < count; i++) {
        const double code = ldexp(values[i], -exponent);
        if (code < -0x1p63 || code >= 0x1p63) return RADAR_F64;
        if (code < -0x1p31 || code >= 0x1p31) width = RADAR_I64;
        else if (width == RADAR_I16 && (code < -0x1p15 || code >= 0x1p15)) width = RADAR_I32;
    }
    return width;
}

/* Source parameters keep an exact integer or binary-fixed representation
 * whenever a single exponent and a signed 64-bit mantissa can cover a field.
 * Special values (including negative zero) retain their IEEE representation. */
static inline int radar_numbers_format(const double *values, size_t count, int iq16,
                                       RadarNumberFormat *format, int *exponent)
{
    if ((!values && count) || !format || !exponent) return 0;
    if (iq16) {
        *format = RADAR_IQ16;
        return radar_iq16_scale(values, count, exponent);
    }
    int leastBit = DBL_MAX_EXP;
    for (size_t i = 0; i < count; i++) {
        const double value = values[i];
        if (!isfinite(value) || (value == 0.0 && signbit(value))) {
            *format = RADAR_F64;
            *exponent = 0;
            return 1;
        }
        if (value != 0.0) {
            const int bit = radar_lsb_exponent(value);
            if (bit < leastBit) leastBit = bit;
        }
    }
    *exponent = leastBit < 0 ? leastBit : 0;
    *format = radar_fixed_width(values, count, *exponent);
    if (*format == RADAR_F64 && leastBit > 0) {
        *exponent = leastBit;
        *format = radar_fixed_width(values, count, leastBit);
    }
    if (*format == RADAR_F64) *exponent = 0;
    return 1;
}

static inline int radar_compression_taps(const char *name)
{
    return !strcmp(name, "short_taps") || !strcmp(name, "long_taps");
}

/* Preserve an exact fixed representation whenever one exists. If a tap vector
 * would require floating point, scale its peak into the signed 64-bit range.
 * Nonfinite taps have no fixed encoding. */
static inline int radar_record_numbers_format(const char *name, const double *values, size_t count,
                                              RadarNumberFormat *format, int *exponent)
{
    if (!radar_numbers_format(values, count, !strcmp(name, "W"), format, exponent)) return 0;
    if (*format != RADAR_F64 || !radar_compression_taps(name)) return 1;

    double peak = 0.0;
    for (size_t i = 0; i < count; i++) {
        if (!isfinite(values[i])) return 0;
        peak = fmax(peak, fabs(values[i]));
    }
    *format = RADAR_I64;
    *exponent = 0;
    if (peak != 0.0) {
        int peakExponent;
        frexp(peak, &peakExponent);
        const int leastBit = DBL_MIN_EXP - DBL_MANT_DIG;
        *exponent = peakExponent - 63 < leastBit ? leastBit : peakExponent - 63;
    }
    return 1;
}

/* The selected fixed format guarantees that this rounded code is in range. */
static inline int64_t radar_fixed_code(double value, int exponent)
{
    return (int64_t)round(ldexp(value, -exponent));
}

#endif
