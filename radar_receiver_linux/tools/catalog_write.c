/* Serialize the resolved C configuration, including every available mode. */
#include "catalog_write.h"
#include "../config/catalog_numeric.h"
#include "../src/catalog_checksum.h"

#include <inttypes.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *path;
    const MValue *value;
} Field;

typedef struct {
    size_t count, capacity;
    Field *fields;
} FieldList;

static void clear_fields(FieldList *list)
{
    for (size_t i = 0; i < list->count; i++) free(list->fields[i].path);
    free(list->fields);
}

/* Quote bytes, including control characters and UTF-8 names, in a C11 string. */
static void put_string(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++) {
        const unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\' || c == '?') fprintf(f, "\\%c", c);
        else if (c < 32 || c >= 127) fprintf(f, "\\%03o", (unsigned)c);
        else fputc(c, f);
    }
    fputc('"', f);
}

static void put_number(FILE *f, double d)
{
    if (isnan(d)) fputs("NAN", f);
    else if (isinf(d)) fputs(signbit(d) ? "-INFINITY" : "INFINITY", f);
    else if (d == 0 && signbit(d)) fputs("-0.0", f);
    else fprintf(f, "%.17g", d);
}

/* C integer literals cannot spell INT64_MIN by putting a unary minus in
 * front of 2^63. The stdint macro represents that one coefficient exactly. */
static void put_integer(FILE *f, int64_t value)
{
    if (value == INT64_MIN) fputs("INT64_MIN", f);
    else fprintf(f, "%" PRId64, value);
}

static void put_numbers(FILE *f, const double *values, size_t count, RadarNumberFormat format,
                        int exponent)
{
    static const char *const tags[] = {"RADAR_I16", "RADAR_I32", "RADAR_I64", "RADAR_F64", "RADAR_IQ16"};
    static const char *const types[] = {"int16_t", "int32_t", "int64_t", "double", "RadarComplexI16"};
    fprintf(f, "{.format=%s, .exponent=%d, .count=%zu", tags[format], exponent, count);
    if (count) {
        fprintf(f, ", .data=(const %s[]){", types[format]);
        const size_t stride = format == RADAR_IQ16 ? 2 : 1;
        for (size_t j = 0; j < count; j += stride) {
            if (j) fputs(j % (6 * stride) ? ", " : ",\n        ", f);
            if (format == RADAR_IQ16) {
                fprintf(f, "{%d, %d}", (int)radar_iq16_quantize(values[j], exponent),
                        (int)radar_iq16_quantize(values[j + 1], exponent));
            } else if (format == RADAR_F64) {
                put_number(f, values[j]);
            } else {
                put_integer(f, radar_fixed_code(values[j], exponent));
            }
        }
        fputc('}', f);
    }
    fputc('}', f);
}

static const RadarCatalogValue *find_field(RadarCatalogGroup group, const char *path)
{
    for (size_t i = 0; i < group.count; i++)
        if (!strcmp(group.fields[i].path, path)) return &group.fields[i].value;
    return NULL;
}

static const RadarCatalogValue *mode_field(const RadarCatalog *catalog, const char *path)
{
    for (size_t i = 0; i < catalog->modeCount; i++) {
        const RadarCatalogValue *v = find_field(catalog->modes[i].settings, path);
        if (v) return v;
    }
    return NULL;
}

/* Structs use dotted paths. Cells keep their shape and nested value types. */
static int collect_fields(FieldList *list, const char *prefix, const MValue *v, int perMode)
{
    const RadarCatalog *catalog = radar_catalog();
    for (int i = 0; i < v->nFields; i++) {
        size_t n = strlen(prefix) + strlen(v->names[i]) + 2;
        char *path = malloc(n);
        if (!path) return -1;
        snprintf(path, n, "%s%s%s", prefix, *prefix ? "." : "", v->names[i]);
        const MValue *child = v->fields[i];
        if (child->type == MV_STRUCT && child->nFields > 0) {
            int rc = collect_fields(list, path, child, perMode);
            free(path);
            if (rc < 0) return -1;
            continue;
        }
        if (!strcmp(path, "modes.active") || !strcmp(path, "modes.name") ||
            !strcmp(path, "modes.available") || (mode_field(catalog, path) != NULL) != perMode) {
            free(path);
            continue;
        }
        if (list->count == list->capacity) {
            size_t cap = list->capacity ? list->capacity * 2 : 64;
            Field *next = realloc(list->fields, cap * sizeof *next);
            if (!next) { free(path); return -1; }
            list->fields = next;
            list->capacity = cap;
        }
        list->fields[list->count++] = (Field){ path, child };
    }
    return 0;
}

