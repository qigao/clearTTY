#include "startup.h"
#include "../font_config.h"
#include "../../platform/config_file_internal.h"
#include "../../platform/config_path_internal.h"
#include "terminal_font.h"

struct canvas_startup {
    gty_font *font;
    gty_owned_bytes command;
    gty_owned_bytes directory;
    gty_owned_bytes keybinds_path;
    gty_owned_bytes config_path;
    gty_terminal_colors colors;
};

void canvas_startup_close(canvas_startup *startup) {
    if (startup == NULL) return;
    gty_font_destroy(startup->font);
    gty_owned_bytes_destroy(&startup->command);
    gty_owned_bytes_destroy(&startup->directory);
    gty_owned_bytes_destroy(&startup->keybinds_path);
    gty_owned_bytes_destroy(&startup->config_path);
    const stl_allocator allocator = gty_heap_allocator();
    allocator.deallocate(allocator.context, startup, sizeof(*startup));
}

static const gty_profile_config *default_profile(const gty_config_source *source, vstr name) {
    if (name.len == 0) return NULL;
    for (size_t i = 0; i < gty_config_profile_count(source); ++i) {
        const gty_profile_config *profile = NULL;
        if (gty_config_profile_at(source, i, &profile) == GTY_OK && vstr_ieq(name, profile->id))
            return profile;
    }
    return NULL;
}

static gty_status open_font(stl_allocator allocator, const gty_config *config,
    const gty_config_source *source, gty_font **out) {
    gty_app_font_assets assets = {0};
    const uint32_t logical_dpi = 96;
    gty_status status = gty_app_font_prepare(allocator, config, source, logical_dpi, &assets);
    if (status == GTY_OK) {
        gty_app_font_request *request = &assets.request;
        request->options.max_columns = GTY_CANVAS_MAX_COLS;
        if (config->font.bold_file.len || config->font.italic_file.len || config->font.bold_italic_file.len) {
            status = gty_app_font_create(request, out);
        } else {
            status = gty_font_create_chain(allocator, request->sources, request->source_count,
                &request->options, request->icon_height_scale, &request->axes, request->weight, out);
        }
    }
    gty_app_font_assets_destroy(&assets);
    return status;
}

const char *canvas_startup_check_font(const gty_config *config, const gty_config_source *source) {
    gty_font *font = NULL;
    const gty_status status = open_font(gty_heap_allocator(), config, source, &font);
    gty_font_destroy(font);
    return status == GTY_OK ? NULL : gty_status_string(status);
}

const char *canvas_startup_load(const char *path, canvas_settings *settings,
    canvas_startup **out) {
    stl_allocator allocator = gty_heap_allocator();
    gty_config config;
    gty_config_source *source = NULL;
    gty_config_diagnostic diagnostic = {0};
    gty_status status = gty_config_load(allocator, allocator, vstr_from_cstr(path), 1,
        gty_native_config_read, &allocator, &config, &source, &diagnostic);
    gty_config_diagnostic_destroy(&diagnostic);
    if (status != GTY_OK) return gty_status_string(status);

    const gty_profile_config *profile = default_profile(source, config.app.default_profile);
    const vstr command = profile != NULL ? profile->command : config.app.command;
    const char *error = NULL;
    canvas_startup *startup = NULL;
    if (config.font.file.len == 0 && config.font.family.len == 0) error = "Set [font] file or family";
    else if (command.len == 0) error = "Set [app] command or default_profile";
    else if (config.limits.tabs_max >= UINT32_MAX) error = "[limits] tabs_max exceeds the desktop tab limit";
    else {
        void *storage = NULL;
        size_t bytes = 0;
        status = gty_array_allocate(allocator, 1, sizeof(*startup), &storage, &bytes);
        startup = storage;
        if (status == GTY_OK) status = gty_owned_bytes_copy(allocator, command, GTY_CONFIG_MAX_LINE_BYTES,
            &startup->command);
        if (status == GTY_OK && profile != NULL) status = gty_config_owned_path(allocator,
            profile->directory, vstr_from_cstr(profile->directory_origin), &startup->directory);
        if (status == GTY_OK && config.app.keybinds.len != 0) status = gty_config_owned_path(allocator,
            config.app.keybinds, vstr_from_cstr(gty_config_keybinds_origin(source)), &startup->keybinds_path);
        const gty_config_file *root = NULL;
        if (status == GTY_OK) status = gty_config_source_file_at(source, 0, &root);
        if (status == GTY_OK) status = gty_owned_bytes_copy(allocator, root->path, GTY_CONFIG_MAX_PATH_BYTES,
            &startup->config_path);
        if (status != GTY_OK) error = gty_status_string(status);
        else {
            status = open_font(allocator, &config, source, &startup->font);
            if (status != GTY_OK) error = gty_status_string(status);
        }
    }
    if (error == NULL) {
        startup->colors = (gty_terminal_colors){
            .foreground = config.colors.foreground,
            .background = config.colors.background,
            .selection_foreground = config.colors.selection_foreground,
            .selection_background = config.colors.selection_background,
            .cursor = config.colors.cursor,
            .cursor_text = config.colors.cursor_text,
            .palette = config.palette};
        *settings = (canvas_settings){
            .launch = {.command_line = startup->command.bytes.data, .directory = startup->directory.bytes.data,
                .colors = &startup->colors},
            .tab_limit = config.limits.tabs_max ? (uint32_t)config.limits.tabs_max : GTY_CANVAS_DEFAULT_TAB_LIMIT,
            .tabs_at_bottom = vstr_ieq(config.window.tab_bar_position, vstr_from_cstr("bottom")),
            .pane_limit = config.limits.panes_per_tab_max ? (uint32_t)config.limits.panes_per_tab_max : GTY_SPLIT_MAX_PANES,
            .keybinds_path = startup->keybinds_path.bytes.data,
            .configured_font = startup->font, .config_path = startup->config_path.bytes.data};
        *out = startup;
    } else canvas_startup_close(startup);
    gty_config_source_destroy(source);
    return error;
}
