#ifndef RADAR_CONFIG_RECORDS_H
#define RADAR_CONFIG_RECORDS_H

#include "../config/catalog_types.h"

/* Working representation for the binary interchange format and existing decoder. */
typedef struct {
    char name[33];
    uint32_t isComplex, rows, cols;
    const double *data;
} RadarConfigRecord;

struct RadarConfig;

/* The returned configuration owns its arrays, independently of the source records. */
int radar_config_from_records(const RadarCatalog *catalog, const RadarConfigRecord *records, int count,
                              struct RadarConfig *out,
                              char *err, size_t errLen);
int radar_export_run(const RadarCatalog *catalog, const char *const *sets, int nSets, struct RadarConfig *out,
                     char *err, size_t errLen);

#endif
