/* On-disk binary compatibility is covered by test_config_header; these tests
 * exercise native typed constants and the choice of one scale per field. */
#include "catalog_numeric.h"

#include <float.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

_Static_assert(sizeof(RadarComplexI16) == 2 * sizeof(int16_t) &&
               offsetof(RadarComplexI16, im) == sizeof(int16_t), "expected adjacent int16 real and imaginary components");

static void exact(const double *source, size_t count, RadarNumberFormat expectedFormat, int expectedExponent)
{
    RadarNumberFormat format;
    int exponent = 0;
    CHECK(radar_numbers_format(source, count, 0, &format, &exponent));
    CHECK(format == expectedFormat && exponent == expectedExponent);
    int16_t small[8];
    int32_t medium[8];
    int64_t large[8];
    CHECK(count <= 8);
    RadarNumbers numbers = {.format = format, .exponent = exponent, .count = count, .data = source};
    for (size_t i = 0; format != RADAR_F64 && i < count; i++) {
        const double code = scalbn(source[i], -exponent);
        CHECK(code == trunc(code));
        switch (format) {
        case RADAR_I16: small[i] = (int16_t)code; numbers.data = small; break;
        case RADAR_I32: medium[i] = (int32_t)code; numbers.data = medium; break;
        case RADAR_I64: large[i] = (int64_t)code; numbers.data = large; break;
        default: CHECK(0);
        }
    }
    CHECK(radar_numbers_valid(&numbers, count));
    for (size_t i = 0; i < count; i++) {
        double decoded = radar_number_at(&numbers, i);
        CHECK((isnan(source[i]) && isnan(decoded)) || memcmp(&source[i], &decoded, sizeof decoded) == 0);
    }
}

static void test_iq16(void)
{
    const double source[] = {-1.0, 1.0, -0.5, 0.5, -0x1.8p-15, 0x1.8p-15, 0x1p-16, -0x1p-16, 0.0, -0.0};
    const int16_t expected[] = {INT16_MIN, INT16_MAX, -16384, 16384, -2, 2, 1, -1, 0, 0};
    RadarComplexI16 iq[5];
    RadarNumberFormat format;
    int exponent;
    CHECK(radar_numbers_format(source, 10, 1, &format, &exponent));
    CHECK(format == RADAR_IQ16 && exponent == -15);
    for (size_t i = 0; i < 5; i++) {
        iq[i].re = radar_iq16_quantize(source[2 * i], exponent);
        iq[i].im = radar_iq16_quantize(source[2 * i + 1], exponent);
        CHECK(iq[i].re == expected[2 * i] && iq[i].im == expected[2 * i + 1]);
    }
    const RadarNumbers numbers = {.format = format, .exponent = exponent, .count = 10, .data = iq};
    CHECK(radar_numbers_valid(&numbers, 10));
    for (size_t i = 0; i < 10; i++) CHECK(radar_number_at(&numbers, i) == ldexp((double)expected[i], -15));

    const double wide[] = {3.0, -2.5};
    CHECK(radar_numbers_format(wide, 2, 1, &format, &exponent) && format == RADAR_IQ16 && exponent == -13);
    CHECK(radar_iq16_quantize(wide[0], exponent) == 24576 && radar_iq16_quantize(wide[1], exponent) == -20480);
    CHECK(!radar_numbers_format((const double[]){NAN, 0}, 2, 1, &format, &exponent));
    CHECK(!radar_numbers_format((const double[]){0, INFINITY}, 2, 1, &format, &exponent));
    CHECK(!radar_numbers_valid(&(RadarNumbers){.format = RADAR_IQ16, .count = 1, .data = iq}, 1));
}

static void test_filter_storage(void)
{
    const double values[] = {1, -1, 0x1p-63, -0x1p-63, 0x1p-66, -0.0};
    const int64_t full = INT64_C(1) << 62;
    const int64_t codes[] = {full, -full, 1, -1, 0, 0};
    RadarNumberFormat format;
    int exponent;
    CHECK(radar_record_numbers_format("short_taps", values, 6, &format, &exponent));
    CHECK(format == RADAR_I64 && exponent == -62);
    for (size_t i = 0; i < 6; i++) CHECK(radar_fixed_code(values[i], exponent) == codes[i]);
    CHECK(radar_record_numbers_format("long_taps", (const double[]){0.25, -0.75}, 2, &format, &exponent));
    CHECK(format == RADAR_I16 && exponent == -2);
    CHECK(radar_record_numbers_format("long_taps", (const double[]){-0.0, DBL_TRUE_MIN}, 2, &format, &exponent));
    CHECK(format == RADAR_I64 && exponent == DBL_MIN_EXP - DBL_MANT_DIG);
    CHECK(radar_fixed_code(DBL_TRUE_MIN, exponent) == 1);
    CHECK(radar_record_numbers_format("long_taps", (const double[]){DBL_MAX, DBL_TRUE_MIN}, 2, &format, &exponent));
    CHECK(format == RADAR_I64 && exponent == DBL_MAX_EXP - 63);
    CHECK(ldexp((double)radar_fixed_code(DBL_MAX, exponent), exponent) == DBL_MAX);
    CHECK(radar_fixed_code(DBL_TRUE_MIN, exponent) == 0);
    CHECK(!radar_record_numbers_format("short_taps", (const double[]){NAN}, 1, &format, &exponent));
    CHECK(!radar_record_numbers_format("long_taps", (const double[]){INFINITY}, 1, &format, &exponent));
    CHECK(radar_record_numbers_format("long_pulse", values, 6, &format, &exponent) && format == RADAR_F64);
}

int main(void)
{
    exact((const double[]){-32768, 32767, 0, 32767}, 4, RADAR_I16, 0);
    exact((const double[]){-2147483648.0, 2147483647.0, -32769, 32768}, 4, RADAR_I32, 0);
    exact((const double[]){-0x1p63, 0x1.fffffffffffffp62, 2147483648.0}, 3, RADAR_I64, 0);
    exact((const double[]){0.25, -0.5, 0.75}, 3, RADAR_I16, -2);
    exact((const double[]){0.0, -0.0, INFINITY, -INFINITY, NAN}, 5, RADAR_F64, 0);
    exact((const double[]){DBL_TRUE_MIN, 2 * DBL_TRUE_MIN}, 2, RADAR_I16, DBL_MIN_EXP - DBL_MANT_DIG);
    exact((const double[]){DBL_MAX}, 1, RADAR_I64, DBL_MAX_EXP - DBL_MANT_DIG);
    exact((const double[]){DBL_TRUE_MIN, DBL_MAX}, 2, RADAR_F64, 0);
    CHECK(radar_numbers_valid(&(RadarNumbers){.format = RADAR_I16}, 0));
    CHECK(!radar_numbers_valid(&(RadarNumbers){.format = RADAR_I16, .count = 1}, 1));
    CHECK(!radar_numbers_valid(&(RadarNumbers){.format = RADAR_I16}, 1));
    CHECK(!radar_numbers_valid(&(RadarNumbers){.format = (RadarNumberFormat)-1}, 0));
    CHECK(!radar_numbers_valid(&(RadarNumbers){.format = RADAR_F64, .exponent = -1}, 0));
    CHECK(!radar_numbers_valid(&(RadarNumbers){.format = RADAR_IQ16, .exponent = -16}, 0));
    const RadarNumbers overflow = {.format = RADAR_I16, .exponent = DBL_MAX_EXP - 1, .count = 1,
                                   .data = (const int16_t[]){4}};
    CHECK(!radar_numbers_valid(&overflow, 1));
    test_iq16();
    test_filter_storage();
    return 0;
}
