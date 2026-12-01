/* Compile the exact exported catalog, exercise both of its modes, and compare
 * the active mode's embedded receiver records with an independent binary export. */
#include "radar_rx.h"
#include "tracker_ekf.h"
#include "mfile.h"
#include "catalog_numeric.h"
#include "config_records.h"
#include RADAR_CONFIG_HEADER

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); exit(1); } } while (0)

#include "check_filter_taps.h"

/* Fixed-point storage ends at configuration import. Plot measurements and the
 * tracker state and covariance use the original double-precision interface. */
#define IS_DOUBLE(v) _Generic((v), double: 1, default: 0)
_Static_assert(IS_DOUBLE(((Detection *)0)->power) && IS_DOUBLE(((Detection *)0)->range_m) &&
               IS_DOUBLE(((RadarConfig *)0)->minExtent_deg), "plot extractor precision");
_Static_assert(IS_DOUBLE(((TrackState *)0)->x[0]) && IS_DOUBLE(((TrackState *)0)->P[0]) &&
               IS_DOUBLE(((RadarConfig *)0)->trackGate), "tracker precision");
#undef IS_DOUBLE

static const RadarCatalogRecord *record(const RadarCatalogMode *mode, const char *name)
{
    for (size_t i = 0; i < mode->recordCount; i++)
        if (strcmp(mode->records[i].name, name) == 0) return &mode->records[i];
    fprintf(stderr, "Mode %d lacks receiver record %s\n", mode->number, name);
    exit(1);
}

/* RADRXCFG stores 32-bit metadata and IEEE binary64 payloads in little-endian order.
 * Decode the independent export directly, before the receiver converts it to floats. */
static uint64_t read_le(FILE *f, int bytes)
{
    uint64_t bits = 0;
    for (int i = 0; i < bytes; i++) {
        int c = fgetc(f);
        CHECK(c != EOF);
        bits |= (uint64_t)c << (8 * i);
    }
    return bits;
}

static double read_double(FILE *f)
{
    const uint64_t bits = read_le(f, 8);
    double value;
    memcpy(&value, &bits, sizeof value);
    return value;
}

static int16_t expected_weight(double x, double unit)
{
    double code = round(x / unit);
    if (code > INT16_MAX) code = INT16_MAX;
    if (code < INT16_MIN) code = INT16_MIN;
    return (int16_t)code;
}

static void check_binary(const char *path, const RadarCatalogMode *mode)
{
    FILE *f = fopen(path, "rb");
    CHECK(f);
    char magic[8];
    CHECK(fread(magic, 1, sizeof magic, f) == sizeof magic && memcmp(magic, "RADRXCFG", 8) == 0);
    CHECK(read_le(f, 4) == 2 && read_le(f, 4) == mode->recordCount);
    for (size_t i = 0; i < mode->recordCount; i++) {
        const RadarCatalogRecord *r = &mode->records[i];
        char name[33] = "";
        CHECK(fread(name, 1, 32, f) == 32 && strcmp(name, r->name) == 0);
        const int binaryComplex = (int)read_le(f, 4);
        CHECK(read_le(f, 4) == r->rows && read_le(f, 4) == r->cols);
        const size_t count = (size_t)r->rows * r->cols;
        CHECK(radar_numbers_valid(&r->values, count * (1 + r->isComplex)));
        if (strcmp(name, "W") == 0) {
            CHECK(r->isComplex == 1 && r->values.format == RADAR_IQ16 && r->values.exponent == -15);
            const double unit = ldexp(1.0, r->values.exponent);
            const RadarComplexI16 *weights = r->values.data;
            for (size_t k = 0; k < count; k++) {
                const double re = read_double(f), im = binaryComplex ? read_double(f) : 0.0;
                CHECK(weights[k].re == expected_weight(re, unit) && weights[k].im == expected_weight(im, unit));
                const double reBound = re > INT16_MAX * unit ? unit : unit / 2;
                const double imBound = im > INT16_MAX * unit ? unit : unit / 2;
                CHECK(fabs(re - weights[k].re * unit) <= reBound && fabs(im - weights[k].im * unit) <= imBound);
                CHECK(radar_number_at(&r->values, 2 * k) == weights[k].re * unit);
                CHECK(radar_number_at(&r->values, 2 * k + 1) == weights[k].im * unit);
            }
        } else if (strcmp(name, "short_taps") == 0 || strcmp(name, "long_taps") == 0) {
            CHECK(binaryComplex == (int)r->isComplex);
            check_filter_taps(f, &r->values, read_double);
        } else {
            CHECK(binaryComplex == (int)r->isComplex && r->values.format != RADAR_IQ16);
            for (size_t k = 0; k < count * (1 + r->isComplex); k++) {
                const double expected = read_double(f), actual = radar_number_at(&r->values, k);
                CHECK((isnan(actual) && isnan(expected)) || memcmp(&actual, &expected, sizeof actual) == 0);
            }
        }
    }
    CHECK(fgetc(f) == EOF && !ferror(f));
    CHECK(fclose(f) == 0);
}

