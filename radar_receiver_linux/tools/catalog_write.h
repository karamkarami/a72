#ifndef RADAR_CATALOG_WRITE_H
#define RADAR_CATALOG_WRITE_H

#include <stdio.h>
#include "mfile.h"
#include "../src/config_records.h"

typedef struct {
    int number;
    const MValue *settings;
    const RadarConfigRecord *records;
    size_t recordCount;
} ExportedMode;

/* All values are borrowed until the complete header has been written. */
int radar_write_catalog(FILE *file, const MValue *active, const ExportedMode *modes,
                        size_t count, char *err, size_t errLen);

#endif
