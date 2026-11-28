/* Write the compiled C11 header as legacy records for byte-for-byte comparison in MATLAB. */
#include "radar_config.h"
#include <stdint.h>
#include <stdio.h>

typedef struct {
    char name[32];
    uint32_t dims[3];    /* complex flag, rows, columns */
    const double *data;
} Record;

#define SCALAR(name) {#name, {0, 1, 1}, &cfg.name},
#define ARRAY(name, complexFlag, rows, cols) {#name, {complexFlag, rows, cols}, cfg.name},
static const Record records[] = { RADAR_CONFIG_RECORDS(SCALAR, ARRAY) };

int main(int argc, char **argv)
{
    if (argc != 2) return 1;
    FILE *file = fopen(argv[1], "wb");
    if (!file) return 1;
    const uint32_t header[] = {2, sizeof records / sizeof records[0]};
    fwrite("RADRXCFG", 1, 8, file);
    fwrite(header, sizeof header, 1, file);
    for (size_t i = 0; i < header[1]; i++) {
        const Record *r = &records[i];
        const size_t count = (size_t)r->dims[1] * r->dims[2] * (1 + r->dims[0]);
        fwrite(r->name, sizeof r->name, 1, file);
        fwrite(r->dims, sizeof r->dims, 1, file);
        fwrite(r->data, sizeof *r->data, count, file);
    }
    return ferror(file) || fclose(file) != 0;
}
