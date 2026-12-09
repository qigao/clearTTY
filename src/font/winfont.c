#include "legacy_internal.h"
#include "../common/allocation_internal.h"

enum { FNT_MAX_RESOURCES = 512, FNT_MAX_TYPES = 16,
       FNT_MAX_NAME = 1024, FNT_MAX_PIXELS = 256 * 1024 * 1024 };

static uint32_t fnt_u16(const uint8_t *p) { return (uint32_t)p[0]|((uint32_t)p[1]<<8u); }
static uint32_t fnt_u32(const uint8_t *p) { return fnt_u16(p)|(fnt_u16(p+2u)<<16u); }
static bool fnt_range(size_t size, uint64_t offset, uint64_t length) { return offset <= size && length <= size-offset; }
static bool fnt_overlap(uint64_t a, uint64_t n, uint64_t b, uint64_t m) { return n != 0u && m != 0u && a < b+m && b < a+n; }
static bool fnt_string(vstr bytes, size_t offset, vstr *out) {
    if (offset >= bytes.len) return false;
    const char *end = memchr(bytes.data+offset,0,bytes.len-offset);
    if (end == NULL || (size_t)(end-(bytes.data+offset)) > FNT_MAX_NAME) return false;
    *out = vstr_from_buf(bytes.data+offset,(size_t)(end-(bytes.data+offset))); return true;
}

cleartty_status font_fnt_charset(stl_allocator allocator,FT_Face face,font_charset *out) {
    FT_WinFNT_HeaderRec header; if (FT_Get_WinFNT_Header(face,&header) != 0) return CLEARTTY_INVALID_DATA;
    if (face->num_charmaps != 1 || !face->charmaps[0] || face->charmaps[0]->encoding !=
        (header.charset == FT_WinFNT_ID_MAC ? FT_ENCODING_APPLE_ROMAN : FT_ENCODING_NONE) ||
        FT_Set_Charmap(face,face->charmaps[0]) != 0) return CLEARTTY_INVALID_DATA;
    return font_charset_open_fnt(allocator,header.charset,out);
}

/* Raw admission precedes FreeType: its FNT reader appends missing name NULs,
 * assumes72dpi when resolutions are absent and clamps excessive nominal size. */
