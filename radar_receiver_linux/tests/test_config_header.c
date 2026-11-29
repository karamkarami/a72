/* Compile the exact exported catalog, exercise both of its modes, and compare
 * the active mode's embedded receiver records with an independent binary export. */
#include "radar_rx.h"
#include "mfile.h"
#include RADAR_CONFIG_HEADER

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); exit(1); } } while (0)

static const RadarConfigRecord *record(const RadarCatalogMode *mode, const char *name)
{
    for (size_t i = 0; i < mode->recordCount; i++)
        if (strcmp(mode->records[i].name, name) == 0) return &mode->records[i];
    fprintf(stderr, "Mode %d lacks receiver record %s\n", mode->number, name);
    exit(1);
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
    CHECK(argc == 2);
    CHECK(cfg.modeCount == 2 && cfg.activeMode == 2 && strcmp(cfg.activeName, "long_range_mode") == 0);
    const RadarCatalogMode *mode = &cfg.modes[0], *other = &cfg.modes[1];
    CHECK(mode->number == 2 && strcmp(mode->name, cfg.activeName) == 0);
    CHECK(other->number == 0 && strcmp(other->name, "medium_mode") == 0);
    CHECK(record(other, "radarMode")->data[0] == other->number);
    check_mode(NULL, 0, mode->number, mode->name, "lfm");
    const char *change[] = { "cfg.modes.active = 0; cfg = apply_radar_mode(cfg);" };
    check_mode(change, 1, other->number, other->name, "phasecode");
    const char *missing[] = { "cfg.modes.active = 1; cfg = apply_radar_mode(cfg);" };
    char err[512];
    CHECK(radar_catalog_eval(missing, 1, err, sizeof err) == NULL && err[0] != '\0');

    RadarConfig embedded, file;
    CHECK(radar_config_load_default(&embedded, err, sizeof err) == 0);
    CHECK(radar_config_load(argv[1], &file, err, sizeof err) == 0);
    CHECK(embedded.radarMode == mode->number && embedded.radarMode == file.radarMode);
    CHECK(strcmp(embedded.radarModeName, mode->name) == 0);

    const int selected[] = {7, 3, 6, 1};  /* four distinct channels, in export order */
    const RadarConfigRecord *weights = record(mode, "W");
    CHECK(weights->isComplex && weights->rows == 20 && weights->cols == 4);
    CHECK(embedded.nCh == 24 && embedded.nCh == file.nCh);
    CHECK(embedded.nBeams == 20 && embedded.nBeams == file.nBeams);
    CHECK(embedded.nChUsed == 4 && embedded.nChUsed == file.nChUsed);
    CHECK(embedded.nDdc == file.nDdc && embedded.alpha == file.alpha);
    for (int c = 0; c < embedded.nChUsed; c++) {
        CHECK(embedded.chDbf[c] == selected[c] && file.chDbf[c] == selected[c]);
        for (int b = 0; b < embedded.nBeams; b++) {
            size_t dst = (size_t)b * embedded.nChUsed + c;
            size_t src = 2 * ((size_t)c * embedded.nBeams + b);
            CHECK(embedded.wRe[dst] == (float)weights->data[src] && embedded.wRe[dst] == file.wRe[dst]);
            CHECK(embedded.wIm[dst] == (float)weights->data[src + 1] && embedded.wIm[dst] == file.wIm[dst]);
        }
    }
    radar_config_free(&embedded);
    radar_config_free(&file);
    return 0;
}
