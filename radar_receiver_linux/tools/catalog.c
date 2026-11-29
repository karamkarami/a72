/* Only this translation unit includes the generated configuration catalog. */
#include "../config/catalog_types.h"
#include <stdlib.h>
#include <string.h>

#ifndef RADAR_CONFIG_HEADER
#define RADAR_CONFIG_HEADER "../config/radar_config.h"
#endif
#include RADAR_CONFIG_HEADER

#ifndef RADAR_SOURCE_DIR
#define RADAR_SOURCE_DIR "."
#endif

const RadarCatalog *radar_catalog(void)
{
    return &cfg;
}

const char *radar_catalog_metadata_error(const RadarCatalog *catalog)
{
    if (!catalog || !catalog->activeName || !catalog->modes || !catalog->modeCount || catalog->modeCount > 8)
        return "invalid compiled mode catalog";
    unsigned used = 0;
    const char *activeName = NULL;
    for (size_t i = 0; i < catalog->modeCount; i++) {
        const RadarCatalogMode *mode = &catalog->modes[i];
        if (!mode->name || mode->number < 0 || mode->number > 7 || (used & (1u << mode->number)))
            return "compiled mode IDs must be distinct, named integers from 0 to 7";
        used |= 1u << mode->number;
        if (mode->number == catalog->activeMode) activeName = mode->name;
    }
    if (!activeName || strcmp(activeName, catalog->activeName))
        return "compiled activeMode and activeName must identify the same mode";
    return NULL;
}

const char *radar_catalog_data_root(void)
{
    const char *root = getenv("RADAR_DATA_ROOT");
    return root && *root ? root : RADAR_SOURCE_DIR "/..";
}