static cleartty_status fnt_header(stl_allocator allocator,vstr bytes) {
    const uint8_t *p = (const uint8_t *)bytes.data;
    if (bytes.len < 118u) return CLEARTTY_INVALID_DATA;
    uint32_t version = fnt_u16(p),header = version == 0x200u ? 118u : 148u,stride = version == 0x200u ? 4u : 6u;
    if ((version != 0x200u && version != 0x300u) || bytes.len < header || fnt_u32(p+2u) != bytes.len ||
        (version == 0x200u && bytes.len > 65535u) || fnt_u16(p+66u) != 0u ||
        p[80] > 1u || p[81] != 0u || p[82] != 0u || fnt_u16(p+83u) < 100u || fnt_u16(p+83u) > 1000u ||
        fnt_u32(p+109u) != 0u || p[117] != 0u) return CLEARTTY_INVALID_DATA;
    uint32_t points = fnt_u16(p+68u),vres = fnt_u16(p+70u),hres = fnt_u16(p+72u);
    uint32_t ascent = fnt_u16(p+74u),internal = fnt_u16(p+76u),external = fnt_u16(p+78u);
    uint32_t fixed = fnt_u16(p+86u),height = fnt_u16(p+88u),average = fnt_u16(p+91u),maximum = fnt_u16(p+93u);
    uint32_t first = p[95],last = p[96],row_bytes = fnt_u16(p+99u),bits = fnt_u32(p+113u);
    if (points == 0u || points > 4096u || vres == 0u || vres > 4096u || hres == 0u || hres > 4096u ||
        height == 0u || height > 4096u || ascent > height || internal >= height || external > 4096u-height ||
        (points*vres+36u)/72u == 0u || (points*vres+36u)/72u > height || last < first ||
        maximum == 0u || maximum > 4096u || fixed > maximum || average == 0u || average > maximum ||
        row_bytes == 0u || row_bytes%2u != 0u || bits%2u != 0u) return CLEARTTY_INVALID_DATA;
    uint32_t count = last-first+1u;
    if (p[97] >= count || p[98] >= count) return CLEARTTY_INVALID_DATA;
    if (version == 0x300u) {
        uint32_t flags = fnt_u32(p+118u);
        if (flags > 2u || (flags == 1u && fixed == 0u) || (flags == 2u && fixed != 0u)) return CLEARTTY_INVALID_DATA;
        for (unsigned i = 122u; i < 148u; ++i) if (p[i] != 0u) return CLEARTTY_INVALID_DATA;
    }
    uint32_t table_end = header+(count+1u)*stride,face_offset = fnt_u32(p+105u),device_offset = fnt_u32(p+101u);
    vstr family,device = {0};
    if (bits < table_end || bits >= bytes.len || face_offset < table_end || !fnt_string(bytes,face_offset,&family) || family.len == 0u ||
        (device_offset != 0u && (device_offset < table_end || !fnt_string(bytes,device_offset,&device)))) return CLEARTTY_INVALID_DATA;
    uint32_t actual_max = 0u; uint64_t work = 0u;
    for (uint32_t i = 0u; i <= count; ++i) {
        if (!fnt_range(bytes.len,header+(uint64_t)i*stride,stride)) return CLEARTTY_INVALID_DATA;
        const uint8_t *entry = p+header+i*stride;
        uint32_t width = fnt_u16(entry),offset = version == 0x200u ? fnt_u16(entry+2u) : fnt_u32(entry+2u);
        uint64_t length = (uint64_t)((width+7u)/8u)*height;
        if (width > 4096u || (i < count && (width == 0u || (fixed != 0u && width != fixed))) ||
            offset < bits || !fnt_range(bytes.len,offset,length) ||
            fnt_overlap(offset,length,face_offset,family.len+1u) ||
            (device_offset != 0u && fnt_overlap(offset,length,device_offset,device.len+1u))) return CLEARTTY_INVALID_DATA;
        if (i < count) { if (width > actual_max) actual_max = width; work += (uint64_t)width*height; }
        else for (uint64_t byte = 0u; byte < length; ++byte) if (p[offset+byte] != 0u) return CLEARTTY_INVALID_DATA;
    }
    if (work > FNT_MAX_PIXELS) return CLEARTTY_CAPACITY_EXCEEDED;
    if (actual_max != maximum) return CLEARTTY_INVALID_DATA;
    font_charset charset = {0}; cleartty_status status = font_charset_open_fnt(allocator,p[85],&charset);
    if (status == CLEARTTY_OK) { uint32_t scalar; status = font_charset_scalar(&charset,first+p[97],&scalar); if (status == CLEARTTY_OK) status = font_charset_scalar(&charset,first+p[98],&scalar); }
    font_charset_close(&charset); return status;
}

static bool fnt_resource_name(vstr bytes, uint64_t start, uint64_t end, uint32_t id) {
    if ((id&32768u) != 0u) return (id&32767u) != 0u;
    if (id < 2u || start+id >= end) return false;
    unsigned length = (unsigned char)bytes.data[start+id];
    return length != 0u && length <= end-start-id-1u;
}
static cleartty_status fnt_fontdir(vstr bytes, const fnt_container *container, uint32_t alignment) {
    const uint8_t *p = (const uint8_t *)bytes.data; bool seen[FNT_MAX_FACES] = {false};
    if (bytes.len < 2u || fnt_u16(p) != container->count) return CLEARTTY_INVALID_DATA;
    size_t cursor = 2u;
    for (unsigned i = 0u; i < container->count; ++i) {
        if (!fnt_range(bytes.len,cursor,115u)) return CLEARTTY_INVALID_DATA;
        uint32_t ordinal = fnt_u16(p+cursor); unsigned slot = 0u;
        while (slot < container->count && container->fonts[slot].ordinal != ordinal) ++slot;
        if (slot == container->count || seen[slot]) return CLEARTTY_INVALID_DATA;
        seen[slot] = true; const uint8_t *font = (const uint8_t *)container->fonts[slot].bytes.data;
        if (memcmp(p+cursor+2u,font,101u) != 0 || fnt_u32(p+cursor+111u) != 0u) return CLEARTTY_INVALID_DATA;
        cursor += 115u; vstr device,family,raw_device = {0},raw_family;
        if (!fnt_string(bytes,cursor,&device)) return CLEARTTY_INVALID_DATA;
        cursor += device.len+1u;
        if (!fnt_string(bytes,cursor,&family)) return CLEARTTY_INVALID_DATA;
        cursor += family.len+1u;
        uint32_t device_offset = fnt_u32(font+101u);
        if ((device_offset != 0u && !fnt_string(container->fonts[slot].bytes,device_offset,&raw_device)) ||
            !fnt_string(container->fonts[slot].bytes,fnt_u32(font+105u),&raw_family) ||
            !vstr_eq(device,raw_device) || !vstr_eq(family,raw_family)) return CLEARTTY_INVALID_DATA;
    }
    if (bytes.len-cursor >= alignment) return CLEARTTY_INVALID_DATA;
    for (; cursor < bytes.len; ++cursor) if (p[cursor] != 0u) return CLEARTTY_INVALID_DATA;
    return CLEARTTY_OK;
}

