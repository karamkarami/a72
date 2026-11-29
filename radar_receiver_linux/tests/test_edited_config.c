/* The native catalog was edited from 24 to 16 elements after export. Each mode's
 * prepared records still describe 24. The receiver settings path must derive 16. */
#include "radar_rx.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void)
{
    char err[512] = "";
    BoardInfo *board = calloc(1, sizeof *board);
    if (!board) return 1;
    int ok = board_info_load(radar_catalog(), NULL, 0, board, err, sizeof err) == 0 && board->nModes > 1;
    for (int i = 0; ok && i < board->nModes; i++) {
        const ModeInfo *mode = &board->modes[i];
        RadarConfig cfg;
        ok = board_build_config(board, mode->mode, &mode->defaults, &cfg, err, sizeof err) == 0;
        if (ok) {
            ok = cfg.nCh == 16 && cfg.nChUsed == 16 && cfg.nBeams == 20 &&
                 cfg.radarMode == mode->mode && strcmp(cfg.radarModeName, mode->name) == 0;
            radar_config_free(&cfg);
        }
    }
    free(board);
    if (!ok) fprintf(stderr, "Failed to apply the edited settings: %s\n", err);
    return ok ? 0 : 1;
}
