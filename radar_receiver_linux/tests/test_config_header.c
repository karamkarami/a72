/* Compile a header written by radar_export_config and compare its configuration
 * with the independently decoded binary export of the same channel selection. */
#include "radar_rx.h"
#include RADAR_CONFIG_HEADER

#include <stdio.h>
#include <stdlib.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); exit(1); } } while (0)

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    RadarConfig embedded, file;
    char err[256];
    CHECK(radar_config_load_default(&embedded, err, sizeof err) == 0);
    CHECK(radar_config_load(argv[1], &file, err, sizeof err) == 0);

    const int selected[] = {7, 3, 6, 1};  /* four distinct channels, in export order */
    CHECK(cfg.nCh == 24 && cfg.nBeams == 20 && cfg.nChUsed == 4);
    CHECK(sizeof cfg.W / sizeof cfg.W[0] == 2 * 20 * 4);
    CHECK(embedded.nCh == cfg.nCh && file.nCh == cfg.nCh);
    CHECK(embedded.nBeams == cfg.nBeams && file.nBeams == cfg.nBeams);
    CHECK(embedded.nChUsed == cfg.nChUsed && file.nChUsed == cfg.nChUsed);
    CHECK(embedded.nDdc == cfg.nDdc && file.nDdc == cfg.nDdc);
    CHECK(embedded.alpha == cfg.alpha && file.alpha == cfg.alpha);
    for (int c = 0; c < embedded.nChUsed; c++) {
        CHECK(cfg.chDbf[c] == selected[c]);
        CHECK(embedded.chDbf[c] == selected[c] && file.chDbf[c] == selected[c]);
        for (int b = 0; b < embedded.nBeams; b++) {
            size_t dst = (size_t)b * embedded.nChUsed + c;
            size_t src = 2 * ((size_t)c * embedded.nBeams + b);
            CHECK(embedded.wRe[dst] == (float)cfg.W[src] && embedded.wRe[dst] == file.wRe[dst]);
            CHECK(embedded.wIm[dst] == (float)cfg.W[src + 1] && embedded.wIm[dst] == file.wIm[dst]);
        }
    }

    radar_config_free(&embedded);
    radar_config_free(&file);
    return 0;
}
