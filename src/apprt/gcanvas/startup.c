#include "startup.h"
#include "../font_config.h"
#include "../../platform/config_file_internal.h"
#include "../../platform/config_path_internal.h"
#include "terminal_font.h"
#ifdef _WIN32
#include <cleartty/system_theme.h>
#endif

struct canvas_startup {
    cleartty_font *font;
    cleartty_owned_bytes command;
    cleartty_owned_bytes directory;
    cleartty_owned_bytes keybinds_path;
    cleartty_owned_bytes config_path;
    canvas_theme theme;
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

const char *canvas_startup_open_font(const cleartty_config *config,
    const cleartty_config_source *source, cleartty_font **out) {
    const cleartty_status status = open_font(cleartty_heap_allocator(), config, source, out, NULL);
    if (status == CLEARTTY_CAPACITY_EXCEEDED)
        return "Font capacity exceeded. Try a smaller size or a different fallback font.";
    if (status == CLEARTTY_INVALID_DATA)
        return "Cannot load these fonts. Check the selected faces, weight and size.";
    if (status == CLEARTTY_IO_ERROR) return "Could not read the font file. Check its path and permissions.";
    return status == CLEARTTY_OK ? NULL : cleartty_status_string(status);
}

bool canvas_system_theme(bool *out_dark) {
#ifdef _WIN32
    return cleartty_system_theme_query(out_dark) == CLEARTTY_OK;
#else
    (void)out_dark;
    return false;
#endif
}

static cleartty_terminal_colors theme_colors(const cleartty_config *config,
    const cleartty_config_source *source, bool dark) {
    cleartty_colors_config colors = config->colors;
    cleartty_palette_config palette = config->palette;
    if (config->app.theme_light.len)
        (void)cleartty_config_source_theme(source, dark, &colors, &palette);
    return (cleartty_terminal_colors){
        .foreground = colors.foreground, .background = colors.background,
        .selection_foreground = colors.selection_foreground, .selection_background = colors.selection_background,
        .cursor = colors.cursor, .cursor_text = colors.cursor_text, .palette = palette};
}

void canvas_startup_theme(const cleartty_config *config, const cleartty_config_source *source, canvas_theme *out) {
    out->follows_system = config->app.theme_light.len != 0;
    out->dark = theme_colors(config, source, true);
    out->light = out->follows_system ? theme_colors(config, source, false) : out->dark;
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
        canvas_startup_theme(&config, source, &startup->theme);
        bool dark = true;
        if (startup->theme.follows_system) (void)canvas_system_theme(&dark);
        *settings = (canvas_settings){
            .font_pixels = font_pixels,
            .launch = {.command_line = startup->command.bytes.data, .directory = startup->directory.bytes.data,
                .colors = canvas_theme_colors(&startup->theme, dark),
                .configured_scrollback = true, .scrollback_lines = (uint32_t)config.surface.scrollback_lines},
            .resize_wait_ms = config.surface.resize_wait_ms,
            .tab_limit = config.limits.tabs_max ? (uint32_t)config.limits.tabs_max : CANVAS_DEFAULT_TAB_LIMIT,
            .tabs_at_bottom = vstr_ieq(config.window.tab_bar_position, vstr_from_cstr("bottom")),
            .inherit_directory = config.app.inherit_directory,
            .pane_limit = config.limits.panes_per_tab_max ? (uint32_t)config.limits.panes_per_tab_max : CLEARTTY_SPLIT_MAX_PANES,
            .keybinds_path = startup->keybinds_path.bytes.data,
            .configured_font = startup->font, .config_path = startup->config_path.bytes.data,
            .mtsdf = config.font.mtsdf,
            .window_limit = config.limits.windows_max ? config.limits.windows_max : CANVAS_DEFAULT_WINDOW_LIMIT,
            .theme = &startup->theme};
        *out = startup;
    } else canvas_startup_close(startup);
    cleartty_config_source_destroy(source);
    return error;
}
