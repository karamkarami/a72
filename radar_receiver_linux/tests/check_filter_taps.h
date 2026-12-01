#ifndef TEST_CHECK_FILTER_TAPS_H
#define TEST_CHECK_FILTER_TAPS_H

/* Both header producers are tested against the original binary64 interchange
 * values. Read the stored integers directly so a one-bit error in a wide
 * coefficient cannot disappear when the runtime converts it to double. */
static void check_filter_taps(FILE *file, const RadarNumbers *stored, double (*read_component)(FILE *))
{
    const size_t count = stored->count;
    CHECK(count > 0 && count <= SIZE_MAX / sizeof(double));
    double *reference = malloc(count * sizeof *reference);
    CHECK(reference);
    double peak = 0;
    for (size_t i = 0; i < count; i++) {
        reference[i] = read_component(file);
        CHECK(isfinite(reference[i]));
        peak = fmax(peak, fabs(reference[i]));
    }

    RadarNumberFormat exact;
    int exponent;
    CHECK(radar_numbers_format(reference, count, 0, &exact, &exponent));
    if (exact == RADAR_F64) {
        exponent = peak == 0 ? 0 : ilogb(peak) - 62;
        if (exponent < DBL_MIN_EXP - DBL_MANT_DIG) exponent = DBL_MIN_EXP - DBL_MANT_DIG;
        CHECK(stored->format == RADAR_I64);
    } else {
        CHECK(stored->format == exact);
    }
    CHECK(stored->exponent == exponent);
    for (size_t i = 0; i < count; i++) {
        const double scaled = ldexp(reference[i], -exponent);
        const double nearest = round(scaled);
        CHECK(nearest >= -0x1p63 && nearest < 0x1p63);
        int64_t code;
        switch (stored->format) {
        case RADAR_I16: code = ((const int16_t *)stored->data)[i]; break;
        case RADAR_I32: code = ((const int32_t *)stored->data)[i]; break;
        case RADAR_I64: code = ((const int64_t *)stored->data)[i]; break;
        default: CHECK(0); return;
        }
        CHECK(code == (int64_t)nearest);
        if (exact != RADAR_F64) CHECK(scaled == nearest);
        CHECK(fabs(scaled - nearest) <= 0.5);
    }
    free(reference);
}

#endif
