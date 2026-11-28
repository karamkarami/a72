#ifndef RADAR_CONFIG_RECORDS_H
#define RADAR_CONFIG_RECORDS_H

#include <stddef.h>
#include <stdint.h>

struct RadarConfig;

/* Borrowed column-major doubles. Complex records hold interleaved real/imaginary pairs. */
typedef struct {
    char name[33];
    uint32_t isComplex, rows, cols;
    const double *data;
} RadarConfigRecord;

/* The returned configuration owns its arrays, independently of the source records. */
int radar_config_from_records(const RadarConfigRecord *records, int count, struct RadarConfig *out,
                              char *err, size_t errLen);
int radar_export_run(const char *mPath, const char *const *sets, int nSets, struct RadarConfig *out,
                     char *err, size_t errLen);

#endif