/* Numeric and text payloads borrow the evaluated values. Only the descriptors
 * for nested cells/structs need allocations until this group has been emitted. */
static void free_value(RadarCatalogValue *v)
{
    if (v->kind == RADAR_CELL && v->items) {
        RadarCatalogValue *items = (RadarCatalogValue *)v->items;
        for (size_t i = 0; i < (size_t)v->rows * v->cols; i++) free_value(&items[i]);
        free(items);
    }
    if (v->kind == RADAR_STRUCT && v->members.fields) {
        RadarCatalogField *members = (RadarCatalogField *)v->members.fields;
        for (size_t i = 0; i < v->members.count; i++) free_value(&members[i].value);
        free(members);
    }
}

static int native_value(const MValue *v, const RadarCatalogValue *original, RadarCatalogValue *out,
                        char *err, size_t errLen)
{
    const size_t n = (size_t)v->rows * v->cols;
    out->rows = v->rows;
    out->cols = v->cols;
    switch (v->type) {
    case MV_NUM:
        out->kind = RADAR_NUMBER;
        /* Preserve the original representation until checksumming and emission. */
        out->numbers = (RadarNumbers){.format=RADAR_F64, .count=n, .data=v->re};
        return 0;
    case MV_STR: {
        const char *s = v->str, *root = radar_catalog_data_root();
        size_t len = strlen(root);
        out->kind = RADAR_STRING;
        if (len && !strncmp(root, s, len) && (s[len] == '/' || s[len] == '\\' || !s[len])) {
            s += len;
            if (*s) s++;
            out->kind = RADAR_PATH;
        } else if (original && original->kind == RADAR_PATH && *s != '/' && *s != '\\' &&
                   !(strlen(s) > 1 && s[1] == ':')) {
            out->kind = RADAR_PATH;
        }
        out->text = s;
        out->rows = 1;
        out->cols = (int)strlen(s);
        return 0;
    }
    case MV_CELL: {
        out->kind = RADAR_CELL;
        RadarCatalogValue *items = n ? calloc(n, sizeof *items) : NULL;
        if (n && !items) break;
        out->items = items;
        for (size_t i = 0; i < n; i++)
            if (native_value(v->cells[i], NULL, &items[i], err, errLen) != 0) return -1;
        return 0;
    }
    case MV_STRUCT: {
        out->kind = RADAR_STRUCT;
        RadarCatalogField *items = v->nFields ? calloc((size_t)v->nFields, sizeof *items) : NULL;
        if (v->nFields && !items) break;
        out->members.fields = items;
        out->members.count = (size_t)v->nFields;
        for (int i = 0; i < v->nFields; i++) {
            items[i].path = v->names[i];
            if (native_value(v->fields[i], NULL, &items[i].value, err, errLen) != 0) return -1;
        }
        return 0;
    }
    default:
        snprintf(err, errLen, "cannot export an unevaluated configuration value: %s", v->str ? v->str : "");
        return -1;
    }
    snprintf(err, errLen, "out of memory preparing catalog values");
    return -1;
}

static void put_field_group(FILE *f, const RadarCatalogGroup *group);

static void put_value(FILE *f, const RadarCatalogValue *v)
{
    static const char *const names[] = {"RADAR_NUMBER", "RADAR_STRING", "RADAR_PATH", "RADAR_CELL", "RADAR_STRUCT"};
    fprintf(f, "{.kind=%s, .rows=%d, .cols=%d", names[v->kind], v->rows, v->cols);
    size_t count = (size_t)v->rows * v->cols;
    switch (v->kind) {
    case RADAR_NUMBER: {
        const double *raw = v->numbers.data;
        RadarNumberFormat format = RADAR_F64;
        int exponent = 0;
        /* Real source parameters always have an exact representation, including
         * the floating exception for nonfinite values or incompatible scales. */
        radar_numbers_format(raw, count, 0, &format, &exponent);
        fputs(", .numbers=", f);
        put_numbers(f, raw, count, format, exponent);
        break;
    }
    case RADAR_STRING:
    case RADAR_PATH:
        fputs(", .text=", f);
        put_string(f, v->text);
        break;
    case RADAR_CELL:
        if (count) {
            fputs(", .items=(const RadarCatalogValue[]){", f);
            for (size_t j = 0; j < count; j++) {
                if (j) fputc(',', f);
                put_value(f, &v->items[j]);
            }
            fputc('}', f);
        }
        break;
    case RADAR_STRUCT:
        fputs(", .members=", f);
        put_field_group(f, &v->members);
        break;
    }
    fputc('}', f);
}

