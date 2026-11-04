#include "settings.h"
#include "text_scratch_win32.h"
#include "../../platform/win32/file_win32.h"
#include <cleartty/input.h>
#include <cleartty/font_families.h>
#include <cleartty/system_theme.h>
#include <salts_unicode.h>
#include <fmt.h>
#include <tlog.h>
#include <windows.h>
#include <limits.h>
#include <wchar.h>

enum { CHECK_TEXT_BYTES = 4096,CHECK_CLUSTERS = 256,CHECK_REPORT_BYTES = 256*1024 };
typedef struct check_cluster { uint32_t scalars[GTY_GRAPHEME_MAX_SCALARS]; size_t length,slot; } check_cluster;
typedef struct check_output { HANDLE handle; bool console; size_t bytes; stl_allocator allocator; } check_output;

static gty_status check_argument(stl_allocator allocator,const wchar_t *wide,size_t maximum,gty_owned_bytes *out) {
    gty_owned_bytes text={0};
    if (!gty_allocator_valid(allocator) || wide==NULL || out==NULL) return GTY_INVALID_ARGUMENT;
    if (!gty_owned_bytes_empty(out)) return GTY_INVALID_STATE;
    if (wide[0]==L'\0') return GTY_INVALID_DATA;
    gty_status status=gty_win32_text_utf8(allocator,wide,maximum,&text);
    if (status==GTY_OK) *out=text;
    else gty_owned_bytes_destroy(&text);
    return status;
}
static bool check_number(const wchar_t *text, uint32_t *out) {
    uint32_t value = 0u;
    if (*text == 0) return false;
    for (; *text != 0; ++text) {
        if (*text < L'0' || *text > L'9') return false;
        uint32_t digit = (uint32_t)(*text-L'0');
        if (value > (UINT32_MAX-digit)/10u) return false;
        value = value*10u+digit;
    }
    if (value == 0u) return false;
    *out = value; return true;
}
static gty_status check_output_open(check_output *out) {
    HANDLE handle = GetStdHandle(STD_OUTPUT_HANDLE);
    if (handle == NULL || handle == INVALID_HANDLE_VALUE) return GTY_IO_ERROR;
    DWORD type = GetFileType(handle),mode;
    if (type == FILE_TYPE_CHAR) {
        out->console = GetConsoleMode(handle,&mode) != 0;
        /* A character device such as NUL has no console mode. This is handle
         * capability discovery before any write, not write-error recovery. */
        if (!out->console && GetLastError() != ERROR_INVALID_HANDLE) return GTY_IO_ERROR;
    } else if (type != FILE_TYPE_DISK && type != FILE_TYPE_PIPE) return GTY_IO_ERROR;
    out->handle = handle; return GTY_OK;
}
/* Writes borrow text synchronously. Transport is selected once; a failed
 * console write never switches to a byte-write path. The caller owns its line. */
static gty_status check_emit(check_output *out,vstr text) {
    if (out==NULL || !gty_allocator_valid(out->allocator) || !vstr_is_valid(text)) return GTY_INVALID_ARGUMENT;
    if (out->bytes>CHECK_REPORT_BYTES) return GTY_INVALID_STATE;
    size_t length=text.len,offset=0u; gty_status status=GTY_OK;
    if (length>CHECK_REPORT_BYTES-out->bytes) return GTY_CAPACITY_EXCEEDED;
    if (out->console && length!=0u) {
        int units=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data,(int)length,NULL,0);
        if (units<=0) return GTY_INVALID_DATA;
        void *wide=NULL; size_t bytes=0u;
        status=gty_array_allocate(out->allocator,(size_t)units,sizeof(wchar_t),&wide,&bytes);
        if (status!=GTY_OK) return status;
        if (MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data,(int)length,wide,units)!=units) status=GTY_INVALID_DATA;
        while (status==GTY_OK && offset<(size_t)units) {
            DWORD count=0u;
            if (!WriteConsoleW(out->handle,(const wchar_t *)wide+offset,(DWORD)((size_t)units-offset),&count,NULL) || count==0u) status=GTY_IO_ERROR;
            else offset+=count;
        }
        out->allocator.deallocate(out->allocator.context,wide,bytes);
    } else while (offset<length) {
        DWORD count=0u;
        if (!WriteFile(out->handle,text.data+offset,(DWORD)(length-offset),&count,NULL) || count==0u) { status=GTY_IO_ERROR; break; }
        offset+=count;
    }
    if (status==GTY_OK) out->bytes+=length;
    return status;
}
/* Fixed local schemas have only plain string substitutions. This is a storage
 * and write bridge; Salts fmt remains the formatter, without size probing. */
