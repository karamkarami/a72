/* Inspect an independently exported catalog and reconstruct one mode's legacy
 * records. The Octave/MATLAB test compares every byte for each available ID. */
#include "radar_config.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const RadarCatalogValue *field(const RadarCatalogGroup *group, const char *name)
{
    for (size_t i = 0; i < group->count; ++i)
        if (strcmp(group->fields[i].path, name) == 0) return &group->fields[i].value;
    return NULL;
}

int main(int argc, char **argv)
{
    if (argc != 6) return 1;
    const int id = atoi(argv[1]);
    const int index = atoi(argv[2]);
    if (cfg.modeCount != 3 || index < 0 || (size_t)index >= cfg.modeCount) return 1;
    const RadarCatalogMode *mode = &cfg.modes[index];
    if (mode->number != id || strcmp(mode->name, argv[3]) != 0 || !mode->recordCount ||
        cfg.activeMode != 2 || strcmp(cfg.activeName, argv[4]) != 0) return 1;

    const RadarCatalogValue *port = field(&cfg.general, "board.port");
    const RadarCatalogValue *limits = field(&cfg.general, "headerProbe.limits");
    if (!port || port->kind != RADAR_NUMBER || !port->numbers || port->numbers[0] != 30142 ||
        !limits || limits->kind != RADAR_NUMBER || limits->rows != 1 || limits->cols != 6 ||
        !signbit(limits->numbers[0]) || limits->numbers[1] != INFINITY ||
        limits->numbers[2] != -INFINITY || !isnan(limits->numbers[3]) ||
        !(limits->numbers[4] > 1e308) || !(limits->numbers[5] > 0 && limits->numbers[5] < 1e-307))
        return 1;
    if (!field(&mode->settings, "ant.availableRpm") || field(&mode->settings, "board.port")) return 1;

    const RadarCatalogValue *unique = field(&mode->settings, "custom.onlySeven");
    if (field(&cfg.general, "custom.onlySeven")) return 1;
    if (id == 7) {
        if (!unique || unique->kind != RADAR_NUMBER || !unique->numbers || unique->numbers[0] != 30149 ||
            !field(&mode->settings, "track.method")) return 1;
    } else if (unique) {
        return 1;
    }

    FILE *out = fopen(argv[5], "wb");
    if (!out) return 1;
    const uint32_t header[] = {2, (uint32_t)mode->recordCount};
    fwrite("RADRXCFG", 1, 8, out);
    fwrite(header, sizeof header, 1, out);
    for (size_t i = 0; i < mode->recordCount; ++i) {
        const RadarConfigRecord *r = &mode->records[i];
        const uint32_t dims[] = {r->isComplex, r->rows, r->cols};
        const size_t count = (size_t)r->rows * r->cols * (1 + r->isComplex);
        fwrite(r->name, 1, 32, out);
        fwrite(dims, sizeof dims, 1, out);
        fwrite(r->data, sizeof *r->data, count, out);
    }
    const int failed = ferror(out);
    return fclose(out) != 0 || failed;
}
