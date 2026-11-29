#include "catalog_checksum.h"
#include "../config/catalog_numeric.h"

#include <limits.h>
#include <math.h>
#include <string.h>

typedef struct { uint32_t a, b; int invalid; } Checksum;

static void byte(Checksum *sum, unsigned value)
{
    sum->a = (sum->a + (value & 255u)) % 65521u;
    sum->b = (sum->b + sum->a) % 65521u;
}

static void integer(Checksum *sum, uint64_t value, unsigned size)
{
    for (unsigned i = 0; i < size; i++, value >>= 8) byte(sum, (unsigned)value);
}

static void string(Checksum *sum, const char *s)
{
    if (!s) { sum->invalid = 1; return; }
    do { byte(sum, (unsigned char)*s); } while (*s++);
}

static void fields(Checksum *, const RadarCatalogGroup *);

static void value(Checksum *sum, const RadarCatalogValue *v)
{
    byte(sum, v->kind);
    if (v->kind == RADAR_NUMBER || v->kind == RADAR_CELL) {
        if (v->rows < 0 || v->cols < 0 || (v->rows && v->cols > INT_MAX / v->rows) ||
            (v->kind == RADAR_NUMBER ? !radar_numbers_valid(&v->numbers, (size_t)v->rows * v->cols)
                                     : v->rows && v->cols && !v->items)) {
            sum->invalid = 1;
            return;
        }
        integer(sum, (uint32_t)v->rows, 4);
        integer(sum, (uint32_t)v->cols, 4);
        for (size_t i = 0; i < (size_t)v->rows * v->cols; i++) {
            if (v->kind == RADAR_CELL) {
                value(sum, &v->items[i]);
            } else {
                uint64_t bits = UINT64_C(0x7ff8000000000000);
                const double number = radar_number_at(&v->numbers, i);
                if (!isnan(number)) memcpy(&bits, &number, sizeof bits);
                integer(sum, bits, 8);
            }
        }
    } else if (v->kind == RADAR_STRUCT) {
        fields(sum, &v->members);
        byte(sum, 255);
    } else if (v->kind == RADAR_STRING || v->kind == RADAR_PATH) {
        string(sum, v->text);
    } else {
        sum->invalid = 1;
    }
}

static void fields(Checksum *sum, const RadarCatalogGroup *group)
{
    if (group->count && !group->fields) { sum->invalid = 1; return; }
    for (size_t i = 0; i < group->count && !sum->invalid; i++) {
        string(sum, group->fields[i].path);
        value(sum, &group->fields[i].value);
    }
}

static Checksum checksum(const RadarCatalogGroup *group)
{
    Checksum sum = {1, 0, 0};
    fields(&sum, group);
    return sum;
}

uint32_t radar_catalog_checksum(const RadarCatalogGroup *group)
{
    Checksum sum = checksum(group);
    return (sum.b << 16) | sum.a;
}

int radar_catalog_group_current(const RadarCatalogGroup *group)
{
    Checksum sum = checksum(group);
    return !sum.invalid && group->checksum == ((sum.b << 16) | sum.a);
}