static gty_status check_line(check_output *output,size_t literals,const char *pattern,const vstr *fields,size_t count) {
    if (output==NULL || pattern==NULL || count>8u) return GTY_INVALID_ARGUMENT;
    if (output->bytes>CHECK_REPORT_BYTES) return GTY_INVALID_STATE;
    gty_owned_bytes line={0};
    gty_status status=gty_win32_text_allocate(output->allocator,literals,fields,count,CHECK_REPORT_BYTES-output->bytes,&line);
    if (status!=GTY_OK) return status;
    fmt_arg_t arguments[8];
    for (size_t i=0u;i<count;++i) arguments[i]=fmt_arg_strv(fields[i]);
    status=gty_win32_text_complete(&line,fmt_print((char *)line.bytes.data,line.bytes.len+1u,pattern,arguments,count));
    if (status==GTY_OK) status=check_emit(output,line.bytes);
    gty_owned_bytes_destroy(&line); return status;
}
static gty_status check_numbers(const uint64_t *values,size_t count,char storage[][32],vstr *fields) {
    for (size_t i=0u;i<count;++i) {
        int written=fmt(storage[i],32u,"{}",values[i]);
        if (written<=0 || written>=32) return GTY_INVALID_STATE;
        fields[i]=vstr_from_buf(storage[i],(size_t)written);
    }
    return GTY_OK;
}
static gty_status check_short(check_output *output,const char *line,int written,size_t capacity) {
    if (written<0 || (size_t)written>=capacity) return GTY_INVALID_STATE;
    return check_emit(output,vstr_from_buf(line,(size_t)written));
}
static gty_status check_text(vstr text, check_cluster clusters[CHECK_CLUSTERS], size_t *count) {
    if (text.len == 0u) return GTY_INVALID_ARGUMENT;
    if (text.len > CHECK_TEXT_BYTES) return GTY_CAPACITY_EXCEEDED;
    size_t cursor = 0u,total = 0u;
    while (cursor < text.len) {
        if (total == CHECK_CLUSTERS) return GTY_CAPACITY_EXCEEDED;
        vstr cluster; salts_unicode_status status = salts_unicode_grapheme_next(text,&cursor,&cluster);
        if (status != SALTS_UNICODE_OK) return GTY_INVALID_DATA;
        check_cluster *item = clusters+total; size_t at = 0u; item->length = 0u;
        while (at < cluster.len) {
            if (item->length == GTY_GRAPHEME_MAX_SCALARS) return GTY_CAPACITY_EXCEEDED;
            salts_unicode_scalar scalar;
            if (salts_unicode_utf8_next(cluster,&at,&scalar) != SALTS_UNICODE_OK ||
                scalar.value < 0x20u || (scalar.value >= 0x7fu && scalar.value <= 0x9fu)) return GTY_INVALID_DATA;
            item->scalars[item->length++] = scalar.value;
        }
        ++total;
    }
    *count = total; return GTY_OK;
}
static gty_status check_limit_line(check_output *output,const char *name,uint64_t value) {
    char digits[1][32]; vstr fields[2]={vstr_from_cstr(name)};
    gty_status status=check_numbers(&value,1u,digits,fields+1);
    return status==GTY_OK?check_line(output,sizeof("=\r\n")-1u,"{}={}\r\n",fields,2u):status;
}
static gty_status check_report(check_output *output,const gty_config *config,const gty_config_source *source,
    const gty_app_font_assets *assets,const gty_font *font,uint32_t dpi) {
    const gty_config_file *file; gty_font_metrics metrics; gty_font_families families;
    gty_status status=gty_config_source_file_at(source,0u,&file);
    if (status!=GTY_OK) return status;
    status=gty_font_get_metrics(font,&metrics);
    if (status!=GTY_OK) return status;
    status=gty_font_families_parse(config->font.fallback_families,&families);
    if (status!=GTY_OK) return status;
    char digits[7][32]; vstr fields[8]={file->path};
    const uint64_t values[]={dpi,assets->request.options.pixel_height,metrics.cell_width,metrics.cell_height,
        gty_config_source_file_count(source),gty_config_profile_count(source),gty_config_hint_count(source)};
    status=check_numbers(values,7u,digits,fields+1);
    if (status==GTY_OK) status=check_line(output,
        sizeof("Configuration: \r\nDPI: ; font pixels: ; cell: x\r\nSources: ; profiles: ; hints: \r\n")-1u,
        "Configuration: {}\r\nDPI: {}; font pixels: {}; cell: {}x{}\r\nSources: {}; profiles: {}; hints: {}\r\n",fields,8u);
    if (status!=GTY_OK) return status;
#define CHECK_LIMIT(kind, section, type, member, initial, low, high, update) \
    status=check_limit_line(output,#section "." #member,config->section.member); if (status!=GTY_OK) return status;
    Replay(GTY_LIMITS_CONFIG_SCHEMA,CHECK_LIMIT)
#undef CHECK_LIMIT
    for (size_t i=0u;i<assets->request.source_count;++i) {
        const uint64_t numbers[]={i,assets->items[i].face_index}; vstr numeric[2];
        status=check_numbers(numbers,2u,digits,numeric);
        if (status!=GTY_OK) return status;
        vstr name=i==0u?assets->primary_path.bytes.data!=NULL?assets->primary_path.bytes:config->font.family:families.names[i-1u];
        const vstr font_fields[]={numeric[0],vstr_from_cstr(i==0u && assets->primary_path.bytes.data!=NULL?"file":"family"),name,numeric[1]};
        status=check_line(output,sizeof("Font[] = face=\r\n")-1u,"Font[{}] {}={} face={}\r\n",font_fields,4u);
        if (status!=GTY_OK) return status;
    }
    const vstr permissions[]={vstr_from_cstr(config->clipboard.osc52_read?"true":"false"),vstr_from_cstr(config->clipboard.osc52_write?"true":"false")};
    status=check_line(output,sizeof("clipboard.osc52_read=\r\nclipboard.osc52_write=\r\n")-1u,
        "clipboard.osc52_read={}\r\nclipboard.osc52_write={}\r\n",permissions,2u);
    if (status!=GTY_OK) return status;
    const char *style_names[]={"bold","italic","bold-italic"}; size_t slot=assets->request.source_count;
    for (size_t i=0u;i<GTY_FONT_STYLE_COUNT-1u;++i) {
        vstr style=vstr_from_cstr(style_names[i]);
        if (assets->request.styles[i].source.bytes.len==0u)
            status=check_line(output,sizeof("Style : unconfigured (no ink)\r\n")-1u,"Style {}: unconfigured (no ink)\r\n",&style,1u);
        else {
            const uint64_t numbers[]={slot++,assets->styled[i].face_index,assets->request.styles[i].weight}; vstr numeric[3];
            status=check_numbers(numbers,3u,digits,numeric);
            if (status!=GTY_OK) return status;
            const vstr style_fields[]={numeric[0],style,assets->style_paths[i].bytes,numeric[1],numeric[2]};
            status=check_line(output,sizeof("Font[] style= file= face= weight=\r\n")-1u,
                "Font[{}] style={} file={} face={} weight={}\r\n",style_fields,5u);
        }
        if (status!=GTY_OK) return status;
    }
    return check_emit(output,vstr_from_cstr("Settings, keybindings and fonts validated. GPU and shell startup are not tested.\r\n"));
}

int wmain(int argc, wchar_t **argv) {
    const tlog_config_t options = {.min_level=SALTS_LOG_LEVEL_ERROR,.buffer_size=262144u,.pool_size=262144u};
    tlog_t *log = tlog_create(&options); if (log == NULL) return 1;
    const cmeta_console_sink_opts_t sink_options = {.output=stderr,.use_colors=0,.pattern="{component}: {message}"};
    cmeta_log_sink_t *sink = cmeta_sink_console_create(&sink_options);
    if (sink == NULL || tlog_add_sink(log,sink) != 0) { if (sink != NULL) cmeta_sink_destroy(sink); tlog_destroy(log); return 1; }
    gty_status status = GTY_OK; const char *phase = "arguments";
    gty_owned_bytes path={0},text={0},keys_path={0};
    gty_win32_file keys_text = {0};
    gty_config config; gty_config_source *source = NULL; gty_config_diagnostic diagnostic = {0};
    gty_app_font_assets assets = {0}; gty_font *font = NULL; uint32_t dpi = 0u;
    check_cluster clusters[CHECK_CLUSTERS]; size_t cluster_count = 0u,missing = 0u;
    stl_allocator allocator=gty_heap_allocator(); check_output output={.allocator=allocator}; vstr field={0};
    if (argc == 2 && wcscmp(argv[1],L"--help") == 0) {
        status = check_output_open(&output);
        if (status == GTY_OK) status = check_emit(&output,vstr_from_cstr(
            "Usage: cleartty-config --config FILE --dpi N [--text TEXT]\r\n"
            "Validate INI, keybindings and explicit fonts without a window or shell.\r\n"
            "DPI is required. Optional text: <=4096 UTF-8 bytes, <=256 graphemes, <=16 scalars each.\r\n"
            "Exit: 0 valid; 1 invalid input/configuration/IO; 2 missing text coverage.\r\n"));
        goto done;
    }
    for (int i = 1; status == GTY_OK && i < argc; ++i) {
        if (wcscmp(argv[i],L"--config") == 0 && path.bytes.data == NULL && i+1 < argc) status = check_argument(allocator,argv[++i],GTY_CONFIG_MAX_PATH_BYTES,&path);
        else if (wcscmp(argv[i],L"--dpi") == 0 && dpi == 0u && i+1 < argc) { if (!check_number(argv[++i],&dpi)) status = GTY_INVALID_ARGUMENT; }
        else if (wcscmp(argv[i],L"--text") == 0 && text.bytes.data == NULL && i+1 < argc) status = check_argument(allocator,argv[++i],CHECK_TEXT_BYTES,&text);
        else status = GTY_INVALID_ARGUMENT;
    }
    if (status == GTY_OK && (path.bytes.data == NULL || dpi == 0u)) status = GTY_INVALID_ARGUMENT;
    if (status != GTY_OK) goto done;
    phase = "coverage input";
    if (text.bytes.data != NULL) status = check_text(text.bytes,clusters,&cluster_count);
    if (status != GTY_OK) goto done;
    phase = "configuration";
    status = gty_config_load(allocator,allocator,path.bytes,1,gty_app_config_reader,&allocator,&config,&source,&diagnostic);
    if (status != GTY_OK) goto done;
    if (config.app.theme_light.len != 0u) {
        bool dark;
        phase = "system theme";
        status = gty_system_theme_query(&dark);
        if (status == GTY_OK) status = gty_config_source_theme(source,dark,&config.colors,&config.palette);
        if (status != GTY_OK) goto done;
    }
    phase = "resource limits"; status = gty_config_check_limits(&config,&field);
    if (status != GTY_OK) goto done;
    phase="hint commands";status=gty_app_hint_rules_admit(allocator,source,&field);
    if(status!=GTY_OK) goto done;
    phase = "keybindings"; field = vstr_from_cstr("app.keybinds");
    if (!vstr_empty(config.app.keybinds)) {
        status = gty_app_owned_path(allocator,config.app.keybinds,vstr_from_cstr(gty_config_keybinds_origin(source)),&keys_path);
        if (status == GTY_OK) status = gty_win32_read_file(allocator,keys_path.bytes.data,GTY_INPUT_MAX_KEY_SOURCE_BYTES,&keys_text);
        gty_keybind_table keys;
        if (status == GTY_OK) status = gty_input_parse_keys(keys_text.bytes,&keys);
        if (status != GTY_OK) goto done;
    }
    phase = "font assets"; field = vstr_from_cstr("font"); status = gty_app_font_prepare(allocator,&config,source,dpi,&assets);
    if (status != GTY_OK) goto done;
    phase = "font construction"; status = gty_app_font_create(&assets.request,&font);
    if (status != GTY_OK) goto done;
    phase = "coverage";
    for (size_t i = 0u; i < cluster_count; ++i) {
        gty_grapheme_view view = {clusters[i].scalars,clusters[i].length};
        status = gty_font_resolve_grapheme(font,view,&clusters[i].slot);
        if (status != GTY_OK) goto done;
        if (clusters[i].slot == SIZE_MAX) ++missing;
    }
    phase = "output"; status = check_output_open(&output);
    if (status == GTY_OK) status = check_report(&output,&config,source,&assets,font,dpi);
    char short_line[128];
    for (size_t i=0u;status==GTY_OK && i<cluster_count;++i) {
        for (size_t j=0u;status==GTY_OK && j<clusters[i].length;++j) {
            int written=fmt(short_line,sizeof(short_line),"U+{:04X}{}",clusters[i].scalars[j],j+1u==clusters[i].length?"":" ");
            status=check_short(&output,short_line,written,sizeof(short_line));
        }
        if (status==GTY_OK && clusters[i].slot==SIZE_MAX) status=check_emit(&output,vstr_from_cstr(" -> MISSING\r\n"));
        else if (status==GTY_OK) {
            int written=fmt(short_line,sizeof(short_line)," -> font[{}]\r\n",clusters[i].slot);
            status=check_short(&output,short_line,written,sizeof(short_line));
        }
    }
    if (status==GTY_OK && text.bytes.data!=NULL) {
        int written=fmt(short_line,sizeof(short_line),"Coverage: {}/{} graphemes (nominal font selection)\r\n",cluster_count-missing,cluster_count);
        status=check_short(&output,short_line,written,sizeof(short_line));
    }
done:
    if (status != GTY_OK) {
        vstr token = diagnostic.token.data != NULL ? diagnostic.token : field;
        const char *location = diagnostic.path.data != NULL ? diagnostic.path.data : path.bytes.data != NULL ? path.bytes.data : "<arguments>";
        SALTS_LOG_ERRORF(log,"cleartty-config","{}: {} (file={}, line={}, field={}). Use --help for usage.",
            phase,gty_status_string(status),location,diagnostic.line,token);
    }
    gty_font_destroy(font); gty_app_font_assets_destroy(&assets);
    gty_config_source_destroy(source); gty_config_diagnostic_destroy(&diagnostic);
    gty_owned_bytes_destroy(&path); gty_owned_bytes_destroy(&text); gty_owned_bytes_destroy(&keys_path); gty_win32_file_destroy(&keys_text); tlog_destroy(log);
    return status != GTY_OK ? 1 : missing != 0u ? 2 : 0;
}
