#include "config_records.h"
#include "radar_rx.h"

#ifndef RADAR_CONFIG_HEADER
#define RADAR_CONFIG_HEADER "../config/radar_config.h"
#endif
#include RADAR_CONFIG_HEADER

/* Reject dimensions that would read past an edited header's array. Empty
 * MATLAB matrices occupy a one-element placeholder in standard C. */
#define CHECK_SCALAR(field)
#define CHECK_ARRAY(field, complexFlag, nr, nc) \
    _Static_assert((size_t)(nr) * (nc) * (1u + (complexFlag)) <= sizeof(cfg.field) / sizeof(double), \
                   "radar configuration array too short: " #field);
RADAR_CONFIG_RECORDS(CHECK_SCALAR, CHECK_ARRAY)
#undef CHECK_SCALAR
#undef CHECK_ARRAY

#define SCALAR_RECORD(field) { #field, 0, 1, 1, &cfg.field },
#define ARRAY_RECORD(field, complexFlag, nr, nc) { #field, complexFlag, nr, nc, cfg.field },
static const RadarConfigRecord records[] = {
    RADAR_CONFIG_RECORDS(SCALAR_RECORD, ARRAY_RECORD)
};
#undef SCALAR_RECORD
#undef ARRAY_RECORD

int radar_config_load_default(RadarConfig *out, char *err, size_t errLen)
{
    return radar_config_from_records(records, sizeof records / sizeof records[0], out, err, errLen);
}
