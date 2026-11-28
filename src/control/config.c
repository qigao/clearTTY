#include <cleartty/config.h>
#include <cleartty/config_source.h>
#include <cleartty/quick_terminal.h>
#include <cleartty/drop.h>
#include <cleartty/screen.h>
#include <cleartty/nerd_font.h>
#include <cleartty/font_families.h>
#include "config_meta.h"
#include "hints_internal.h"
#include "../common/allocation_internal.h"
#include <iniparser.h>
#ifndef INIPARSER_HAVE_LINE_PARSER
#error ClearTTY requires the selected iniparser bounded-line overlay
#endif

/* Internal error views live through the immediate owned diagnostic copy. */
typedef struct gty_config_error {
    gty_config_error_kind kind;
    size_t line;
    vstr token;
} gty_config_error;

#include <ctype.h>
#include <limits.h>
#include <string.h>

typedef enum gty_config_kind { GTY_CONFIG_BOOL, GTY_CONFIG_INT, GTY_CONFIG_FLOAT,
    GTY_CONFIG_AXES, GTY_CONFIG_TEXT, GTY_CONFIG_COLOR, GTY_CONFIG_QUOTA } gty_config_kind;
typedef enum gty_config_update { GTY_CONFIG_LIVE, GTY_CONFIG_STARTUP } gty_config_update;
typedef struct gty_config_policy {
    size_t offset;
    gty_config_kind kind;
    double minimum;
    double maximum;
    gty_config_update update;
    const char *name;
} gty_config_policy;
#define GTY_CONFIG_COUNT(kind, section, type, member, initial, low, high, update) GTY_CONFIG_FIELD_##section##_##member,
enum { GTY_CONFIG_FIELDS(GTY_CONFIG_COUNT) GTY_CONFIG_FIELD_COUNT };
#undef GTY_CONFIG_COUNT
#define GTY_CONFIG_POLICY(kind, section, type, member, initial, low, high, update) \
    {offsetof(gty_config, section) + offsetof(gty_##section##_config, member), GTY_CONFIG_##kind, low, high, GTY_CONFIG_##update, #section "." #member},
static const gty_config_policy gty_config_policies[] = { GTY_CONFIG_FIELDS(GTY_CONFIG_POLICY) };
#undef GTY_CONFIG_POLICY
_Static_assert(sizeof(gty_config_policies)/sizeof(*gty_config_policies) == GTY_CONFIG_FIELD_COUNT, "one policy per schema field");

#define GTY_PROFILE_COUNT(kind, section, type, member, initial, low, high, update) + 1
enum { GTY_PROFILE_FIELDS = 0 Replay(GTY_PROFILE_CONFIG_SCHEMA, GTY_PROFILE_COUNT) };
#undef GTY_PROFILE_COUNT
#define GTY_PROFILE_MAX(kind, section, type, member, initial, low, high, update) high,
static const size_t gty_profile_max_bytes[] = { Replay(GTY_PROFILE_CONFIG_SCHEMA, GTY_PROFILE_MAX) };
#undef GTY_PROFILE_MAX
typedef struct gty_profile_record {
    gty_profile_config value;
    vstr id, fields[GTY_PROFILE_FIELDS];
    const char *declaration_path;
    size_t declaration_line;
} gty_profile_record;

#define GTY_HINT_COUNT(member, maximum) +1
enum { GTY_HINT_FIELDS=0 Replay(GTY_HINT_CONFIG_SCHEMA,GTY_HINT_COUNT) };
#undef GTY_HINT_COUNT
#define GTY_HINT_BOUND(member, maximum) maximum,
static const size_t gty_hint_max_bytes[]={Replay(GTY_HINT_CONFIG_SCHEMA,GTY_HINT_BOUND)};
#undef GTY_HINT_BOUND
typedef struct gty_hint_record {
    gty_hint_config value;
    gty_hint_rule rule;
    vstr id, fields[GTY_HINT_FIELDS];
    const char *path, *origins[GTY_HINT_FIELDS];
    size_t line, lines[GTY_HINT_FIELDS];
} gty_hint_record;

struct gty_config_source {
    stl_allocator allocator;
    gty_config_file files[GTY_CONFIG_MAX_FILES];
    size_t count, bytes;
    size_t active[GTY_CONFIG_MAX_INCLUDE_DEPTH];
    vstr values[GTY_CONFIG_FIELD_COUNT];
    const char *origins[GTY_CONFIG_FIELD_COUNT];
    size_t lines[GTY_CONFIG_FIELD_COUNT];
    gty_profile_record profiles[GTY_CONFIG_MAX_PROFILES];
    size_t profile_count;
    gty_hint_record hints[GTY_HINT_MAX_RULES];
    size_t hint_count;
    bool system_themes;
    gty_colors_config theme_colors[2];
    gty_palette_config theme_palettes[2];
};

static gty_status gty_config_text_admit(vstr raw);
static int gty_hex_digit(unsigned char c);

/* Private immutable fields only; all caller bounds/admission precede copying.
 * Publish after allocation, and retain the old field until its replacement is
 * ready. This is not a mutable string or alternate allocator implementation. */
static gty_status gty_config_storage_copy(gty_config_source *source,vstr input,vstr *out) {
    void *data=NULL; size_t bytes=0u;
    gty_status status=gty_array_allocate(source->allocator,input.len+1u,1u,&data,&bytes);
    if (status!=GTY_OK) return status;
    if (input.len!=0u) memcpy(data,input.data,input.len);
    *out=vstr_from_buf(data,input.len); return GTY_OK;
}
static void gty_config_storage_clear(gty_config_source *source,vstr *text) {
    if (text->data!=NULL) source->allocator.deallocate(source->allocator.context,(void *)text->data,text->len+1u);
    *text=(vstr){0};
}

static bool gty_vstr_equal_cstr(vstr value, const char *literal) {
    return vstr_eq(value, vstr_from_cstr(literal)) != 0;
}

static bool gty_parse_bool(vstr value, bool *out) {
    if (gty_vstr_equal_cstr(value, "true")) { *out = true; return true; }
    if (gty_vstr_equal_cstr(value, "false")) { *out = false; return true; }
    return false;
}

static bool gty_parse_int(vstr value, int *out) {
    size_t index = 0u;
    int sign = 1;
    unsigned number = 0u;
    if (value.len == 0u) return false;
    if (value.data[0] == '-') { sign = -1; index = 1u; }
    if (index == value.len) return false;
    for (; index < value.len; ++index) {
        unsigned digit;
        if (!isdigit((unsigned char)value.data[index])) return false;
        digit = (unsigned)(value.data[index] - '0');
        if (number > ((unsigned)INT_MAX + (sign < 0 ? 1u : 0u) - digit) / 10u) return false;
        number = number * 10u + digit;
    }
    if (sign < 0 && number == (unsigned)INT_MAX + 1u) *out = INT_MIN;
    else *out = (int)number * sign;
    return true;
}

static bool gty_parse_float(vstr value, float *out) {
    size_t index = 0u;
    double number = 0.0;
    double fraction = 0.1;
    bool decimal = false, digit = false;
    if (value.len == 0u) return false;
    for (; index < value.len; ++index) {
        const char byte = value.data[index];
        if (byte == '.' && !decimal) { decimal = true; continue; }
        if (!isdigit((unsigned char)byte)) return false;
        digit = true;
        if (!decimal) number = number * 10.0 + (double)(byte - '0');
        else { number += (double)(byte - '0') * fraction; fraction *= 0.1; }
    }
    if (!digit) return false;
    *out = (float)number;
    return true;
}

static gty_status gty_config_fail(gty_config_error *error, gty_config_error_kind kind,
                                  size_t line, vstr token) {
    error->kind = kind;
    error->line = line;
    error->token = token;
    return GTY_INVALID_DATA;
}

void gty_config_defaults(gty_config *config) {
    if (config == NULL) return;
    *config = (gty_config){0};
#define GTY_CONFIG_DEFAULT(kind, section, type, member, initial, low, high, update) GTY_CONFIG_DEFAULT_##kind(section, type, member, initial)
#define GTY_CONFIG_DEFAULT_BOOL(section, type, member, initial) config->section.member = initial;
#define GTY_CONFIG_DEFAULT_INT(section, type, member, initial) config->section.member = initial;
#define GTY_CONFIG_DEFAULT_QUOTA(section, type, member, initial) config->section.member = initial;
#define GTY_CONFIG_DEFAULT_COLOR(section, type, member, initial) config->section.member = initial;
#define GTY_CONFIG_DEFAULT_FLOAT(section, type, member, initial) config->section.member = initial;
#define GTY_CONFIG_DEFAULT_AXES(section, type, member, initial)
#define GTY_CONFIG_DEFAULT_TEXT(section, type, member, initial)
    GTY_CONFIG_FIELDS(GTY_CONFIG_DEFAULT)
#undef GTY_CONFIG_DEFAULT_TEXT
#undef GTY_CONFIG_DEFAULT_AXES
#undef GTY_CONFIG_DEFAULT_FLOAT
#undef GTY_CONFIG_DEFAULT_QUOTA
#undef GTY_CONFIG_DEFAULT_INT
#undef GTY_CONFIG_DEFAULT_COLOR
#undef GTY_CONFIG_DEFAULT_BOOL
#undef GTY_CONFIG_DEFAULT
}

static const cmeta_data_field_desc *gty_config_find_field(
    const cmeta_data_desc *record, vstr name) {
    const cmeta_data_struct_shape *shape = record->shape;
    size_t index;
    /* Input names are bounded views, not NUL-terminated strings. */
    for (index = 0u; index < shape->field_count; ++index) {
        const cmeta_data_field_desc *field = cmeta_data_struct_field(shape, index);
        if (gty_vstr_equal_cstr(name, field->name)) return field;
    }
    return NULL;
}

static size_t gty_config_policy_index(size_t offset) {
    for (size_t index = 0u; index < GTY_CONFIG_FIELD_COUNT; ++index) {
        if (gty_config_policies[index].offset == offset) return index;
    }
    return SIZE_MAX;
}

static gty_status gty_assign(gty_config *config, const cmeta_data_field_desc *section, vstr key,
                             vstr value, size_t line, gty_config_error *error,
                             gty_config_source *source, const char *origin) {
    const cmeta_data_field_desc *field;
    const gty_config_policy *range;
    size_t offset;
    void *target;
    bool boolean_value;
    int int_value;
    float float_value;
    if (section == NULL) return gty_config_fail(error, GTY_CONFIG_ERROR_SYNTAX, line, key);
    field = gty_config_find_field(section->value, key);
    if (field == NULL) return gty_config_fail(error, GTY_CONFIG_ERROR_UNKNOWN_KEY, line, key);
    offset = section->offset + field->offset;
    size_t policy_index = gty_config_policy_index(offset);
    if (policy_index == SIZE_MAX) return GTY_INVALID_STATE;
    range = &gty_config_policies[policy_index];
    target = (unsigned char *)config + offset;
    if (cmeta_data_desc_equal(field->value, cmeta_reflected_data(gty_config_text))) {
        vstr literal = value;
        gty_status status = gty_config_text_admit(value);
        if (status == GTY_OK && literal.len > (size_t)range->maximum) status = GTY_CAPACITY_EXCEEDED;
        if (status == GTY_OK && !vstr_utf8_valid(literal)) status = GTY_INVALID_DATA;
        if (status == GTY_OK && policy_index == GTY_CONFIG_FIELD_font_fallback_families) {
            gty_font_families families;
            status = gty_font_families_parse(literal, &families);
        }
        vstr remaining = literal;
        while (remaining.len != 0u) {
            uint32_t scalar;
            if (status != GTY_OK) break;
            if (!vstr_utf8_next(&remaining, &scalar)) { status = GTY_INVALID_DATA; break; }
            if (scalar < 0x20u || (scalar >= 0x7fu && scalar <= 0x9fu)) status = GTY_INVALID_DATA;
        }
        if (status != GTY_OK || literal.len == 0u) {
            if (status == GTY_OUT_OF_MEMORY || status == GTY_INVALID_STATE) return status;
            return gty_config_fail(error, status == GTY_CAPACITY_EXCEEDED ? GTY_CONFIG_ERROR_RANGE :
                GTY_CONFIG_ERROR_INVALID_VALUE, line, value);
        }
        vstr decoded={0}; status=gty_config_storage_copy(source,literal,&decoded);
        if (status!=GTY_OK) return status;
        vstr *owned = &source->values[policy_index];
        gty_config_storage_clear(source,owned); *owned = decoded; literal=decoded;
        source->origins[policy_index] = origin;
        source->lines[policy_index] = line;
        memcpy(target, &literal, sizeof(literal));
        return GTY_OK;
    }
    if (cmeta_data_desc_equal(field->value, cmeta_reflected_data(gty_font_axes))) {
        gty_status status = gty_font_axes_parse(value, target);
        return status == GTY_OK ? GTY_OK : gty_config_fail(error,
            status == GTY_CAPACITY_EXCEEDED ? GTY_CONFIG_ERROR_RANGE : GTY_CONFIG_ERROR_INVALID_VALUE,
            line, value);
    }
    /* Only the config owner writes its private candidate, using its own static
     * descriptors and admitted scalar types. VIEW metadata grants no general
     * write authority; this helper never accepts caller-supplied descriptors. */
    if (range->kind == GTY_CONFIG_COLOR && cmeta_data_desc_equal(field->value, &cmeta_data_uint32)) {
        if (value.len != 7u || value.data[0] != '#') return gty_config_fail(error, GTY_CONFIG_ERROR_INVALID_VALUE, line, value);
        uint32_t color = 0u;
        for (size_t i = 1u; i < 7u; ++i) {
            int digit = gty_hex_digit((unsigned char)value.data[i]);
            if (digit < 0) return gty_config_fail(error, GTY_CONFIG_ERROR_INVALID_VALUE, line, value);
            color = color * 16u + (uint32_t)digit;
        }
        color = color * 256u + 255u;
        memcpy(target, &color, sizeof(color));
        return GTY_OK;
    }
    if (cmeta_data_desc_equal(field->value, &cmeta_data_bool)) {
        if (!gty_parse_bool(value, &boolean_value)) return gty_config_fail(error, GTY_CONFIG_ERROR_INVALID_VALUE, line, value);
        memcpy(target, &boolean_value, sizeof(boolean_value));
        return GTY_OK;
    }
    if (range->kind == GTY_CONFIG_QUOTA && cmeta_data_desc_equal(field->value, &cmeta_data_uint64)) {
        uint64_t number = 0u;
        if (value.len == 0u) return gty_config_fail(error, GTY_CONFIG_ERROR_INVALID_VALUE, line, value);
        for (size_t i = 0u; i < value.len; ++i) {
            unsigned char c = (unsigned char)value.data[i];
            if (c < '0' || c > '9') return gty_config_fail(error, GTY_CONFIG_ERROR_INVALID_VALUE, line, value);
            uint64_t digit = (uint64_t)(c - '0');
            if (number > (UINT64_MAX - digit) / 10u)
                return gty_config_fail(error, GTY_CONFIG_ERROR_RANGE, line, value);
            number = number * 10u + digit;
        }
        if (number == 0u || (range->maximum > 0.0 && number > (uint64_t)range->maximum))
            return gty_config_fail(error, GTY_CONFIG_ERROR_RANGE, line, value);
        memcpy(target, &number, sizeof(number)); return GTY_OK;
    }
    if (cmeta_data_desc_equal(field->value, &cmeta_data_int)) {
        if (!gty_parse_int(value, &int_value)) return gty_config_fail(error, GTY_CONFIG_ERROR_INVALID_VALUE, line, value);
        if (int_value < range->minimum || int_value > range->maximum)
            return gty_config_fail(error, GTY_CONFIG_ERROR_RANGE, line, value);
        memcpy(target, &int_value, sizeof(int_value));
    } else if (cmeta_data_desc_equal(field->value, &cmeta_data_float)) {
        if (!gty_parse_float(value, &float_value)) return gty_config_fail(error, GTY_CONFIG_ERROR_INVALID_VALUE, line, value);
        if (float_value < range->minimum || float_value > range->maximum)
            return gty_config_fail(error, GTY_CONFIG_ERROR_RANGE, line, value);
        memcpy(target, &float_value, sizeof(float_value));
    } else return GTY_INVALID_STATE;
    return GTY_OK;
}

static int gty_hex_digit(unsigned char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool gty_config_path_valid(vstr value) {
    if (value.len == 0u || !vstr_utf8_valid(value)) return false;
    while (value.len != 0u) {
        uint32_t scalar;
        if (!vstr_utf8_next(&value, &scalar) || scalar < 0x20u ||
            (scalar >= 0x7fu && scalar <= 0x9fu)) return false;
    }
    return true;
}

static gty_status gty_config_text_admit(vstr value) {
    if (value.len > GTY_CONFIG_MAX_FONT_SOURCE_BYTES) return GTY_CAPACITY_EXCEEDED;
    if (!gty_config_path_valid(value)) return GTY_INVALID_DATA;
    return GTY_OK;
}

typedef struct gty_config_parser {
    gty_config_source *source;
    gty_config_reader reader;
    void *context;
    gty_config_diagnostic *diagnostic;
    stl_allocator diagnostic_allocator;
    bool theme, replay;
    size_t replay_next, replay_count;
} gty_config_parser;

static gty_status gty_config_report(gty_config_parser *parser, gty_status status,
    gty_config_error_kind kind, size_t line, vstr path, vstr token) {
    gty_config_diagnostic *d = parser->diagnostic;
    if (d==NULL) return status; /* Status-only private replay has no report owner. */
    const gty_config_diagnostic input={.status=status,.kind=kind,.line=line,.path=path,.token=token};
    gty_status copied=gty_config_diagnostic_copy(parser->diagnostic_allocator,&input,d);
    if (copied!=GTY_OK) { d->status=copied; return copied; }
    return status;
}

static gty_status gty_config_read(gty_config_parser *parser, gty_config *candidate,
    vstr parent, vstr name, size_t depth, size_t include_line);

static gty_status gty_profile_section(gty_config_source *source, vstr id,
    const char *path, size_t line, gty_profile_record **out) {
    if (id.len == 0u || id.len > GTY_PROFILE_MAX_ID_BYTES) return GTY_INVALID_DATA;
    for (size_t i = 0u; i < id.len; ++i) {
        unsigned char c = (unsigned char)id.data[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-')) return GTY_INVALID_DATA;
    }
    for (size_t i = 0u; i < source->profile_count; ++i) if (vstr_eq(source->profiles[i].value.id, id)) {
        *out = &source->profiles[i]; return GTY_OK;
    }
    if (source->profile_count == GTY_CONFIG_MAX_PROFILES) return GTY_CAPACITY_EXCEEDED;
    vstr name={0}; gty_status status=gty_config_storage_copy(source,id,&name); if (status!=GTY_OK) return status;
    gty_profile_record *record = &source->profiles[source->profile_count++];
    record->id = name; record->value.id = name;
    record->declaration_path = path; record->declaration_line = line;
    *out = record; return GTY_OK;
}

static gty_status gty_hint_section(gty_config_source *source,vstr id,const char *path,size_t line,gty_hint_record **out) {
    if(id.len==0u || id.len>GTY_HINT_MAX_ID) return GTY_INVALID_DATA;
    for(size_t i=0u;i<id.len;++i) {
        unsigned char c=(unsigned char)id.data[i];
        if(!((c>='a' && c<='z') || (c>='0' && c<='9') || c=='_' || c=='-')) return GTY_INVALID_DATA;
    }
    for(size_t i=0u;i<source->hint_count;++i) if(vstr_eq(source->hints[i].value.id,id)) { *out=&source->hints[i];return GTY_OK; }
    if(source->hint_count==GTY_HINT_MAX_RULES) return GTY_CAPACITY_EXCEEDED;
    vstr name={0};gty_status status=gty_config_storage_copy(source,id,&name);if(status!=GTY_OK) return status;
    gty_hint_record *record=&source->hints[source->hint_count++];
    record->id=name;record->value.id=name;record->path=path;record->line=line;*out=record;return GTY_OK;
}
static gty_status gty_hint_assign(gty_config_source *source,gty_hint_record *record,vstr key,vstr raw,const char *path,size_t line,gty_config_error *error) {
    const cmeta_data_struct_shape *shape=cmeta_reflected_data(gty_hint_config)->shape;
    if(shape->field_count!=GTY_HINT_FIELDS) return GTY_INVALID_STATE;
    const cmeta_data_field_desc *field=NULL;size_t index;
    for(index=0u;index<shape->field_count;++index) {
        field=cmeta_data_struct_field(shape,index);if(gty_vstr_equal_cstr(key,field->name)) break;
    }
    if(index==shape->field_count) return gty_config_fail(error,GTY_CONFIG_ERROR_UNKNOWN_KEY,line,key);
    gty_status status=gty_config_text_admit(raw);
    if(status==GTY_OK && raw.len>gty_hint_max_bytes[index]) status=GTY_CAPACITY_EXCEEDED;
    if(status==GTY_OK) status=gty_hint_value_admit(source->allocator,key,raw);
    if(status!=GTY_OK) {
        error->line=line;error->token=key;
        error->kind=status==GTY_CAPACITY_EXCEEDED ? GTY_CONFIG_ERROR_RANGE:GTY_CONFIG_ERROR_INVALID_VALUE;
        return status;
    }
    vstr decoded={0};status=gty_config_storage_copy(source,raw,&decoded);
    if(status!=GTY_OK) { error->line=line;error->token=key;return status; }
    gty_config_storage_clear(source,&record->fields[index]);record->fields[index]=decoded;
    memcpy((unsigned char *)&record->value+field->offset,&decoded,sizeof(decoded));
    record->origins[index]=path;record->lines[index]=line;return GTY_OK;
}

static gty_status gty_profile_assign(gty_config_source *source,gty_profile_record *record, vstr key, vstr raw,
    const char *path, size_t line, gty_config_error *error) {
    const cmeta_data_struct_shape *shape = cmeta_reflected_data(gty_profile_config)->shape;
    const cmeta_data_field_desc *field = NULL;
    size_t index;
    if (shape->field_count != GTY_PROFILE_FIELDS) return GTY_INVALID_STATE;
    for (index = 0u; index < shape->field_count; ++index) {
        field = cmeta_data_struct_field(shape, index);
        if (gty_vstr_equal_cstr(key, field->name)) break;
    }
    if (index == shape->field_count) return gty_config_fail(error, GTY_CONFIG_ERROR_UNKNOWN_KEY, line, key);
    gty_status status = gty_config_text_admit(raw);
    if (status == GTY_OK && raw.len > gty_profile_max_bytes[index]) status = GTY_CAPACITY_EXCEEDED;
    if (status == GTY_OK && field->offset == offsetof(gty_profile_config, title)) {
        vstr tail = raw; size_t units = 0u;
        while (status == GTY_OK && tail.len != 0u) {
            uint32_t scalar;
            if (!vstr_utf8_next(&tail, &scalar)) { status = GTY_INVALID_DATA; break; }
            units += scalar > 0xffffu ? 2u : 1u;
            if (units > GTY_PROFILE_MAX_TITLE_UNITS) status = GTY_CAPACITY_EXCEEDED;
        }
    }
    if (status != GTY_OK) {
        if (status == GTY_OUT_OF_MEMORY || status == GTY_INVALID_STATE) { error->line = line; error->token = raw; return status; }
        return gty_config_fail(error, status == GTY_CAPACITY_EXCEEDED ? GTY_CONFIG_ERROR_RANGE : GTY_CONFIG_ERROR_INVALID_VALUE, line, raw);
    }
    vstr decoded={0};status=gty_config_storage_copy(source,raw,&decoded);
    if(status!=GTY_OK) { error->line=line;error->token=raw;return status; }
    gty_config_storage_clear(source,&record->fields[index]); record->fields[index] = decoded;
    memcpy((unsigned char *)&record->value + field->offset, &decoded, sizeof(decoded));
    if (field->offset == offsetof(gty_profile_config, directory)) record->value.directory_origin = path;
    return GTY_OK;
}

/* Schema policy stays here; iniparser owns every INI token. */
static bool gty_config_theme_section(const cmeta_data_field_desc *section) {
    const cmeta_data_struct_shape *shape = section->value->shape;
    for (size_t i = 0u; i < shape->field_count; ++i) {
        const cmeta_data_field_desc *field = cmeta_data_struct_field(shape, i);
        size_t index = gty_config_policy_index(section->offset + field->offset);
        if (index == SIZE_MAX || gty_config_policies[index].kind != GTY_CONFIG_COLOR) return false;
    }
    return shape->field_count != 0u;
}

static gty_status gty_config_walk(gty_config_parser *parser, gty_config *candidate,
    vstr text, vstr path, size_t depth, gty_config_error *error) {
    const cmeta_data_desc *root = gty_config_data();
    const cmeta_data_field_desc *section = NULL;
    gty_profile_record *profile = NULL;
    gty_hint_record *hint = NULL;
    size_t line_number = 0u;
    gty_status status = GTY_OK;
    bool child_diagnostic = false;
    /* Each buffer is owned only by this synchronous walk. Include recursion
     * must keep the parent's section intact while the child's lexer runs. */
    char *work[4] = {0}; void *scratch=NULL; size_t scratch_bytes=0u;
    const size_t capacity = GTY_CONFIG_MAX_LINE_BYTES + 1u;
    status=gty_array_allocate(parser->source->allocator,4u,capacity,&scratch,&scratch_bytes);
    if (status!=GTY_OK) goto done;
    for (size_t i = 0u; i < 4u; ++i) work[i]=(char *)scratch+i*capacity;
    if (text.len >= 3u && memcmp(text.data, "\xef\xbb\xbf", 3u) == 0)
        text = vstr_sub(text, 3u, text.len-3u);
    while (!vstr_empty(text)) {
        vstr raw = vstr_split_next(&text, vstr_from_cstr("\n"));
        ++line_number;
        if (raw.len > GTY_CONFIG_MAX_LINE_BYTES) {
            error->kind = GTY_CONFIG_ERROR_RANGE; error->line = line_number;
            error->token = raw; status = GTY_CAPACITY_EXCEEDED; break;
        }
        memcpy(work[0], raw.data, raw.len); work[0][raw.len] = '\0';
        iniparser_line_result parsed = iniparser_parse_line(work[0], raw.len,
            work[1], work[2], work[3], capacity);
        if (parsed == INIPARSER_LINE_EMPTY || parsed == INIPARSER_LINE_COMMENT) continue;
        if (parsed == INIPARSER_LINE_SECTION) {
            vstr name = vstr_from_cstr(work[1]);
            if(!parser->theme && name.len>=5u && memcmp(name.data,"hint.",5u)==0) {
                status=gty_hint_section(parser->source,vstr_sub(name,5u,name.len-5u),path.data,line_number,&hint);
                if(status!=GTY_OK) {
                    error->kind=status==GTY_CAPACITY_EXCEEDED ? GTY_CONFIG_ERROR_RANGE:GTY_CONFIG_ERROR_INVALID_VALUE;
                    error->line=line_number;error->token=name;break;
                }
                profile=NULL;section=NULL;continue;
            }
            hint=NULL;
            if (!parser->theme && name.len >= 8u && memcmp(name.data, "profile.", 8u) == 0) {
                status = gty_profile_section(parser->source, vstr_sub(name, 8u, name.len-8u),
                    path.data, line_number, &profile);
                if (status != GTY_OK) {
                    error->kind = status == GTY_CAPACITY_EXCEEDED ? GTY_CONFIG_ERROR_RANGE : GTY_CONFIG_ERROR_INVALID_VALUE;
                    error->line = line_number; error->token = name; break;
                }
                section = NULL; continue;
            }
            profile = NULL;
            section = gty_config_find_field(root, name);
            if (section == NULL || section->value->kind != CMETA_DATA_STRUCT ||
                (parser->theme && !gty_config_theme_section(section))) {
                status = gty_config_fail(error, GTY_CONFIG_ERROR_UNKNOWN_SECTION, line_number, name); break;
            }
            continue;
        }
        if (parsed != INIPARSER_LINE_VALUE) {
            error->line = line_number; error->token = raw;
            error->kind = GTY_CONFIG_ERROR_SYNTAX;
            status = parsed == INIPARSER_LINE_OUT_OF_MEMORY ? GTY_OUT_OF_MEMORY : GTY_INVALID_DATA;
            if (parsed == INIPARSER_LINE_INVALID_ARGUMENT || parsed == INIPARSER_LINE_TOO_LONG)
                status = GTY_INVALID_STATE;
            break;
        }
        vstr key = vstr_from_cstr(work[2]), value = vstr_from_cstr(work[3]);
        if (gty_vstr_equal_cstr(key, "include")) {
            status = gty_config_text_admit(value);
            if (status != GTY_OK) {
                error->line = line_number; error->token = value;
                error->kind = status == GTY_CAPACITY_EXCEEDED ? GTY_CONFIG_ERROR_RANGE : GTY_CONFIG_ERROR_INVALID_VALUE;
                break;
            }
            status = gty_config_read(parser, candidate, path, value, depth, line_number);
            if (status != GTY_OK) { child_diagnostic = true; break; }
        } else {
            status = hint != NULL ? gty_hint_assign(parser->source,hint,key,value,path.data,line_number,error) :
                profile != NULL ? gty_profile_assign(parser->source,profile, key, value, path.data, line_number, error) :
                gty_assign(candidate, section, key, value, line_number, error, parser->source, path.data);
            if (status != GTY_OK) {
                if (error->kind == GTY_CONFIG_ERROR_NONE) error->line = line_number;
                break;
            }
        }
    }
done:
    if (status != GTY_OK && !child_diagnostic)
        status = gty_config_report(parser, status, error->kind, error->line, path, error->token);
    if (scratch!=NULL) parser->source->allocator.deallocate(parser->source->allocator.context,scratch,scratch_bytes);
    return status;
}

static gty_status gty_config_finish(gty_config *candidate, int generation, gty_config_error *error) {
    gty_drop_mode drop_mode;
    if (gty_drop_mode_parse(candidate->window.drop_quoting,&drop_mode)!=GTY_OK)
        return gty_config_fail(error,GTY_CONFIG_ERROR_INVALID_VALUE,0u,vstr_from_cstr("window.drop_quoting"));
    gty_notification_mode mode;
    gty_status notice_status=gty_notification_mode_parse(candidate->notifications.command_finished,&mode);
    if (notice_status!=GTY_OK) return gty_config_fail(error,GTY_CONFIG_ERROR_INVALID_VALUE,0u,vstr_from_cstr("notifications.command_finished"));
    gty_key_chord quick[GTY_QUICK_KEY_COUNT]; vstr quick_field = {0};
    gty_status quick_status = gty_quick_keys(&candidate->quick_terminal,quick,&quick_field);
    if (quick_status != GTY_OK && quick_status != GTY_INVALID_DATA) return quick_status;
    if (quick_status != GTY_OK) return gty_config_fail(error,GTY_CONFIG_ERROR_INVALID_VALUE,0u,quick_field);
    bool light = candidate->app.theme_light.len != 0u, dark = candidate->app.theme_dark.len != 0u;
    if (light != dark || (light && candidate->app.theme.len != 0u))
        return gty_config_fail(error, GTY_CONFIG_ERROR_INVALID_VALUE, 0u,
            vstr_from_cstr("app.theme or app.theme_light and app.theme_dark"));
    if (vstr_empty(candidate->font.file) && vstr_empty(candidate->font.family))
        return gty_config_fail(error, GTY_CONFIG_ERROR_REQUIRED, 0u, vstr_from_cstr("font.file or font.family"));
    if (!vstr_empty(candidate->font.file) && !vstr_empty(candidate->font.family))
        return gty_config_fail(error, GTY_CONFIG_ERROR_INVALID_VALUE, 0u, vstr_from_cstr("font.file and font.family"));
    candidate->generation = generation;
    return GTY_OK;
}

static void gty_config_values_clear(gty_config_source *source) {
    for(size_t i=0u;i<source->hint_count;++i) {
        gty_config_storage_clear(source,&source->hints[i].id);
        for(size_t j=0u;j<GTY_HINT_FIELDS;++j) gty_config_storage_clear(source,&source->hints[i].fields[j]);
    }
    memset(source->hints,0,sizeof(source->hints));source->hint_count=0u;
    for (size_t i = 0u; i < source->profile_count; ++i) {
        gty_config_storage_clear(source,&source->profiles[i].id);
        for (size_t j = 0u; j < GTY_PROFILE_FIELDS; ++j) gty_config_storage_clear(source,&source->profiles[i].fields[j]);
    }
    memset(source->profiles, 0, sizeof(source->profiles)); source->profile_count = 0u;
    for (size_t i = 0u; i < GTY_CONFIG_FIELD_COUNT; ++i) {
        gty_config_storage_clear(source,&source->values[i]);
        source->origins[i] = NULL; source->lines[i] = 0u;
    }
}

gty_status gty_config_file_copy(stl_allocator allocator,const gty_config_file *input,gty_config_file *out) {
    if (!gty_allocator_valid(allocator) || input == NULL || out == NULL ||
        !vstr_is_valid(input->path) || !vstr_is_valid(input->text)) return GTY_INVALID_ARGUMENT;
    if (out->path.data != NULL || out->path.len != 0u || out->text.data != NULL || out->text.len != 0u ||
        out->device != 0u || out->object != 0u || out->object_high != 0u || out->allocator.context != NULL ||
        out->allocator.allocate != NULL || out->allocator.deallocate != NULL) return GTY_INVALID_STATE;
    if (input->path.len > GTY_CONFIG_MAX_PATH_BYTES || input->text.len > GTY_CONFIG_MAX_SOURCE_BYTES) return GTY_CAPACITY_EXCEEDED;
    void *path = NULL,*text = NULL; size_t path_bytes = 0u,text_bytes = 0u;
    gty_status status = gty_array_allocate(allocator,input->path.len+1u,1u,&path,&path_bytes);
    if (status != GTY_OK) return status;
    status = gty_array_allocate(allocator,input->text.len+1u,1u,&text,&text_bytes);
    if (status != GTY_OK) { allocator.deallocate(allocator.context,path,path_bytes); return status; }
    if (input->path.len != 0u) memcpy(path,input->path.data,input->path.len);
    if (input->text.len != 0u) memcpy(text,input->text.data,input->text.len);
    *out = (gty_config_file){vstr_from_buf(path,input->path.len),vstr_from_buf(text,input->text.len),
        input->device,input->object,input->object_high,allocator}; return GTY_OK;
}

void gty_config_file_destroy(gty_config_file *file) {
    if (file->text.data != NULL) file->allocator.deallocate(file->allocator.context,(void *)file->text.data,file->text.len+1u);
    if (file->path.data != NULL) file->allocator.deallocate(file->allocator.context,(void *)file->path.data,file->path.len+1u);
    *file = (gty_config_file){0};
}

void gty_config_source_destroy(gty_config_source *source) {
    if (source == NULL) return;
    gty_config_values_clear(source);
    for (size_t i = 0u; i < source->count; ++i) {
        gty_config_file_destroy(&source->files[i]);
    }
    source->allocator.deallocate(source->allocator.context,source,sizeof(*source));
}

void gty_config_diagnostic_destroy(gty_config_diagnostic *d) {
    if (d == NULL) return;
    if (d->token.data!=NULL) d->allocator.deallocate(d->allocator.context,(void *)d->token.data,d->token.len+1u);
    if (d->path.data!=NULL) d->allocator.deallocate(d->allocator.context,(void *)d->path.data,d->path.len+1u);
    *d = (gty_config_diagnostic){0};
}

static bool gty_config_diagnostic_empty(const gty_config_diagnostic *d) {
    return d->path.data==NULL && d->path.len==0u && d->token.data==NULL && d->token.len==0u &&
        d->status==GTY_OK && d->kind==GTY_CONFIG_ERROR_NONE && d->line==0u &&
        d->allocator.context==NULL && d->allocator.allocate==NULL && d->allocator.deallocate==NULL;
}
gty_status gty_config_diagnostic_copy(stl_allocator allocator,
    const gty_config_diagnostic *input,gty_config_diagnostic *out) {
    if (!gty_allocator_valid(allocator) || input==NULL || out==NULL ||
        !vstr_is_valid(input->path) || !vstr_is_valid(input->token)) return GTY_INVALID_ARGUMENT;
    if (!gty_config_diagnostic_empty(out)) return GTY_INVALID_STATE;
    if (input->path.len>GTY_CONFIG_MAX_PATH_BYTES || input->token.len>GTY_CONFIG_MAX_SOURCE_BYTES) return GTY_CAPACITY_EXCEEDED;
    void *path=NULL,*token=NULL; size_t path_bytes=0u,token_bytes=0u;
    gty_status status=gty_array_allocate(allocator,input->path.len+1u,1u,&path,&path_bytes);
    if (status!=GTY_OK) return status;
    status=gty_array_allocate(allocator,input->token.len+1u,1u,&token,&token_bytes);
    if (status!=GTY_OK) { allocator.deallocate(allocator.context,path,path_bytes); return status; }
    if (input->path.len!=0u) memcpy(path,input->path.data,input->path.len);
    if (input->token.len!=0u) memcpy(token,input->token.data,input->token.len);
    *out=(gty_config_diagnostic){.status=input->status,.kind=input->kind,.line=input->line,
        .path=vstr_from_buf(path,input->path.len),.token=vstr_from_buf(token,input->token.len),.allocator=allocator};
    return GTY_OK;
}

const char *gty_config_font_origin(const gty_config_source *source) {
    return source == NULL ? NULL : source->origins[GTY_CONFIG_FIELD_font_file];
}
const char *gty_config_font_style_origin(const gty_config_source *source, unsigned style) {
    static const size_t fields[] = {GTY_CONFIG_FIELD_font_bold_file, GTY_CONFIG_FIELD_font_italic_file,
        GTY_CONFIG_FIELD_font_bold_italic_file};
    return source == NULL || style == 0u || style > 3u ? NULL : source->origins[fields[style-1u]];
}
const char *gty_config_keybinds_origin(const gty_config_source *source) {
    return source == NULL ? NULL : source->origins[GTY_CONFIG_FIELD_app_keybinds];
}

size_t gty_config_profile_count(const gty_config_source *source) { return source == NULL ? 0u : source->profile_count; }

size_t gty_config_hint_count(const gty_config_source *source) { return source==NULL ? 0u:source->hint_count; }
gty_status gty_config_hint_at(const gty_config_source *source,size_t index,const gty_hint_rule **out) {
    if(source==NULL || out==NULL || index>=source->hint_count) return GTY_INVALID_ARGUMENT;
    *out=&source->hints[index].rule;return GTY_OK;
}
gty_status gty_config_profile_at(const gty_config_source *source, size_t index, const gty_profile_config **out) {
    if (source == NULL || out == NULL || index >= source->profile_count) return GTY_INVALID_ARGUMENT;
    *out = &source->profiles[index].value; return GTY_OK;
}

static gty_status gty_config_read(gty_config_parser *parser, gty_config *candidate,
    vstr parent, vstr name, size_t depth, size_t include_line) {
    gty_config_source *source = parser->source;
    if (parser->replay) {
        if (depth >= GTY_CONFIG_MAX_INCLUDE_DEPTH || parser->replay_next >= parser->replay_count)
            return gty_config_report(parser, GTY_INVALID_DATA, GTY_CONFIG_ERROR_INCLUDE_LIMIT,
                include_line, parent, name);
        size_t index = parser->replay_next++;
        const gty_config_file *file = &source->files[index];
        source->active[depth] = index;
        gty_config_error error = {0};
        return gty_config_walk(parser, candidate, file->text, file->path, depth+1u, &error);
    }
    if (depth >= GTY_CONFIG_MAX_INCLUDE_DEPTH || source->count >= GTY_CONFIG_MAX_FILES)
        return gty_config_report(parser, GTY_CAPACITY_EXCEEDED, GTY_CONFIG_ERROR_INCLUDE_LIMIT, include_line, parent, name);
    gty_config_file file = {0};
    gty_status status = parser->reader(parser->context, parent, name, GTY_CONFIG_MAX_SOURCE_BYTES, &file);
    if (status == GTY_OK && (file.path.data == NULL || file.text.data == NULL ||
        file.path.len > GTY_CONFIG_MAX_PATH_BYTES || !gty_config_path_valid(file.path) ||
        !vstr_utf8_valid(file.text) || memchr(file.text.data, 0, file.text.len) != NULL))
        status = GTY_INVALID_DATA;
    gty_config_error_kind kind = GTY_CONFIG_ERROR_NONE;
    if (status == GTY_OK) {
        for (size_t i = 0u; i < depth; ++i) {
            const gty_config_file *active = &source->files[source->active[i]];
            if (active->device == file.device && active->object == file.object && active->object_high == file.object_high) {
                status = GTY_INVALID_DATA; kind = GTY_CONFIG_ERROR_INCLUDE_CYCLE; break;
            }
        }
    }
    if (status == GTY_OK && file.text.len > GTY_CONFIG_MAX_SOURCE_BYTES - source->bytes) {
        status = GTY_CAPACITY_EXCEEDED; kind = GTY_CONFIG_ERROR_INCLUDE_LIMIT;
    }
    if (status != GTY_OK) {
        gty_config_file_destroy(&file);
        return gty_config_report(parser, status, kind, include_line, parent.len != 0u ? parent : name, name);
    }
    size_t index = source->count++;
    source->files[index] = file; source->active[depth] = index; source->bytes += file.text.len;
    gty_config_error error = {0};
    return gty_config_walk(parser, candidate, file.text, file.path, depth + 1u, &error);
}

static gty_status gty_config_load_impl(stl_allocator allocator,stl_allocator diagnostic_allocator,
    vstr path, int generation, gty_config_reader reader,
    void *context, gty_config *out, gty_config_source **out_source, gty_config_diagnostic *d) {
    if (!gty_allocator_valid(allocator) || !gty_allocator_valid(diagnostic_allocator) || !vstr_is_valid(path) ||
        !gty_config_path_valid(path) || path.len > GTY_CONFIG_MAX_PATH_BYTES ||
        generation < 0 || reader == NULL || out == NULL || out_source == NULL) return GTY_INVALID_ARGUMENT;
    if (*out_source != NULL || (d!=NULL && !gty_config_diagnostic_empty(d))) return GTY_INVALID_STATE;
    if (!cmeta_data_desc_valid(gty_config_data())) return GTY_INVALID_STATE;
    void *storage=NULL; size_t source_bytes=0u;
    gty_status status=gty_array_allocate(allocator,1u,sizeof(gty_config_source),&storage,&source_bytes);
    if (status!=GTY_OK) { if (d!=NULL) d->status=status; return status; }
    gty_config_source *source=storage; source->allocator=allocator;
    gty_config candidate; gty_config_defaults(&candidate);
    gty_config_parser parser = {.source = source, .reader = reader, .context = context,
        .diagnostic = d,.diagnostic_allocator=diagnostic_allocator};
    status = gty_config_read(&parser, &candidate, (vstr){0}, path, 0u, 0u);
    bool light = candidate.app.theme_light.len != 0u, dark = candidate.app.theme_dark.len != 0u;
    if (status == GTY_OK && (light != dark || (light && candidate.app.theme.len != 0u)))
        status = gty_config_report(&parser,GTY_INVALID_DATA,GTY_CONFIG_ERROR_INVALID_VALUE,0u,path,
            vstr_from_cstr("app.theme or app.theme_light and app.theme_dark"));
    if (status == GTY_OK && (candidate.app.theme.len != 0u || light)) {
        size_t user_count = source->count;
        gty_colors_config main_colors = candidate.colors;
        gty_palette_config main_palette = candidate.palette;
        const size_t fields[2] = {light ? GTY_CONFIG_FIELD_app_theme_light : GTY_CONFIG_FIELD_app_theme,
            GTY_CONFIG_FIELD_app_theme_dark};
        const char *origins[2] = {source->origins[fields[0]],source->origins[fields[1]]};
        size_t lines[2] = {source->lines[fields[0]],source->lines[fields[1]]};
        vstr selected[2] = {0};
        status=gty_config_storage_copy(source,light ? candidate.app.theme_light : candidate.app.theme,&selected[0]);
        if (status==GTY_OK && light) status=gty_config_storage_copy(source,candidate.app.theme_dark,&selected[1]);
        if (status!=GTY_OK) status=gty_config_report(&parser,status,GTY_CONFIG_ERROR_NONE,0u,path,path);
        for (size_t variant = 0u; status == GTY_OK && variant < (light ? 2u : 1u); ++variant) {
            gty_config_values_clear(source); gty_config_defaults(&candidate);
            parser.theme = true; parser.replay = false;
            status = gty_config_read(&parser, &candidate, vstr_from_cstr(origins[variant]), selected[variant], 1u, lines[variant]);
            if (status == GTY_OK) {
                parser.theme = false; parser.replay = true;
                parser.replay_next = 0u; parser.replay_count = user_count;
                status = gty_config_read(&parser, &candidate, (vstr){0}, path, 0u, 0u);
                if (status == GTY_OK && parser.replay_next != user_count)
                    status = gty_config_report(&parser, GTY_INVALID_DATA, GTY_CONFIG_ERROR_INCLUDE_LIMIT, 0u, path, path);
            }
            if (status == GTY_OK && light) {
                source->theme_colors[variant] = candidate.colors;
                source->theme_palettes[variant] = candidate.palette;
            }
        }
        gty_config_storage_clear(source,&selected[0]); gty_config_storage_clear(source,&selected[1]);
        if (status == GTY_OK && light) {
            source->system_themes = true;
            candidate.colors = main_colors; candidate.palette = main_palette;
        }
    }
    if (status == GTY_OK) {
        gty_config_error error = {0};
        status = gty_config_finish(&candidate, generation, &error);
        if (status != GTY_OK) status = gty_config_report(&parser, status, error.kind, 0u,
            source->files[0].path, error.token);
    }
    for (size_t i = 0u; status == GTY_OK && i < source->profile_count; ++i) {
        const gty_profile_record *profile = &source->profiles[i];
        const cmeta_data_struct_shape *shape = cmeta_reflected_data(gty_profile_config)->shape;
        for (size_t j = 0u; j < shape->field_count; ++j) {
            const cmeta_data_field_desc *field = cmeta_data_struct_field(shape, j);
            vstr value; memcpy(&value, (const unsigned char *)&profile->value + field->offset, sizeof(value));
            if (value.len == 0u) {
                status = gty_config_report(&parser, GTY_INVALID_DATA, GTY_CONFIG_ERROR_REQUIRED, profile->declaration_line,
                    vstr_from_cstr(profile->declaration_path), vstr_from_cstr(field->name)); break;
            }
        }
    }
    for(size_t i=0u;status==GTY_OK && i<source->hint_count;++i) {
        gty_hint_record *record=&source->hints[i];vstr field={0};
        status=gty_hint_rule_compile(source->allocator,&record->value,&record->rule,&field);
        if(status!=GTY_OK) {
            const char *origin=record->path;size_t line=record->line;
            const cmeta_data_struct_shape *shape=cmeta_reflected_data(gty_hint_config)->shape;
            for(size_t j=0u;j<shape->field_count;++j) {
                const cmeta_data_field_desc *member=cmeta_data_struct_field(shape,j);
                if(gty_vstr_equal_cstr(field,member->name) && record->origins[j]!=NULL) { origin=record->origins[j];line=record->lines[j];break; }
            }
            status=gty_config_report(&parser,status,status==GTY_CAPACITY_EXCEEDED ? GTY_CONFIG_ERROR_RANGE:GTY_CONFIG_ERROR_INVALID_VALUE,
                line,vstr_from_cstr(origin),field);
        }
    }
    if (status == GTY_OK && candidate.app.default_profile.len != 0u) {
        bool found = false;
        for (size_t i = 0u; i < source->profile_count; ++i)
            if (vstr_ieq(source->profiles[i].value.id, candidate.app.default_profile)) { found = true; break; }
        if (!found) status = gty_config_report(&parser, GTY_INVALID_DATA, GTY_CONFIG_ERROR_INVALID_VALUE,
            source->lines[GTY_CONFIG_FIELD_app_default_profile],
            vstr_from_cstr(source->origins[GTY_CONFIG_FIELD_app_default_profile]), candidate.app.default_profile);
    }
    if (status == GTY_OK) { *out = candidate; *out_source = source; }
    else gty_config_source_destroy(source);
    return status;
}

gty_status gty_config_load(stl_allocator allocator,stl_allocator diagnostic_allocator,
    vstr path,int generation,gty_config_reader reader,void *context,gty_config *out,
    gty_config_source **out_source,gty_config_diagnostic *diagnostic) {
    if (diagnostic==NULL) return GTY_INVALID_ARGUMENT;
    return gty_config_load_impl(allocator,diagnostic_allocator,path,generation,reader,context,out,out_source,diagnostic);
}

size_t gty_config_source_file_count(const gty_config_source *source) { return source == NULL ? 0u : source->count; }
gty_status gty_config_source_theme(const gty_config_source *source, bool dark,
    gty_colors_config *colors, gty_palette_config *palette) {
    if (source == NULL || colors == NULL || palette == NULL) return GTY_INVALID_ARGUMENT;
    if (!source->system_themes) return GTY_INVALID_STATE;
    *colors = source->theme_colors[dark ? 1u : 0u];
    *palette = source->theme_palettes[dark ? 1u : 0u]; return GTY_OK;
}
gty_status gty_config_source_file_at(const gty_config_source *source, size_t index, const gty_config_file **out) {
    if (source == NULL || out == NULL || index >= source->count) return GTY_INVALID_ARGUMENT;
    *out = &source->files[index]; return GTY_OK;
}
typedef struct gty_config_replay { const gty_config_file *files; size_t count, next; stl_allocator allocator; } gty_config_replay;
static gty_status gty_config_replay_read(void *context,vstr parent,vstr name,size_t max_bytes,gty_config_file *out) {
    (void)parent; (void)name; gty_config_replay *replay = context;
    if (replay->next == replay->count) return GTY_INVALID_DATA;
    const gty_config_file *original = &replay->files[replay->next];
    if (original->text.len > max_bytes) return GTY_CAPACITY_EXCEEDED;
    gty_status status = gty_config_file_copy(replay->allocator,original,out);
    if (status == GTY_OK) ++replay->next;
    return status;
}
gty_status gty_config_source_replay(stl_allocator allocator,const gty_config_file *files, size_t count, int generation,
    gty_config *out, gty_config_source **out_source) {
    if (!gty_allocator_valid(allocator) || !files || !count || count > GTY_CONFIG_MAX_FILES || !out || !out_source || generation < 0) return GTY_INVALID_ARGUMENT;
    if (*out_source) return GTY_INVALID_STATE;
    for (size_t i = 0u; i < count; ++i) {
        if (files[i].path.data == NULL || files[i].text.data == NULL || !gty_config_path_valid(files[i].path) ||
            files[i].path.len > GTY_CONFIG_MAX_PATH_BYTES) return GTY_INVALID_DATA;
    }
    gty_config_replay replay = {files,count,0u,allocator}; gty_config result; gty_config_source *owner = NULL;
    gty_status status = gty_config_load_impl(allocator,allocator,files[0].path,generation,gty_config_replay_read,&replay,&result,&owner,NULL);
    if (status == GTY_OK && replay.next != count) status = GTY_INVALID_DATA;
    if (status != GTY_OK) { gty_config_source_destroy(owner); return status; }
    *out = result; *out_source = owner; return GTY_OK;
}
gty_status gty_config_source_clone(stl_allocator allocator,const gty_config_source *source,int generation,gty_config *out,gty_config_source **out_source) {
    if (source == NULL) return GTY_INVALID_ARGUMENT;
    return gty_config_source_replay(allocator,source->files, source->count, generation, out, out_source);
}

const cmeta_data_desc *gty_font_config_data(void) { return cmeta_reflected_data(gty_font_config); }
const cmeta_data_desc *gty_renderer_config_data(void) { return cmeta_reflected_data(gty_renderer_config); }
const cmeta_data_desc *gty_surface_config_data(void) { return cmeta_reflected_data(gty_surface_config); }
const cmeta_data_desc *gty_window_config_data(void) { return cmeta_reflected_data(gty_window_config); }
const cmeta_data_desc *gty_app_config_data(void) { return cmeta_reflected_data(gty_app_config); }
const cmeta_data_desc *gty_quick_terminal_config_data(void) { return cmeta_reflected_data(gty_quick_terminal_config); }
const cmeta_data_desc *gty_limits_config_data(void) { return cmeta_reflected_data(gty_limits_config); }
const cmeta_data_desc *gty_cursor_config_data(void) { return cmeta_reflected_data(gty_cursor_config); }
const cmeta_data_desc *gty_clipboard_config_data(void) { return cmeta_reflected_data(gty_clipboard_config); }
const cmeta_data_desc *gty_notifications_config_data(void) { return cmeta_reflected_data(gty_notifications_config); }
const cmeta_data_desc *gty_colors_config_data(void) { return cmeta_reflected_data(gty_colors_config); }
const cmeta_data_desc *gty_palette_config_data(void) { return cmeta_reflected_data(gty_palette_config); }
const cmeta_data_desc *gty_config_data(void) { return cmeta_reflected_data(gty_config); }

gty_status gty_config_check_limits(const gty_config *config, vstr *field) {
    if (config == NULL || field == NULL) return GTY_INVALID_ARGUMENT;
    for (size_t i = 0u; i < GTY_CONFIG_FIELD_COUNT; ++i) {
        const gty_config_policy *policy = &gty_config_policies[i];
        if (policy->kind != GTY_CONFIG_QUOTA) continue;
        uint64_t value; memcpy(&value,(const unsigned char *)config+policy->offset,sizeof(value));
        if (value < (uint64_t)policy->minimum ||
            (policy->maximum != 0. && value > (uint64_t)policy->maximum)) {
            *field = vstr_from_cstr(policy->name); return GTY_INVALID_DATA;
        }
    }
    return GTY_OK;
}
gty_status gty_config_check_reload(const gty_config *before, const gty_config *after, vstr *field) {
    if (before == NULL || after == NULL || field == NULL) return GTY_INVALID_ARGUMENT;
    for (size_t i = 0u; i < GTY_CONFIG_FIELD_COUNT; ++i) {
        const gty_config_policy *policy = &gty_config_policies[i];
        if (policy->update != GTY_CONFIG_STARTUP) continue;
        const unsigned char *a = (const unsigned char *)before + policy->offset;
        const unsigned char *b = (const unsigned char *)after + policy->offset;
        bool equal;
        if (policy->kind == GTY_CONFIG_BOOL) {
            bool left, right; memcpy(&left,a,sizeof(left)); memcpy(&right,b,sizeof(right)); equal = left == right;
        } else if (policy->kind == GTY_CONFIG_INT) {
            int left, right; memcpy(&left, a, sizeof(left)); memcpy(&right, b, sizeof(right)); equal = left == right;
        } else if (policy->kind == GTY_CONFIG_QUOTA) {
            uint64_t left, right; memcpy(&left, a, sizeof(left)); memcpy(&right, b, sizeof(right)); equal = left == right;
        } else if (policy->kind == GTY_CONFIG_COLOR) {
            uint32_t left, right; memcpy(&left, a, sizeof(left)); memcpy(&right, b, sizeof(right)); equal = left == right;
        } else if (policy->kind == GTY_CONFIG_TEXT) {
            vstr left, right; memcpy(&left, a, sizeof(left)); memcpy(&right, b, sizeof(right));
            if (!vstr_is_valid(left) || !vstr_is_valid(right)) return GTY_INVALID_ARGUMENT;
            equal = vstr_eq(left, right) != 0;
        } else return GTY_INVALID_STATE;
        if (!equal) { *field = vstr_from_cstr(policy->name); return GTY_INVALID_STATE; }
    }
    return GTY_OK;
}