enum { PE_MAX_SECTIONS = 96,PE_MAX_REGIONS = 4096 };
typedef struct pe_section { uint32_t rva,virtual_size,offset,size; } pe_section;
typedef struct pe_region { size_t offset,length; unsigned kind; } pe_region;
typedef struct pe_source {
    vstr bytes,tree;
    pe_section sections[PE_MAX_SECTIONS]; unsigned section_count;
    pe_region regions[PE_MAX_REGIONS]; unsigned region_count;
} pe_source;
typedef struct pe_directory { uint32_t offset,count,named; } pe_directory;

/* Resource storage may be shared exactly, but partial overlap or interpreting
 * one region as different metadata cannot produce a second valid meaning. */
static cleartty_status pe_claim(pe_source *source,size_t offset,size_t length,unsigned kind) {
    if (!length) return CLEARTTY_OK;
    for (unsigned i = 0; i < source->region_count; ++i) {
        const pe_region *region = &source->regions[i];
        if (region->offset == offset && region->length == length && region->kind == kind) return CLEARTTY_OK;
        if (fnt_overlap(offset,length,region->offset,region->length)) return CLEARTTY_INVALID_DATA;
    }
    if (source->region_count == PE_MAX_REGIONS) return CLEARTTY_CAPACITY_EXCEEDED;
    source->regions[source->region_count++] = (pe_region){offset,length,kind}; return CLEARTTY_OK;
}
static cleartty_status pe_rva(const pe_source *source,uint32_t rva,uint32_t length,vstr *out) {
    if (!rva && !length) { *out = (vstr){0}; return CLEARTTY_OK; }
    for (unsigned i = 0; i < source->section_count; ++i) {
        const pe_section *section = &source->sections[i];
        if (rva >= section->rva && fnt_range(section->size,(uint64_t)rva-section->rva,length)) {
            *out = vstr_from_buf(source->bytes.data+section->offset+(rva-section->rva),length); return CLEARTTY_OK;
        }
    }
    return CLEARTTY_INVALID_DATA;
}
static cleartty_status pe_name(pe_source *source,uint32_t name,vstr *out) {
    *out = (vstr){0}; if (!(name&UINT32_C(0x80000000))) return name <= 65535u ? CLEARTTY_OK : CLEARTTY_INVALID_DATA;
    uint32_t offset = name&UINT32_C(0x7fffffff);
    if (offset%2u || !fnt_range(source->tree.len,offset,2u)) return CLEARTTY_INVALID_DATA;
    const uint8_t *p = (const uint8_t *)source->tree.data+offset; uint32_t count = fnt_u16(p);
    if (!count) return CLEARTTY_INVALID_DATA; if (count > FNT_MAX_NAME) return CLEARTTY_CAPACITY_EXCEEDED;
    if (!fnt_range(source->tree.len,offset+2u,(uint64_t)count*2u)) return CLEARTTY_INVALID_DATA;
    for (unsigned i = 0; i < count; ++i) {
        uint32_t unit = fnt_u16(p+2u+i*2u);
        if (unit >= 0xdc00u && unit <= 0xdfffu) return CLEARTTY_INVALID_DATA;
        if (unit >= 0xd800u && unit <= 0xdbffu) { if (++i == count) return CLEARTTY_INVALID_DATA; unit = fnt_u16(p+2u+i*2u); if (unit < 0xdc00u || unit > 0xdfffu) return CLEARTTY_INVALID_DATA; }
    }
    cleartty_status status = pe_claim(source,(size_t)(source->tree.data-source->bytes.data)+offset,2u+count*2u,5u);
    if (status == CLEARTTY_OK) *out = vstr_from_buf((const char *)p+2u,count*2u); return status;
}
static cleartty_status pe_dir(pe_source *source,uint32_t offset,unsigned depth,pe_directory *out) {
    if (offset%4u || !fnt_range(source->tree.len,offset,16u)) return CLEARTTY_INVALID_DATA;
    const uint8_t *p = (const uint8_t *)source->tree.data+offset;
    if (fnt_u32(p)) return CLEARTTY_INVALID_DATA;
    uint32_t named = fnt_u16(p+12u),count = named+fnt_u16(p+14u);
    if (count > (uint32_t)(depth == 0u ? FNT_MAX_TYPES : FNT_MAX_RESOURCES)) return CLEARTTY_CAPACITY_EXCEEDED;
    if ((depth == 2u && named) || !fnt_range(source->tree.len,offset+16u,(uint64_t)count*8u)) return CLEARTTY_INVALID_DATA;
    cleartty_status status = pe_claim(source,(size_t)(source->tree.data-source->bytes.data)+offset,16u+count*8u,depth+1u); if (status != CLEARTTY_OK) return status;
    vstr names[FNT_MAX_RESOURCES]; uint32_t previous = 0u;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t name = fnt_u32(p+16u+i*8u),child = fnt_u32(p+20u+i*8u);
        if (((name&UINT32_C(0x80000000)) != 0u) != (i < named) || ((child&UINT32_C(0x80000000)) != 0u) != (depth < 2u)) return CLEARTTY_INVALID_DATA;
        status = pe_name(source,name,&names[i]); if (status != CLEARTTY_OK) return status;
        if (i < named) { for (uint32_t j = 0; j < i; ++j) if (vstr_eq(names[i],names[j])) return CLEARTTY_INVALID_DATA; }
        else { if (i > named && name <= previous) return CLEARTTY_INVALID_DATA; previous = name; }
    }
    *out = (pe_directory){offset+16u,count,named}; return CLEARTTY_OK;
}
static cleartty_status pe_headers(vstr bytes,uint32_t pe,pe_source *source) {
    const uint8_t *p = (const uint8_t *)bytes.data;
    if (!fnt_range(bytes.len,pe,24u) || fnt_u32(p+pe) != 0x4550u) return CLEARTTY_INVALID_DATA;
    uint32_t count = fnt_u16(p+pe+6u),optional = fnt_u16(p+pe+20u); uint64_t start = (uint64_t)pe+24u,table = start+optional;
    if (!count) return CLEARTTY_INVALID_DATA; if (count > PE_MAX_SECTIONS) return CLEARTTY_CAPACITY_EXCEEDED;
    if (optional < 2u || !fnt_range(bytes.len,start,optional) || !fnt_range(bytes.len,table,(uint64_t)count*40u)) return CLEARTTY_INVALID_DATA;
    const uint8_t *opt = p+start; uint32_t magic = fnt_u16(opt),directory = magic == 0x10bu ? 96u : 112u;
    if ((magic != 0x10bu && magic != 0x20bu) || optional < directory) return CLEARTTY_INVALID_DATA;
    uint32_t directories = fnt_u32(opt+directory-4u),headers = fnt_u32(opt+60u);
    if (directories < 3u || directories > (optional-directory)/8u || headers < table+(uint64_t)count*40u || headers > bytes.len) return CLEARTTY_INVALID_DATA;
    uint32_t rva = fnt_u32(opt+directory+16u),length = fnt_u32(opt+directory+20u); if (!rva || !length) return CLEARTTY_INVALID_DATA;
    source->bytes = bytes; source->section_count = count;
    for (unsigned i = 0; i < count; ++i) {
        const uint8_t *entry = p+table+i*40u; pe_section section = {fnt_u32(entry+12u),fnt_u32(entry+8u),fnt_u32(entry+20u),fnt_u32(entry+16u)};
        uint32_t extent = section.virtual_size > section.size ? section.virtual_size : section.size;
        if (section.rva < headers || (uint64_t)section.rva+extent > UINT64_C(0x100000000) ||
            (section.size && (section.offset < headers || !fnt_range(bytes.len,section.offset,section.size)))) return CLEARTTY_INVALID_DATA;
        for (unsigned j = 0; j < i; ++j) {
            const pe_section *other = &source->sections[j]; uint32_t other_extent = other->virtual_size > other->size ? other->virtual_size : other->size;
            if (fnt_overlap(section.rva,extent,other->rva,other_extent) || fnt_overlap(section.offset,section.size,other->offset,other->size)) return CLEARTTY_INVALID_DATA;
        }
        source->sections[i] = section;
    }
    return pe_rva(source,rva,length,&source->tree);
}
static cleartty_status fnt_collect_pe(stl_allocator allocator,vstr bytes,uint32_t pe,fnt_container *out) {
    pe_source source = {0}; cleartty_status status = pe_headers(bytes,pe,&source); if (status != CLEARTTY_OK) return status;
    pe_directory root; status = pe_dir(&source,0u,0u,&root); if (status != CLEARTTY_OK) return status;
    fnt_resource fontdirs[FNT_MAX_FACES]; unsigned dir_count = 0u,resources = 0u; const uint8_t *tree = (const uint8_t *)source.tree.data;
    for (unsigned i = 0; i < root.count; ++i) {
        uint32_t type = fnt_u32(tree+root.offset+i*8u); pe_directory names;
        status = pe_dir(&source,fnt_u32(tree+root.offset+i*8u+4u)&UINT32_C(0x7fffffff),1u,&names); if (status != CLEARTTY_OK) return status;
        for (unsigned j = 0; j < names.count; ++j) {
            uint32_t id = fnt_u32(tree+names.offset+j*8u); pe_directory languages;
            status = pe_dir(&source,fnt_u32(tree+names.offset+j*8u+4u)&UINT32_C(0x7fffffff),2u,&languages); if (status != CLEARTTY_OK) return status;
            if (type == 8u && (!id || id > 65535u)) return CLEARTTY_INVALID_DATA;
            for (unsigned k = 0; k < languages.count; ++k) {
                if (resources++ == FNT_MAX_RESOURCES) return CLEARTTY_CAPACITY_EXCEEDED;
                uint32_t language = fnt_u32(tree+languages.offset+k*8u),offset = fnt_u32(tree+languages.offset+k*8u+4u);
                if (offset%4u || !fnt_range(source.tree.len,offset,16u)) return CLEARTTY_INVALID_DATA;
                status = pe_claim(&source,(size_t)(source.tree.data-bytes.data)+offset,16u,6u); if (status != CLEARTTY_OK) return status;
                const uint8_t *entry = tree+offset; if (fnt_u32(entry+12u)) return CLEARTTY_INVALID_DATA;
                vstr payload; status = pe_rva(&source,fnt_u32(entry),fnt_u32(entry+4u),&payload); if (status != CLEARTTY_OK) return status;
                status = pe_claim(&source,payload.len ? (size_t)(payload.data-bytes.data) : 0u,payload.len,7u); if (status != CLEARTTY_OK) return status;
                if (type == 8u) {
                    if (out->count == FNT_MAX_FACES) return CLEARTTY_CAPACITY_EXCEEDED;
                    status = fnt_header(allocator,payload); if (status != CLEARTTY_OK) return status;
                    out->fonts[out->count++] = (fnt_resource){payload,(uint16_t)id,(uint16_t)language};
                } else if (type == 7u) {
                    if (dir_count == FNT_MAX_FACES) return CLEARTTY_CAPACITY_EXCEEDED;
                    for (unsigned n = 0; n < dir_count; ++n) if (fontdirs[n].language == language) return CLEARTTY_INVALID_DATA;
                    fontdirs[dir_count++] = (fnt_resource){payload,0u,(uint16_t)language};
                }
            }
        }
    }
    if (!out->count || !dir_count) return CLEARTTY_INVALID_DATA;
    bool matched[FNT_MAX_FACES] = {false};
    for (unsigned i = 0; i < dir_count; ++i) {
        fnt_container language_fonts = {0};
        for (unsigned j = 0; j < out->count; ++j) if (out->fonts[j].language == fontdirs[i].language) { matched[j] = true; language_fonts.fonts[language_fonts.count++] = out->fonts[j]; }
        if (!language_fonts.count) return CLEARTTY_INVALID_DATA;
        status = fnt_fontdir(fontdirs[i].bytes,&language_fonts,1u); if (status != CLEARTTY_OK) return status;
    }
    for (unsigned i = 0; i < out->count; ++i) if (!matched[i]) return CLEARTTY_INVALID_DATA;
    return CLEARTTY_OK;
}