static void put_field_group(FILE *f, const RadarCatalogGroup *group)
{
    fprintf(f, "{.checksum=%uu, .count=%zu", radar_catalog_checksum(group), group->count);
    if (group->count) {
        fputs(", .fields=(const RadarCatalogField[]){\n", f);
        for (size_t i = 0; i < group->count; i++) {
            fputs("    {", f);
            put_string(f, group->fields[i].path);
            fputs(", ", f);
            put_value(f, &group->fields[i].value);
            fputs("},\n", f);
        }
        fputc('}', f);
    }
    fputc('}', f);
}

static int put_group(FILE *f, const MValue *settings, int perMode, char *err, size_t errLen)
{
    FieldList list = {0};
    int rc = collect_fields(&list, "", settings, perMode);
    RadarCatalogField *fields = calloc(list.count ? list.count : 1, sizeof *fields);
    if (rc != 0 || !fields) {
        snprintf(err, errLen, "out of memory collecting configuration fields");
        rc = -1;
    }
    if (!rc) {
        for (size_t i = 0; i < list.count; i++) {
            const char *path = list.fields[i].path;
            fields[i].path = path;
            const RadarCatalogValue *original = perMode ? mode_field(radar_catalog(), path)
                                                        : find_field(radar_catalog()->general, path);
            rc = native_value(list.fields[i].value, original, &fields[i].value, err, errLen);
            if (rc != 0) break;
        }
        if (!rc) {
            RadarCatalogGroup group = {.count=list.count, .fields=fields};
            put_field_group(f, &group);
        }
    }
    if (fields) {
        for (size_t i = 0; i < list.count; i++) free_value(&fields[i].value);
        free(fields);
    }
    clear_fields(&list);
    return rc;
}

static const char *mode_name(const MValue *settings)
{
    const MValue *name = mvalue_get(settings, "modes.name");
    return name && name->type == MV_STR ? name->str : "";
}

int radar_write_catalog(FILE *f, const MValue *active, const ExportedMode *modes,
                        size_t count, char *err, size_t errLen)
{
    fputs("/* Generated native radar configuration. Arrays are column-major; fixed-point values\n * equal the stored integer times 2^exponent. W stores signed 16-bit I/Q pairs. */\n"
          "#ifndef RADAR_CONFIG_H\n#define RADAR_CONFIG_H\n\n"
          "#include <math.h>\n#include \"catalog_types.h\"\n\n"
          "static const RadarCatalog cfg = {\n    .general = ", f);
    if (put_group(f, active, 0, err, errLen) != 0) return -1;
    const MValue *activeMode = mvalue_get(active, "modes.active");
    fprintf(f, ",\n    .activeMode = %d, .activeName = ", (int)activeMode->re[0]);
    put_string(f, mode_name(active));
    fprintf(f, ",\n    .modeCount = %zu,\n    .modes = (const RadarCatalogMode[]){\n", count);
    for (size_t i = 0; i < count; i++) {
        const ExportedMode *mode = &modes[i];
        fprintf(f, "    {.number = %d, .name = ", mode->number);
        put_string(f, mode_name(mode->settings));
        fputs(",\n     .settings = ", f);
        if (put_group(f, mode->settings, 1, err, errLen) != 0) return -1;
        fprintf(f, ",\n     .recordCount = %zu, .records = (const RadarCatalogRecord[]){\n", mode->recordCount);
        for (size_t j = 0; j < mode->recordCount; j++) {
            const RadarConfigRecord *r = &mode->records[j];
            const int weight = !strcmp(r->name, "W");
            const size_t components = (size_t)r->rows * r->cols * (r->isComplex ? 2u : 1u);
            RadarNumberFormat format;
            int exponent;
            if ((weight && !r->isComplex) ||
                !radar_record_numbers_format(r->name, r->data, components, &format, &exponent)) {
                snprintf(err, errLen, "mode %d: '%s' requires finite fixed-point coefficients", mode->number, r->name);
                return -1;
            }
            fputs("        {", f);
            put_string(f, r->name);
            fprintf(f, ", %u, %u, %u, ", r->isComplex, r->rows, r->cols);
            put_numbers(f, r->data, components, format, exponent);
            fputs("},\n", f);
        }
        fputs("    }},\n", f);
    }
    fputs("    }\n};\n\n#endif /* RADAR_CONFIG_H */\n", f);
    return ferror(f) ? -1 : 0;
}
