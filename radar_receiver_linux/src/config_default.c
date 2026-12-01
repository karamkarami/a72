#include "catalog_checksum.h"
#include "catalog_numeric.h"
#include "config_records.h"
#include "radar_rx.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Expand a compiled profile once, on selection. The runtime decoder owns its final
 * arrays and uses the same dimension checks as the explicit RADRXCFG binary reader. */
static int decode_mode(const RadarCatalog *catalog, const RadarCatalogMode *mode, RadarConfig *out,
                       char *err, size_t errLen)
{
    size_t total = 0;
    for (size_t i = 0; i < mode->recordCount; i++) {
        const RadarCatalogRecord *r = &mode->records[i];
        const uint64_t n = (uint64_t)r->rows * r->cols;
        /* The runtime decoder uses signed int indices, including interleaved IQ. */
        if (!memchr(r->name, '\0', sizeof r->name) || !r->name[0] || r->isComplex > 1 ||
            r->rows > INT_MAX || r->cols > INT_MAX || n > (uint64_t)INT_MAX / (1 + r->isComplex)) {
            if (err && errLen) snprintf(err, errLen, "invalid compiled record at index %zu in mode %d", i, mode->number);
            return -1;
        }
        const size_t components = (size_t)n * (1 + r->isComplex);
        if (!radar_numbers_valid(&r->values, components) || (r->values.format == RADAR_IQ16 && !r->isComplex) ||
            (!strcmp(r->name, "W") && r->values.format != RADAR_IQ16) ||
            (radar_compression_taps(r->name) && r->values.format == RADAR_F64)) {
            if (err && errLen) snprintf(err, errLen, "invalid numeric storage for '%s' in mode %d", r->name, mode->number);
            return -1;
        }
        if (components > SIZE_MAX / sizeof(double) - total) {
            if (err && errLen) snprintf(err, errLen, "compiled mode %d exceeds addressable memory", mode->number);
            return -1;
        }
        total += components;
    }

    RadarConfigRecord *decoded = calloc(mode->recordCount, sizeof *decoded);
    double *values = malloc((total ? total : 1) * sizeof *values);
    int result = -1;
    if (decoded && values) {
        size_t offset = 0;
        for (size_t i = 0; i < mode->recordCount; i++) {
            const RadarCatalogRecord *r = &mode->records[i];
            RadarConfigRecord *dest = &decoded[i];
            memcpy(dest->name, r->name, sizeof dest->name);
            dest->isComplex = r->isComplex;
            dest->rows = r->rows;
            dest->cols = r->cols;
            dest->data = values + offset;
            for (size_t j = 0; j < r->values.count; j++) values[offset++] = radar_number_at(&r->values, j);
        }
        result = radar_config_from_records(catalog, decoded, (int)mode->recordCount, out, err, errLen);
    } else if (err && errLen) {
        snprintf(err, errLen, "out of memory decoding compiled mode %d", mode->number);
    }
    free(values);
    free(decoded);
    return result;
}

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
        if (!mode->recordCount || mode->recordCount > INT_MAX || !mode->records || !mode->name) break;
        if (!radar_catalog_group_current(&catalog->general) || !radar_catalog_group_current(&mode->settings)) {
            if (err && errLen) snprintf(err, errLen, "the source settings for mode %d differ from its prepared records", number);
            return RADAR_CONFIG_REBUILD;
        }
        if (decode_mode(catalog, mode, out, err, errLen) != 0)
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