static cleartty_status fnt_collect(stl_allocator allocator,vstr bytes, fnt_container *out) {
    const uint8_t *p = (const uint8_t *)bytes.data; out->count = 0u;
    if (bytes.len < 2u) return CLEARTTY_OK;
    uint32_t signature = fnt_u16(p);
    if (signature == 0x200u || signature == 0x300u) {
        cleartty_status status = fnt_header(allocator,bytes); if (status != CLEARTTY_OK) return status;
        out->fonts[0] = (fnt_resource){bytes,0u,0u}; out->count = 1u; return CLEARTTY_OK;
    }
    if (signature != 0x5a4du) return CLEARTTY_OK;
    if (bytes.len < 64u) return CLEARTTY_INVALID_DATA;
    uint32_t ne = fnt_u32(p+60u);
    if (ne >= 64u && fnt_range(bytes.len,ne,4u) && fnt_u32(p+ne) == 0x4550u) return fnt_collect_pe(allocator,bytes,ne,out);
    if (ne < 64u || !fnt_range(bytes.len,ne,64u) || fnt_u16(p+ne) != 0x454eu) return CLEARTTY_INVALID_DATA;
    uint64_t start = (uint64_t)ne+fnt_u16(p+ne+36u),end = (uint64_t)ne+fnt_u16(p+ne+38u);
    if (start < (uint64_t)ne+64u || end <= start+2u || end > bytes.len) return CLEARTTY_INVALID_DATA;
    uint32_t shift = fnt_u16(p+start); if (shift > 16u) return CLEARTTY_INVALID_DATA;
    uint32_t alignment = 1u<<shift; uint64_t cursor = start+2u;
    uint64_t ranges[FNT_MAX_RESOURCES][2]; unsigned resources = 0u,types = 0u;
    uint16_t type_ids[FNT_MAX_TYPES]; vstr fontdir = {0}; bool terminated = false,font_type = false;
    while (cursor+2u <= end) {
        uint32_t type = fnt_u16(p+cursor);
        if (type == 0u) { terminated = true; break; }
        if (!fnt_range((size_t)end,cursor,8u) || !fnt_resource_name(bytes,start,end,type) || fnt_u32(p+cursor+4u) != 0u) return CLEARTTY_INVALID_DATA;
        if (types == FNT_MAX_TYPES) return CLEARTTY_CAPACITY_EXCEEDED;
        for (unsigned i = 0u; i < types; ++i) if (type_ids[i] == type) return CLEARTTY_INVALID_DATA;
        type_ids[types++] = (uint16_t)type;
        uint32_t count = fnt_u16(p+cursor+2u); cursor += 8u;
        if (count == 0u || !fnt_range((size_t)end,cursor,(uint64_t)count*12u)) return CLEARTTY_INVALID_DATA;
        if (count > FNT_MAX_RESOURCES-resources) return CLEARTTY_CAPACITY_EXCEEDED;
        if (type == 0x8008u) {
            if (font_type) return CLEARTTY_INVALID_DATA;
            font_type = true; if (count > FNT_MAX_FACES) return CLEARTTY_CAPACITY_EXCEEDED;
        }
        if (type == 0x8007u && count != 1u) return CLEARTTY_INVALID_DATA;
        for (uint32_t i = 0u; i < count; ++i,cursor += 12u) {
            uint64_t offset = (uint64_t)fnt_u16(p+cursor)<<shift,length = (uint64_t)fnt_u16(p+cursor+2u)<<shift;
            uint32_t id = fnt_u16(p+cursor+6u);
            if (offset < end || length == 0u || !fnt_range(bytes.len,offset,length) || !fnt_resource_name(bytes,start,end,id)) return CLEARTTY_INVALID_DATA;
            for (unsigned j = 0u; j < resources; ++j)
                if (fnt_overlap(offset,length,ranges[j][0],ranges[j][1])) return CLEARTTY_INVALID_DATA;
            ranges[resources][0] = offset; ranges[resources++][1] = length;
            vstr resource = vstr_from_buf(bytes.data+offset,(size_t)length);
            if (type == 0x8007u) fontdir = resource;
            if (type != 0x8008u) continue;
            if ((id&32768u) == 0u || length < 6u) return CLEARTTY_INVALID_DATA;
            for (unsigned j = 0u; j < out->count; ++j) if (out->fonts[j].ordinal == (id&32767u)) return CLEARTTY_INVALID_DATA;
            uint32_t size = fnt_u32((const uint8_t *)resource.data+2u);
            if (size > length || length-size >= alignment) return CLEARTTY_INVALID_DATA;
            for (uint64_t j = size; j < length; ++j) if ((unsigned char)resource.data[j] != 0u) return CLEARTTY_INVALID_DATA;
            resource.len = size; cleartty_status status = fnt_header(allocator,resource); if (status != CLEARTTY_OK) return status;
            out->fonts[out->count++] = (fnt_resource){resource,(uint16_t)(id&32767u),0u};
        }
    }
    if (!terminated || out->count == 0u || fontdir.len == 0u) return CLEARTTY_INVALID_DATA;
    return fnt_fontdir(fontdir,out,alignment);
}