static void check_mode(const char *const *overrides, int count, int number, const char *name, const char *wave)
{
    char err[512];
    MValue *settings = radar_catalog_eval(overrides, count, err, sizeof err);
    if (!settings) fprintf(stderr, "%s\n", err);
    CHECK(settings);
    const MValue *active = mvalue_get(settings, "modes.active");
    const MValue *label = mvalue_get(settings, "modes.name");
    const MValue *available = mvalue_get(settings, "modes.available");
    const MValue *waveform = mvalue_get(settings, "wave.short.type");
    const MValue *port = mvalue_get(settings, "board.replyPort");
    CHECK(active && active->type == MV_NUM && active->re[0] == number);
    CHECK(label && label->type == MV_STR && strcmp(label->str, name) == 0);
    CHECK(available && available->type == MV_NUM && available->rows * available->cols == 2);
    CHECK(available->re[0] == 2 && available->re[1] == 0);
    CHECK(waveform && waveform->type == MV_STR && strcmp(waveform->str, wave) == 0);
    CHECK(port && port->type == MV_NUM && port->re[0] == 15100);
    mvalue_free(settings);
}

int main(int argc, char **argv)
{
    CHECK(argc == 3);
    CHECK(cfg.modeCount == 2 && cfg.activeMode == 2 && strcmp(cfg.activeName, "long_range_mode") == 0);
    const RadarCatalogMode *mode = &cfg.modes[0], *other = &cfg.modes[1];
    CHECK(mode->number == 2 && strcmp(mode->name, cfg.activeName) == 0);
    CHECK(other->number == 0 && strcmp(other->name, "medium_mode") == 0);
    CHECK(radar_number_at(&record(other, "radarMode")->values, 0) == other->number);
    check_binary(argv[1], mode);
    check_binary(argv[2], other);
    check_mode(NULL, 0, mode->number, mode->name, "lfm");
    const char *change[] = { "cfg.modes.active = 0; cfg = apply_radar_mode(cfg);" };
    check_mode(change, 1, other->number, other->name, "phasecode");
    const char *missing[] = { "cfg.modes.active = 1; cfg = apply_radar_mode(cfg);" };
    char err[512];
    CHECK(radar_catalog_eval(missing, 1, err, sizeof err) == NULL && err[0] != '\0');

    RadarConfig embedded, file, rebuilt;
    CHECK(radar_config_load_default(&embedded, err, sizeof err) == 0);
    CHECK(radar_config_load(argv[1], &file, err, sizeof err) == 0);
    CHECK(radar_export_run(&cfg, NULL, 0, &rebuilt, err, sizeof err) == 0);
    for (int p = 0; p < N_PULSES; p++) {
        CHECK(embedded.pulse[p].nTaps > 0 && embedded.pulse[p].nTaps == rebuilt.pulse[p].nTaps);
        const size_t bytes = (size_t)embedded.pulse[p].nTaps * sizeof *embedded.pulse[p].tapsRe;
        CHECK(memcmp(embedded.pulse[p].tapsRe, rebuilt.pulse[p].tapsRe, bytes) == 0);
        CHECK(memcmp(embedded.pulse[p].tapsIm, rebuilt.pulse[p].tapsIm, bytes) == 0);
    }
    radar_config_free(&rebuilt);
    CHECK(embedded.radarMode == mode->number && embedded.radarMode == file.radarMode);
    CHECK(strcmp(embedded.radarModeName, mode->name) == 0);

    CHECK(embedded.minExtent_deg == file.minExtent_deg && embedded.meanPri_s == file.meanPri_s);
    CHECK(embedded.minHits == file.minHits && embedded.maxMiss == file.maxMiss);
    CHECK(embedded.trackGate == file.trackGate && embedded.trackGateVr == file.trackGateVr);
    CHECK(memcmp(embedded.trackSigma, file.trackSigma, sizeof embedded.trackSigma) == 0);
    CHECK(memcmp(embedded.trackQ, file.trackQ, sizeof embedded.trackQ) == 0);

    const int selected[] = {7, 3, 6, 1};  /* four distinct channels, in export order */
    const RadarCatalogRecord *weights = record(mode, "W");
    CHECK(weights->isComplex && weights->rows == 20 && weights->cols == 4);
    CHECK(record(mode, "nCh")->values.format == RADAR_I16 && record(mode, "nCh")->values.exponent == 0);
    CHECK(embedded.nCh == 24 && embedded.nCh == file.nCh);
    CHECK(embedded.nBeams == 20 && embedded.nBeams == file.nBeams);
    CHECK(embedded.nChUsed == 4 && embedded.nChUsed == file.nChUsed);
    CHECK(embedded.nDdc == file.nDdc && embedded.alpha == file.alpha);
    for (int c = 0; c < embedded.nChUsed; c++) {
        CHECK(embedded.chDbf[c] == selected[c] && file.chDbf[c] == selected[c]);
        for (int b = 0; b < embedded.nBeams; b++) {
            size_t dst = (size_t)b * embedded.nChUsed + c;
            size_t src = 2 * ((size_t)c * embedded.nBeams + b);
            CHECK(embedded.wRe[dst] == (float)radar_number_at(&weights->values, src));
            CHECK(embedded.wIm[dst] == (float)radar_number_at(&weights->values, src + 1));
        }
    }
    radar_config_free(&embedded);
    radar_config_free(&file);
    return 0;
}
