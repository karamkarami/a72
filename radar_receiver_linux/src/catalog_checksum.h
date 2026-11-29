#ifndef RADAR_CATALOG_CHECKSUM_H
#define RADAR_CATALOG_CHECKSUM_H

#include "../config/catalog_types.h"

/* Adler-32 over tagged, little-endian source values. Independent of addresses and C padding. */
uint32_t radar_catalog_checksum(const RadarCatalogGroup *group);
int radar_catalog_group_current(const RadarCatalogGroup *group);

#endif
