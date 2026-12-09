#include <cleartty/shell_directory.h>
#include <uri_parser.h>
#include <core/fmt.h>
#include <string.h>

static bool shell_host(vstr host) {
    if (host.len > CLEARTTY_SHELL_HOST_MAX_BYTES) return false;
    /* Foreign URI parser boundary: its bounded path carrier is deliberately
     * unused. It validates only this authority, never a clipped long path. */
    char authority[CLEARTTY_SHELL_HOST_MAX_BYTES+9];
    int count = fmt(authority,sizeof(authority),"file://{}/",host);
    if (count <= 0 || (size_t)count >= sizeof(authority)) return false;
    uri_t parsed;
    if (uri_parse(authority,&parsed) == 0 || parsed.valid == 0u ||
        parsed.component_flags != 0u || parsed.overflow_flags != 0u) return false;
    /* UriParser's host carrier excludes the brackets of an IP literal. The
     * directory value preserves the original authority including those bytes. */
    size_t brackets = parsed.host_type == URI_HOST_IPV6ADDR || parsed.host_type == URI_HOST_IPVFUTURE ? 2u : 0u;
    return strlen(parsed.host)+brackets == host.len;
}
static bool shell_path(vstr path) {
    if (path.len == 0u || path.data[0] != '/' || !vstr_utf8_valid(path)) return false;
    while (path.len != 0u) {
        uint32_t value;
        if (!vstr_utf8_next(&path,&value) || value < 0x20u ||
            (value >= 0x7fu && value <= 0x9fu) || value == '\\') return false;
    }
    return true;
}
bool cleartty_shell_directory_valid(const cleartty_shell_directory *directory) {
    if (directory == NULL || directory->host_length > CLEARTTY_SHELL_HOST_MAX_BYTES ||
        directory->path_length > CLEARTTY_SHELL_PATH_MAX_BYTES ||
        directory->host[directory->host_length] != '\0' ||
        directory->path[directory->path_length] != '\0') return false;
    if (directory->path_length == 0u) return directory->host_length == 0u;
    vstr host = vstr_from_buf(directory->host,directory->host_length);
    return memchr(host.data,0,host.len) == NULL && shell_host(host) &&
        shell_path(vstr_from_buf(directory->path,directory->path_length));
}
static int shell_hex(unsigned char value) {
    if (value >= '0' && value <= '9') return value-'0';
    if (value >= 'a' && value <= 'f') return value-'a'+10;
    if (value >= 'A' && value <= 'F') return value-'A'+10;
    return -1;
}
cleartty_status cleartty_shell_directory_parse(vstr uri, cleartty_shell_directory *out) {
    if (out == NULL || !vstr_is_valid(uri)) return CLEARTTY_INVALID_ARGUMENT;
    if (uri.len > CLEARTTY_SHELL_URI_MAX_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    cleartty_shell_directory next = {0};
    if (uri.len == 0u) { *out = next; return CLEARTTY_OK; }
    if (uri.len < 6u || !vstr_ieq(vstr_from_buf(uri.data,5u),vstr_from_cstr("file:"))) return CLEARTTY_INVALID_DATA;
    vstr path = vstr_from_buf(uri.data+5u,uri.len-5u);
    if (path.data[0] != '/') return CLEARTTY_INVALID_DATA;
    if (path.len >= 2u && path.data[1] == '/') {
        size_t end = 2u;
        while (end < path.len && path.data[end] != '/') ++end;
        if (end == path.len) return CLEARTTY_INVALID_DATA;
        size_t host_length = end-2u;
        if (host_length > CLEARTTY_SHELL_HOST_MAX_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
        vstr host = vstr_from_buf(path.data+2u,host_length);
        if (memchr(host.data,0,host.len) != NULL || !shell_host(host)) return CLEARTTY_INVALID_DATA;
        memcpy(next.host,host.data,host.len); next.host_length = (uint16_t)host.len;
        path = vstr_from_buf(path.data+end,path.len-end);
    }
    size_t length = 0u;
    for (size_t i = 0u; i < path.len; ++i) {
        unsigned char value = (unsigned char)path.data[i];
        if (value == '%') {
            if (path.len-i < 3u) return CLEARTTY_INVALID_DATA;
            int high = shell_hex((unsigned char)path.data[i+1u]), low = shell_hex((unsigned char)path.data[i+2u]);
            if (high < 0 || low < 0) return CLEARTTY_INVALID_DATA;
            value = (unsigned char)(high*16+low); i += 2u;
            if (value == '/' || value == '\\') return CLEARTTY_INVALID_DATA;
        } else if (!((value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
            (value >= '0' && value <= '9') || strchr("/-._~!$&'()*+,;=:@",value) != NULL)) return CLEARTTY_INVALID_DATA;
        if (length == CLEARTTY_SHELL_PATH_MAX_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
        next.path[length++] = (char)value;
    }
    next.path_length = (uint16_t)length;
    if (!shell_path(vstr_from_buf(next.path,length))) return CLEARTTY_INVALID_DATA;
    *out = next; return CLEARTTY_OK;
}
