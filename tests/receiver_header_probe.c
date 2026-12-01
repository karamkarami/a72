/* Compare each independently exported mode to the legacy numeric interchange file. */
#include "radar_config.h"
#include "catalog_numeric.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expression) do { if (!(expression)) { \
    fprintf(stderr, "catalog mismatch at line %d: %s\n", __LINE__, #expression); exit(1); \
} } while (0)

#include "../radar_receiver_linux/tests/check_filter_taps.h"

static const RadarCatalogValue *field(const RadarCatalogGroup *group, const char *name)
{
    for (size_t i = 0; i < group->count; ++i)
        if (strcmp(group->fields[i].path, name) == 0) return &group->fields[i].value;
    return NULL;
}

static const RadarNumbers *numbers(const RadarCatalogGroup *group, const char *name, size_t count, RadarNumberFormat format)
{
    const RadarCatalogValue *v = field(group, name);
    CHECK(v && v->kind == RADAR_NUMBER && radar_numbers_valid(&v->numbers, count) && v->numbers.format == format);
    return &v->numbers;
}

static double read_double(FILE *file)
{
    double value;
    CHECK(fread(&value, sizeof value, 1, file) == 1);
    return value;
}

static void check_weight(double reference, int16_t stored, int exponent)
{
    const double step = ldexp(1.0, exponent);
    const double nearest = round(reference / step);
    const int endpoint = exponent == -15 && nearest == 32768 && reference <= 1.0;
    CHECK(stored == (endpoint ? 32767.0 : nearest));
    CHECK(fabs(ldexp(stored, exponent) - reference) <= step * (endpoint ? 1.0 : 0.5));
}

static void compare_records(FILE *file, const RadarCatalogMode *mode, int exponent)
{
    char magic[8];
    uint32_t header[2];
    CHECK(fread(magic, 1, sizeof magic, file) == sizeof magic && !memcmp(magic, "RADRXCFG", 8));
    CHECK(fread(header, sizeof header, 1, file) == 1 && header[0] == 2 && header[1] == mode->recordCount);
    int weights = 0;
    for (size_t i = 0; i < mode->recordCount; ++i) {
        const RadarCatalogRecord *r = &mode->records[i];
        char name[32];
        uint32_t dims[3];
        CHECK(fread(name, sizeof name, 1, file) == 1 && !memcmp(r->name, name, sizeof name));
        CHECK(fread(dims, sizeof dims, 1, file) == 1 && dims[0] <= 1 && dims[1] == r->rows && dims[2] == r->cols);
        const size_t cells = (size_t)r->rows * r->cols;
        CHECK(radar_numbers_valid(&r->values, cells * (1 + r->isComplex)));
        if (!strcmp(r->name, "W")) {
            CHECK(r->isComplex == 1 && r->values.format == RADAR_IQ16 && r->values.exponent == exponent);
            CHECK(dims[0] == (uint32_t)(exponent == -15));  /* normalized complex vs. custom real matrix */
            const RadarComplexI16 *iq = r->values.data;
            for (size_t j = 0; j < cells; ++j) {
                check_weight(read_double(file), iq[j].re, exponent);
                check_weight(dims[0] ? read_double(file) : 0.0, iq[j].im, exponent);
            }
            ++weights;
        } else if (!strcmp(r->name, "short_taps") || !strcmp(r->name, "long_taps")) {
            CHECK(r->isComplex == dims[0]);
            check_filter_taps(file, &r->values, read_double);
        } else {
            CHECK(r->isComplex == dims[0] && r->values.format != RADAR_IQ16);
            for (size_t j = 0; j < r->values.count; ++j) {
                const double reference = read_double(file), actual = radar_number_at(&r->values, j);
                CHECK(!memcmp(&reference, &actual, sizeof reference));
            }
        }
    }
    CHECK(weights == 1 && fgetc(file) == EOF && !ferror(file));
}

int main(int argc, char **argv)
{
    CHECK(argc == 7);
    const int id = atoi(argv[1]), index = atoi(argv[2]);
    CHECK(cfg.modeCount == 3 && index >= 0 && (size_t)index < cfg.modeCount);
    const RadarCatalogMode *mode = &cfg.modes[index];
    CHECK(mode->number == id && !strcmp(mode->name, argv[3]) && mode->recordCount);
    CHECK(cfg.activeMode == 2 && !strcmp(cfg.activeName, argv[4]));
    CHECK(radar_number_at(numbers(&cfg.general, "board.port", 1, RADAR_I16), 0) == 30142);

    const RadarNumbers *limits = numbers(&cfg.general, "headerProbe.limits", 6, RADAR_F64);
    CHECK(signbit(radar_number_at(limits, 0)) && radar_number_at(limits, 1) == INFINITY &&
          radar_number_at(limits, 2) == -INFINITY && isnan(radar_number_at(limits, 3)) &&
          radar_number_at(limits, 4) > 1e308 && radar_number_at(limits, 5) > 0 && radar_number_at(limits, 5) < 1e-307);
    const RadarNumbers *range = numbers(&cfg.general, "headerProbe.range", 2, RADAR_F64);
    CHECK(radar_number_at(range, 0) == radar_number_at(limits, 4) && radar_number_at(range, 1) == radar_number_at(limits, 5));
    const RadarNumbers *fraction = numbers(&cfg.general, "headerProbe.fraction", 2, RADAR_I16);
    CHECK(fraction->exponent == -2 && radar_number_at(fraction, 0) == -.25 && radar_number_at(fraction, 1) == .75);
    CHECK(field(&mode->settings, "ant.availableRpm") && !field(&mode->settings, "board.port"));
    CHECK(!field(&cfg.general, "custom.onlySeven"));
    if (id == 7) {
        CHECK(radar_number_at(numbers(&mode->settings, "custom.onlySeven", 1, RADAR_I16), 0) == 30149);
        CHECK(field(&mode->settings, "track.method"));
    } else CHECK(!field(&mode->settings, "custom.onlySeven"));

    FILE *file = fopen(argv[5], "rb");
    CHECK(file);
    compare_records(file, mode, atoi(argv[6]));
    CHECK(fclose(file) == 0);
    return 0;
}
