#include "startup.h"
#include "../font_config.h"
#include "../../platform/config_file_internal.h"
#include "../../platform/config_path_internal.h"
#include "terminal_font.h"

struct canvas_startup {
    cleartty_font *font;
    cleartty_owned_bytes command;
    cleartty_owned_bytes directory;
    cleartty_owned_bytes keybinds_path;
    cleartty_owned_bytes config_path;
    cleartty_terminal_colors colors;
};

void canvas_startup_close(canvas_startup *startup) {
    if (startup == NULL) return;
    cleartty_font_destroy(startup->font);
    cleartty_owned_bytes_destroy(&startup->command);
    cleartty_owned_bytes_destroy(&startup->directory);
    cleartty_owned_bytes_destroy(&startup->keybinds_path);
    cleartty_owned_bytes_destroy(&startup->config_path);
    const stl_allocator allocator = cleartty_heap_allocator();
    allocator.deallocate(allocator.context, startup, sizeof(*startup));
}

static const cleartty_profile_config *default_profile(const cleartty_config_source *source, vstr name) {
    if (name.len == 0) return NULL;
    for (size_t i = 0; i < cleartty_config_profile_count(source); ++i) {
        const cleartty_profile_config *profile = NULL;
        if (cleartty_config_profile_at(source, i, &profile) == CLEARTTY_OK && vstr_ieq(name, profile->id))
            return profile;
    }
    return NULL;
}

static cleartty_status open_font(stl_allocator allocator, const cleartty_config *config,
    const cleartty_config_source *source, cleartty_font **out, int *font_pixels) {
    app_font_assets assets = {0};
    const uint32_t logical_dpi = 96;
    cleartty_status status = app_font_prepare(allocator, config, source, logical_dpi, &assets);
    if (status == CLEARTTY_OK) {
        app_font_request *request = &assets.request;
        request->options.max_columns = CANVAS_MAX_COLS;
        if (config->font.bold_file.len || config->font.italic_file.len || config->font.bold_italic_file.len) {
            status = app_font_create(request, out);
        } else {
            status = cleartty_font_create_chain(allocator, request->sources, request->source_count,
                &request->options, request->icon_height_scale, &request->axes, request->weight, out);
        }
        if (status == CLEARTTY_OK && font_pixels != NULL)
            *font_pixels = (int)request->options.pixel_height;
    }
    app_font_assets_destroy(&assets);
    return status;
}

const char *canvas_startup_check_font(const cleartty_config *config, const cleartty_config_source *source) {
    cleartty_font *font = NULL;
    const cleartty_status status = open_font(cleartty_heap_allocator(), config, source, &font, NULL);
    cleartty_font_destroy(font);
    return status == CLEARTTY_OK ? NULL : cleartty_status_string(status);
}

const char *canvas_startup_load(const char *path, canvas_settings *settings,
    canvas_startup **out) {
    stl_allocator allocator = cleartty_heap_allocator();
    cleartty_config config;
    cleartty_config_source *source = NULL;
    cleartty_config_diagnostic diagnostic = {0};
    cleartty_status status = cleartty_config_load(allocator, allocator, vstr_from_cstr(path), 1,
        native_config_read, &allocator, &config, &source, &diagnostic);
    cleartty_config_diagnostic_destroy(&diagnostic);
    if (status != CLEARTTY_OK) return cleartty_status_string(status);

    const cleartty_profile_config *profile = default_profile(source, config.app.default_profile);
    const vstr command = profile != NULL ? profile->command : config.app.command;
    const char *error = NULL;
    canvas_startup *startup = NULL;
    int font_pixels = 0;
    if (config.font.file.len == 0 && config.font.family.len == 0) error = "Set [font] file or family";
    else if (command.len == 0) error = "Set [app] command or default_profile";
    else if (config.limits.tabs_max >= UINT32_MAX) error = "[limits] tabs_max exceeds the desktop tab limit";
    else {
        void *storage = NULL;
        size_t bytes = 0;
        status = array_allocate(allocator, 1, sizeof(*startup), &storage, &bytes);
        startup = storage;
        if (status == CLEARTTY_OK) status = cleartty_owned_bytes_copy(allocator, command, CLEARTTY_CONFIG_MAX_LINE_BYTES,
            &startup->command);
        if (status == CLEARTTY_OK && profile != NULL) status = config_owned_path(allocator,
            profile->directory, vstr_from_cstr(profile->directory_origin), &startup->directory);
        if (status == CLEARTTY_OK && config.app.keybinds.len != 0) status = config_owned_path(allocator,
            config.app.keybinds, vstr_from_cstr(cleartty_config_keybinds_origin(source)), &startup->keybinds_path);
        const cleartty_config_file *root = NULL;
        if (status == CLEARTTY_OK) status = cleartty_config_source_file_at(source, 0, &root);
        if (status == CLEARTTY_OK) status = cleartty_owned_bytes_copy(allocator, root->path, CLEARTTY_CONFIG_MAX_PATH_BYTES,
            &startup->config_path);
        if (status != CLEARTTY_OK) error = cleartty_status_string(status);
        else {
            status = open_font(allocator, &config, source, &startup->font, &font_pixels);
            if (status != CLEARTTY_OK) error = cleartty_status_string(status);
        }
    }
    if (error == NULL) {
        startup->colors = (cleartty_terminal_colors){
            .foreground = config.colors.foreground,
            .background = config.colors.background,
            .selection_foreground = config.colors.selection_foreground,
            .selection_background = config.colors.selection_background,
            .cursor = config.colors.cursor,
            .cursor_text = config.colors.cursor_text,
            .palette = config.palette};
        *settings = (canvas_settings){
            .font_pixels = font_pixels,
            .launch = {.command_line = startup->command.bytes.data, .directory = startup->directory.bytes.data,
                .colors = &startup->colors},
            .tab_limit = config.limits.tabs_max ? (uint32_t)config.limits.tabs_max : CANVAS_DEFAULT_TAB_LIMIT,
            .tabs_at_bottom = vstr_ieq(config.window.tab_bar_position, vstr_from_cstr("bottom")),
            .pane_limit = config.limits.panes_per_tab_max ? (uint32_t)config.limits.panes_per_tab_max : CLEARTTY_SPLIT_MAX_PANES,
            .keybinds_path = startup->keybinds_path.bytes.data,
            .configured_font = startup->font, .config_path = startup->config_path.bytes.data,
            .mtsdf = config.font.mtsdf};
        *out = startup;
    } else canvas_startup_close(startup);
    cleartty_config_source_destroy(source);
    return error;
}
