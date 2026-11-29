#ifndef RADAR_CATALOG_TYPES_H
#define RADAR_CATALOG_TYPES_H

#include <stddef.h>
#include <stdint.h>

/* Column-major numbers and cells; paths are relative to the project data root. */
typedef enum {
    RADAR_NUMBER, RADAR_STRING, RADAR_PATH, RADAR_CELL, RADAR_STRUCT
} RadarCatalogKind;

typedef struct RadarCatalogField RadarCatalogField;

typedef struct {
    size_t count;
    const RadarCatalogField *fields;
    uint32_t checksum;  /* source fingerprint for prepared receiver records */
} RadarCatalogGroup;

typedef struct RadarCatalogValue {
    RadarCatalogKind kind;
    int rows, cols;
    const double *numbers;
    const char *text;
    const struct RadarCatalogValue *items;
    RadarCatalogGroup members;
} RadarCatalogValue;

struct RadarCatalogField {
    const char *path;
    RadarCatalogValue value;
};

/* Receiver records use column-major doubles. Complex payloads interleave real and imaginary values. */
typedef struct {
    char name[33];
    uint32_t isComplex, rows, cols;
    const double *data;
} RadarConfigRecord;

typedef struct {
    int number;
    const char *name;
    RadarCatalogGroup settings;
    const RadarConfigRecord *records;
    size_t recordCount;
} RadarCatalogMode;

typedef struct {
    RadarCatalogGroup general;
    int activeMode;
    const char *activeName;
    size_t modeCount;
    const RadarCatalogMode *modes;
} RadarCatalog;

#ifdef __cplusplus
extern "C" {
#endif
const RadarCatalog *radar_catalog(void);
/* NULL for a valid catalog; otherwise a static diagnostic. */
const char *radar_catalog_metadata_error(const RadarCatalog *catalog);
const char *radar_catalog_data_root(void);
#ifdef __cplusplus
}
#endif

#endif
