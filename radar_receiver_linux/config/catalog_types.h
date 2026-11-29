#ifndef RADAR_CATALOG_TYPES_H
#define RADAR_CATALOG_TYPES_H

#include <stddef.h>
#include <stdint.h>

/* Column-major numbers and cells; paths are relative to the project data root. */
typedef enum {
    RADAR_NUMBER, RADAR_STRING, RADAR_PATH, RADAR_CELL, RADAR_STRUCT
} RadarCatalogKind;

/* A fixed-point component decodes to its signed integer code times 2^exponent.
 * IQ16 stores adjacent signed components of a complex coefficient. */
typedef enum { RADAR_I16, RADAR_I32, RADAR_I64, RADAR_F64, RADAR_IQ16 } RadarNumberFormat;

typedef struct { int16_t re, im; } RadarComplexI16;

typedef struct {
    RadarNumberFormat format;
    int exponent;
    size_t count;                /* Real components, including both components of IQ16 pairs. */
    const void *data;
} RadarNumbers;

typedef struct RadarCatalogField RadarCatalogField;

typedef struct {
    size_t count;
    const RadarCatalogField *fields;
    uint32_t checksum;  /* source fingerprint for prepared receiver records */
} RadarCatalogGroup;

typedef struct RadarCatalogValue {
    RadarCatalogKind kind;
    int rows, cols;
    RadarNumbers numbers;
    const char *text;
    const struct RadarCatalogValue *items;
    RadarCatalogGroup members;
} RadarCatalogValue;

struct RadarCatalogField {
    const char *path;
    RadarCatalogValue value;
};

/* Prepared header records use typed storage, in column-major component order. */
typedef struct {
    char name[33];
    uint32_t isComplex, rows, cols;
    RadarNumbers values;
} RadarCatalogRecord;

typedef struct {
    int number;
    const char *name;
    RadarCatalogGroup settings;
    const RadarCatalogRecord *records;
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