cleartty_status font_collect_winfont(stl_allocator allocator,vstr bytes,fnt_container *out) {
    if (!allocator_valid(allocator) || out==NULL) return CLEARTTY_INVALID_ARGUMENT;
    fnt_container result = {0}; cleartty_status status = fnt_collect(allocator,bytes,&result); if (status == CLEARTTY_OK) *out = result; return status;
}
cleartty_status font_preflight_winfont(stl_allocator allocator,vstr bytes) {
    if (!allocator_valid(allocator)) return CLEARTTY_INVALID_ARGUMENT;
    fnt_container container;
    return fnt_collect(allocator,bytes,&container);
}
cleartty_status font_admit_fnt(stl_allocator allocator,vstr bytes, FT_Face face) {
    cleartty_status status = fnt_header(allocator,bytes); if (status != CLEARTTY_OK) return status;
    if (face->face_index != 0 || face->num_faces != 1) return CLEARTTY_INVALID_DATA;
    vstr selected = bytes; const uint8_t *p = (const uint8_t *)selected.data;
    FT_WinFNT_HeaderRec decoded_header; if (FT_Get_WinFNT_Header(face,&decoded_header) != 0 || decoded_header.charset != p[85]) return CLEARTTY_INVALID_DATA;
    uint32_t height = fnt_u16(p+88u),ascent = fnt_u16(p+74u),external = fnt_u16(p+78u);
    uint32_t version = fnt_u16(p),header = version == 0x200u ? 118u : 148u,stride = version == 0x200u ? 4u : 6u;
    uint32_t first = p[95],count = (uint32_t)p[96]-first+1u;
    if (face->num_glyphs != (FT_Long)count+1 || face->size->metrics.ascender != (FT_Pos)ascent*64 ||
        face->size->metrics.descender != -(FT_Pos)(height-ascent)*64 || face->size->metrics.height != (FT_Pos)(height+external)*64 ||
        face->size->metrics.y_ppem != (fnt_u16(p+68u)*fnt_u16(p+70u)+36u)/72u) return CLEARTTY_INVALID_DATA;
    for (uint32_t i = 0u; i < count; ++i) {
        const uint8_t *entry = p+header+i*stride;
        uint32_t width = fnt_u16(entry),offset = version == 0x200u ? fnt_u16(entry+2u) : fnt_u32(entry+2u),pitch = (width+7u)/8u;
        if (FT_Get_Char_Index(face,first+i) != i+1u) return CLEARTTY_INVALID_DATA;
        FT_Error error = FT_Load_Glyph(face,i+1u,FT_LOAD_SBITS_ONLY);
        if (error != 0) return error == FT_Err_Out_Of_Memory ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_INVALID_DATA;
        const FT_Bitmap *bitmap = &face->glyph->bitmap;
        if (face->glyph->format != FT_GLYPH_FORMAT_BITMAP || face->glyph->advance.x != (FT_Pos)width*64 ||
            face->glyph->bitmap_left != 0 || face->glyph->bitmap_top != (int)ascent || bitmap->width != width || bitmap->rows != height ||
            bitmap->pitch != (int)pitch || bitmap->pixel_mode != FT_PIXEL_MODE_MONO || bitmap->buffer == NULL) return CLEARTTY_INVALID_DATA;
        for (uint32_t y = 0u; y < height; ++y) for (uint32_t x = 0u; x < pitch; ++x)
            if (bitmap->buffer[(size_t)y*pitch+x] != p[offset+(size_t)x*height+y]) return CLEARTTY_INVALID_DATA;
    }
    return CLEARTTY_OK;
}
