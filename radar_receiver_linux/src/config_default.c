#include "catalog_checksum.h"
#include "config_records.h"
#include "radar_rx.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

int radar_config_load_mode(const RadarCatalog *catalog, int number, RadarConfig *out, char *err, size_t errLen)
{
    memset(out, 0, sizeof *out);
    const char *invalid = radar_catalog_metadata_error(catalog);
    if (invalid) {
        if (err && errLen) snprintf(err, errLen, "%s", invalid);
        return -1;
    }
    for (size_t i = 0; i < catalog->modeCount; i++) {
        const RadarCatalogMode *mode = &catalog->modes[i];
        if (mode->number != number) continue;
        if (mode->recordCount > INT_MAX || !mode->records || !mode->name) break;
        if (!radar_catalog_group_current(&catalog->general) || !radar_catalog_group_current(&mode->settings)) {
            if (err && errLen) snprintf(err, errLen, "the source settings for mode %d differ from its prepared records", number);
            return RADAR_CONFIG_REBUILD;
        }
        if (radar_config_from_records(catalog, mode->records, (int)mode->recordCount, out, err, errLen) != 0)
            return -1;
        if (out->radarMode != number) {
            radar_config_free(out);
            if (err && errLen) snprintf(err, errLen, "prepared receiver records do not belong to mode %d", number);
            return -1;
        }
        snprintf(out->radarModeName, sizeof out->radarModeName, "%s", mode->name);
        return 0;
    }
    if (err && errLen) snprintf(err, errLen, "no compiled receiver configuration for mode %d", number);
    return -1;
}

int radar_config_load_default(RadarConfig *out, char *err, size_t errLen)
{
    const RadarCatalog *catalog = radar_catalog();
    return radar_config_load_mode(catalog, catalog->activeMode, out, err, errLen);
}
