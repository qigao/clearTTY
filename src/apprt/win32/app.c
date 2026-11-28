#include <cleartty/config.h>
#include <cleartty/config_source.h>
#include <cleartty/quick_terminal.h>
#include <cleartty/hint_command.h>
#include <cleartty/file_watch.h>
#include <cleartty/system_theme.h>
#include <cleartty/font.h>
#include <cleartty/font_language.h>
#include <cleartty/font_discovery.h>
#include <cleartty/gl_renderer.h>
#include <cleartty/input.h>
#include "../../platform/win32/drop_win32.h"
#include <cleartty/vi_input.h>
#include <cleartty/palette.h>
#include <cleartty/render_thread.h>
#include <cleartty/termio.h>
#include <cleartty/split_layout.h>
#include <cleartty/tab_topology.h>
#include <cleartty/window_tabs.h>
#include <cleartty/window.h>
#include <cleartty/window_reaper.h>
#include <cleartty/process.h>
#include <cleartty/bootstrap.h>
#include <cleartty/window_registry.h>
#include <cleartty/tab_registry.h>
#include <cleartty/hyperlink.h>
#include <cleartty/workspace.h>
#include <cleartty/workspace_capture.h>
#include <cleartty/workspace_restore.h>
#include <cleartty/workspace_save.h>
#include <cleartty/transcript.h>
#include <file/fs.h>
#include <core/vstr.h>
#include <core/fmt.h>
#include <cstl/vec_alloc.h>
#include <atomic/atomic.h>

#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <imm.h>
#include <commdlg.h>
#include <commctrl.h>
#include <dlgs.h>
#include <stdlib.h>
#include <limits.h>
#include <wchar.h>
#include <string.h>
#include "resource.h"
#include "hyperlink_open.h"
#include "app_components.h"
#include "settings.h"
#include "keyboard_win32.h"
#include "text_scratch_win32.h"
#include "clipboard_win32.h"
#include "../../platform/win32/file_win32.h"
#include "../../platform/win32/backdrop_win32.h"
#include "../../platform/win32/hotkeys_win32.h"
#include "../../platform/win32/progress_win32.h"
#include "../../platform/win32/notification_win32.h"
#include "../../common/owned_bytes_internal.h"

enum { GTY_APP_MAX_CONFIG_REASON_BYTES = 128,
       GTY_APP_MAX_TAB_NAME_UNITS = 32, GTY_APP_MAX_TAB_NAME_BYTES = 128 };
enum { GTY_APP_TAB_STRIP_DIP = 32, GTY_APP_TAB_ITEM_HEIGHT_DIP = 28,
       GTY_APP_TAB_WIDTH_DIP = 196, GTY_APP_TAB_CLOSE_DIP = 24, GTY_APP_TAB_PADDING_DIP = 4 };
typedef enum gty_tab_drop_kind { GTY_TAB_DROP_CANCEL, GTY_TAB_DROP_REORDER, GTY_TAB_DROP_MERGE, GTY_TAB_DROP_DETACH } gty_tab_drop_kind;
typedef struct gty_tab_drop_target { gty_tab_drop_kind kind; gty_window_token window; size_t position; } gty_tab_drop_target;
_Static_assert(sizeof(wchar_t) == sizeof(uint16_t), "Win32 UTF-16 units");
_Static_assert(sizeof(char[GTY_SPLIT_MAX_PANES]) == sizeof(char[GTY_RENDER_MAX_PANES]),
    "GUI and worker pane limits agree");

typedef struct gty_app_launch {
    gty_owned_bytes id, command, directory, title;
} gty_app_launch;
typedef struct gty_app_tab {
    gty_tab_registration *identity; /* Sole committed record owns it; candidates borrow. */
    gty_session *owners[GTY_SPLIT_MAX_PANES];
    gty_tab_topology topology;
    gty_owned_bytes name; /* Sole GUI tab owner; temporary candidate copies only borrow. */
    uint32_t id;
    uint64_t title_generation;
    bool title_valid;
    gty_app_launch launch; /* Owned immutable launch snapshot, independent of reload. */
} gty_app_tab;

typedef struct gty_app_tab_set {
    gty_window_tabs model;
    vec_alloc_t *storage; /* Owns backing bytes only, never borrowed payloads. */
    gty_app_tab *items;
    size_t capacity;
} gty_app_tab_set;

typedef struct gty_app_process gty_app_process;
SALTS_ATOMIC_TYPE(gty_app_cpu_counter, uint64_t);
typedef struct gty_app {
    HINSTANCE instance;
    gty_app_process *process;
    int show;
    gty_app_services services; /* Borrowed process factories, valid through surface close. */
    HWND window;
    gty_win32_progress taskbar_progress;
    gty_config config;
    gty_font *font;
    gty_gl_renderer *renderer;
    gty_termio *termio;
    gty_render_thread *render_thread;
    gty_count_lease render_charge;
    gty_owned_bytes command;
    gty_owned_bytes config_path;
    gty_config_source *config_source; /* Owns all views in the committed config. */
    gty_file_watch *config_watch, *watch_candidate;
    gty_config_watch_state watch_state;
    bool watch_initial_change, config_reloading, config_from_snapshot;
    bool system_dark, system_theme_pending;
    bool native_decorations, applying_appearance, native_sizing, native_menu_loop, backdrop_pending;
    gty_win32_backdrop native_backdrop;
    UINT appearance_dpi;
    RECT appearance_dpi_rect;
    gty_config_diagnostic config_error;
    gty_owned_bytes keybind_path;
    gty_owned_bytes startup_profile;
    bool command_explicit, keybinds_explicit;
    gty_input input;
    bool drop_active;
    gty_session_token drop_target;
    gty_status drop_status;
    gty_win32_keyboard keyboard;
    gty_session_token keyboard_session;
    int wheel_remainder;
    gty_window_state lifecycle;
    gty_window_token registry_token;
    gty_window_reaper reaper;
    bool applying_dpi;
    bool selection_capture;
    /* Consumed secondary strokes stay consumed through physical key-up.
     * Win32 virtual-key domain, GUI owner only; no persisted key state. */
    uint32_t prefix_held_keys[8];
    LPARAM selection_pointer; /* Last captured client point; GUI owner only. */
    bool selection_line_armed;
    DWORD selection_click_time;
    POINT selection_click_point;
    WPARAM selection_click_mods;
    bool link_capture, link_release, link_hand;
    gty_link_uri link_uri;
    uint32_t link_row, link_col;
    uint64_t link_generation;
    gty_session_token link_source; /* Identity only; resolve each delayed preview read. */
    HWND link_tooltip;
    TOOLINFOW link_tool;
    wchar_t link_tip_text[GTY_LINK_MAX_BYTES + 1];
    POINT link_tip_point;
    bool mouse_capture, mouse_motion_valid;
    bool divider_capture, divider_applying;
    uint8_t divider_node;
    uint32_t divider_tab_id;
    gty_action_modal_gate divider_gate;
    int mouse_wheel_remainder[2]; /* Vertical and horizontal partial notches. */
    uint32_t mouse_row, mouse_col;
    uint64_t title_generation;
    HWND find_dialog;
    FINDREPLACEW find;
    wchar_t find_text[GTY_SEARCH_MAX_CODEPOINTS * 2 + 1]; /* Borrowed by modeless OS dialog. */
    UINT find_message;
    gty_session_find_state search; /* Window-owned Control query/restart state. */
    gty_vi_input vi; /* Ephemeral command prefix only; Screen owns active mode. */
    uint32_t vi_held_keys[8]; /* Consumed strokes survive Session/mode changes. */
    bool vi_transition; /* Reentrant text fence during native context cancellation. */
    HWND links_dialog;
    gty_session_link_list links; /* Snapshot owner/source borrow end before Session retirement. */
    const gty_hint_rule *hint_rule; /* Owning config source survives transient dialog. */
    gty_session_regex_list hint_regex;
    gty_hint_port hint_port;
    bool hint_loading;
    gty_status hint_status;
    gty_action_modal_gate links_gate;
    gty_status links_start_status;
    HWND palette_dialog;
    WNDPROC palette_edit_proc;
    gty_palette_result palette_result;
    gty_action_modal_gate palette_gate;
    uint64_t palette_available;
    gty_status palette_start_status;
    bool palette_composing;
    HWND tab_control;
    HWND rename_dialog;
    gty_tab_token rename_tab;
    gty_status rename_start_status;
    gty_action_modal_gate rename_gate;
    HWND profile_dialog;
    gty_action_modal_gate profile_gate;
    gty_status profile_start_status;
    uint32_t tab_drag_id; /* Stable ID only; zero means no pending tab gesture. */
    POINT tab_drag_origin;
    SIZE tab_drag_threshold;
    bool tab_dragging;
    gty_tab_drop_kind tab_drag_drop;
    gty_window_token tab_drag_target;
    bool tab_drop_mark, tab_transfer_active;
    size_t tab_drop_before;
    uint32_t tab_close_id, tab_close_hot; /* Local identities, never movable record pointers. */
    gty_app_tab_set tab_set;
    gty_render_layout render_layout; /* GUI copy committed at worker ACK. */
    uint32_t rows, cols; /* Live geometry; config remains the last immutable generation. */
} gty_app;

typedef enum gty_app_quick_result {
    GTY_APP_QUICK_NONE, GTY_APP_QUICK_HIDDEN, GTY_APP_QUICK_ACTIVE, GTY_APP_QUICK_INACTIVE
} gty_app_quick_result;
typedef enum gty_app_notification_result {
    GTY_APP_NOTIFICATION_NONE,GTY_APP_NOTIFICATION_ACTIVE,
    GTY_APP_NOTIFICATION_INACTIVE,GTY_APP_NOTIFICATION_CANCELED
} gty_app_notification_result;
struct gty_app_process {
    gty_app *initial;
    gty_window_registry *windows;
    size_t window_capacity;
    uint32_t panes_per_tab_max;
    gty_app_cpu_counter cpu_usage;
    gty_app_cpu_counter language_usage; /* Concurrent process-language subset. */
    gty_font_language_owner language_owner; /* Stable through all HB users and joins. */
    gty_gpu_budget gpu_budget;
    stl_allocator cpu_upstream;
    bool cpu_active; /* Runtime admission, through final worker join. */
    bool memory_open; /* Stable before bootstrap through final report cleanup. */
    uint64_t retained_bytes; /* GUI-retained heap and native subset of cpu_usage. */
    gty_win32_clipboard native_clipboard; /* Shared GUI transaction through final process exit. */
    gty_count_budget sessions;
    gty_session_registry *session_registry;
    gty_count_reservation restore_sessions;
    gty_count_budget tabs;
    gty_tab_registry *tab_registry;
    gty_count_reservation restore_tabs;
    gty_count_budget threads;
    gty_count_lease gui_charge;
    gty_count_reservation startup_threads;
    gty_app_components *components;
    gty_app_services services;
    ATOM window_class;
    gty_process_state control;
    bool migrating;
    const gty_workspace *restore; /* Startup-only borrow through process_open. */
    gty_owned_bytes restore_path; /* Process-owned option; survives initial window closure. */
    bool restoring;
    gty_owned_bytes checkpoint_path; /* Last successful save; shared by all GUI windows. */
    gty_win32_checkpoint_result checkpoint_result;
    gty_action_modal_gate checkpoint_gate;
    gty_win32_hotkeys hotkeys;
    gty_win32_hotkey quick_keys[GTY_QUICK_KEY_COUNT];
    gty_window_token quick_target, quick_pending_target;
    bool quick_pending, quick_visible, quick_executing, quick_start_failed;
    gty_app_quick_result quick_result;
    gty_win32_notification notification;
    gty_session_token notification_source,notification_activation;
    uint64_t notification_cursor;
    bool notification_click,notification_end,notification_polling,notification_activating;
    gty_app_notification_result notification_result;
};
_Static_assert((unsigned)GTY_QUICK_KEY_COUNT == (unsigned)GTY_WIN32_HOTKEY_COUNT,"Quick/native key slots agree");
#include "app_window_frame.h"
static gty_process_backend gty_app_process_bind(gty_app_process *process);
static const gty_keybind gty_app_default_bindings[] = {
    {VK_SPACE, GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_TOGGLE_VI},
    {'C', GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_COPY},
    {'V', GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_PASTE},
    {'R', GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_RELOAD_CONFIG},
    {'S', GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_SAVE_SESSION},
    {'S', GTY_MOD_CONTROL | GTY_MOD_SHIFT | GTY_MOD_ALT, GTY_ACTION_SAVE_SESSION_AS},
    {'F', GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_SEARCH},
    {'P', GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_COMMAND_PALETTE},
    {'T', GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_NEW_TAB},
    {'N', GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_NEW_TAB_PROFILE},
    {'T', GTY_MOD_CONTROL | GTY_MOD_SHIFT | GTY_MOD_ALT, GTY_ACTION_DETACH_TAB},
    {'P', GTY_MOD_CONTROL | GTY_MOD_SHIFT | GTY_MOD_ALT, GTY_ACTION_DETACH_PANE},
    {'W', GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_CLOSE_TAB},
    {VK_TAB, GTY_MOD_CONTROL, GTY_ACTION_NEXT_TAB},
    {VK_TAB, GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_PREVIOUS_TAB},
    {'D', GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_SPLIT_VERTICAL},
    {'E', GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_SPLIT_HORIZONTAL},
    {'Q', GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_CLOSE_PANE},
    {VK_NEXT, GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_NEXT_PANE},
    {VK_PRIOR, GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_PREVIOUS_PANE},
    {VK_LEFT, GTY_MOD_CONTROL | GTY_MOD_ALT, GTY_ACTION_RESIZE_PANE_LEFT},
    {VK_RIGHT, GTY_MOD_CONTROL | GTY_MOD_ALT, GTY_ACTION_RESIZE_PANE_RIGHT},
    {VK_UP, GTY_MOD_CONTROL | GTY_MOD_ALT, GTY_ACTION_RESIZE_PANE_UP},
    {VK_DOWN, GTY_MOD_CONTROL | GTY_MOD_ALT, GTY_ACTION_RESIZE_PANE_DOWN},
    {'0', GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_EQUALIZE_PANES},
    {'L', GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_LINKS},
    {'Z', GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_TOGGLE_PANE_ZOOM},
    {VK_LEFT, GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_MOVE_TAB_LEFT},
    {VK_RIGHT, GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_MOVE_TAB_RIGHT},
    {VK_F2, GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_RENAME_TAB},
    {VK_UP, GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_SCROLL_LINE_UP},
    {VK_DOWN, GTY_MOD_CONTROL | GTY_MOD_SHIFT, GTY_ACTION_SCROLL_LINE_DOWN}
};

static gty_status gty_app_detach(void *context,bool pane);
static gty_status gty_app_detach_at(gty_app *source,bool pane,const POINT *drop);
static gty_status gty_app_merge_tab(gty_app *source,uint32_t local_id,gty_app *destination,size_t before);
static gty_status gty_app_tab_drop(gty_app *source,uint32_t local_id,POINT point,const gty_tab_drop_target *target);
static gty_status gty_app_setup_input(gty_app *app,const gty_keybind_table *keys);
static gty_status gty_app_snapshot_path(stl_allocator allocator,vstr value,gty_owned_bytes *out);
static gty_status gty_app_prepare_surface(gty_app *app,UINT dpi,const RECT *placement);
static gty_status gty_app_profiles(void *context);
static gty_status gty_app_save_session(void *context, bool choose_path);
static gty_status gty_app_new_tab_launch(gty_app *app, gty_app_launch *launch);
static void gty_app_launch_destroy(gty_app_launch *launch) {
    gty_owned_bytes_destroy(&launch->id); gty_owned_bytes_destroy(&launch->command);
    gty_owned_bytes_destroy(&launch->directory); gty_owned_bytes_destroy(&launch->title);
    *launch = (gty_app_launch){0};
}
static bool gty_app_launch_empty(const gty_app_launch *launch) {
    return gty_owned_bytes_empty(&launch->id) && gty_owned_bytes_empty(&launch->command) &&
        gty_owned_bytes_empty(&launch->directory) && gty_owned_bytes_empty(&launch->title);
}
static gty_status gty_app_launch_copy(stl_allocator allocator,const gty_app_launch *source,gty_app_launch *out) {
    if (!gty_allocator_valid(allocator) || source==NULL || out==NULL) return GTY_INVALID_ARGUMENT;
    if (!gty_app_launch_empty(out) || source->command.bytes.len==0u) return GTY_INVALID_STATE;
    gty_app_launch copy = {0};
    const gty_owned_bytes values[] = {source->id,source->command,source->directory,source->title};
    gty_owned_bytes *destinations[] = {&copy.id,&copy.command,&copy.directory,&copy.title};
    const size_t limits[]={GTY_PROFILE_MAX_ID_BYTES,INT_MAX,GTY_CONFIG_MAX_PATH_BYTES,GTY_PROFILE_MAX_TITLE_BYTES};
    for (size_t i=0u;i<sizeof(values)/sizeof(*values);++i) if (values[i].bytes.data!=NULL) {
        gty_status status=gty_owned_bytes_copy(allocator,values[i].bytes,limits[i],destinations[i]);
        if (status!=GTY_OK) { gty_app_launch_destroy(&copy); return status; }
    }
    *out=copy; return GTY_OK;
}
static size_t gty_app_surface_capacity(const gty_app_process *process) {
    return process->windows != NULL ? gty_window_registry_capacity(process->windows) : 0u;
}
static gty_app *gty_app_surface_at(const gty_app_process *process, size_t index) {
    if (process->windows == NULL) return NULL; /* No registry before admission/after finish. */
    gty_window_binding binding;
    if (gty_window_registry_inspect(process->windows, index, &binding) != GTY_OK) abort();
    return binding.owner;
}
static bool gty_app_has_surface_room(const gty_app_process *process) {
    return process->windows != NULL &&
        gty_window_registry_used(process->windows) < gty_window_registry_capacity(process->windows);
}
static bool gty_app_any_surface(const gty_app_process *process) {
    for (size_t i = 0u; i < gty_app_surface_capacity(process); ++i) {
        gty_app *app = gty_app_surface_at(process, i);
        if (app != NULL && (app->window != NULL || app->lifecycle.opening)) return true;
    }
    return false;
}
static uint64_t gty_app_cpu_bytes(const gty_app_process *process) {
    if (!process->memory_open) return 0u;
    uint64_t bytes;
    if (gty_app_cpu_counter_load(&process->cpu_usage, memory_order_relaxed, &bytes) != SALTS_OK) abort();
    return bytes;
}
static bool gty_app_cpu_charge(gty_app_process *process, size_t bytes) {
    if (!process->memory_open) abort();
    uint64_t current = gty_app_cpu_bytes(process);
    for (;;) {
        if (bytes > UINT64_MAX-current) return false;
        bool exchanged;
        if (gty_app_cpu_counter_compare_exchange(&process->cpu_usage, &current, current+bytes,
            memory_order_relaxed, memory_order_relaxed, &exchanged) != SALTS_OK) abort();
        if (exchanged) return true;
    }
}
static uint64_t gty_app_language_bytes(const gty_app_process *process) {
    if(!process->memory_open)return 0u;
    uint64_t bytes;
    if(gty_app_cpu_counter_load(&process->language_usage,memory_order_relaxed,&bytes)!=SALTS_OK)abort();
    return bytes;
}
/* Total reserves first and releases last, so this subset never exceeds it.
 * Read drain equality only after all allocation/release callers have joined. */
static void gty_app_language_adjust(gty_app_process *process,size_t bytes,bool add) {
    uint64_t current=gty_app_language_bytes(process);
    for(;;) {
        if((add && bytes>UINT64_MAX-current) || (!add && bytes>current))abort();
        uint64_t next=add?current+bytes:current-bytes;bool exchanged;
        if(gty_app_cpu_counter_compare_exchange(&process->language_usage,&current,next,
            memory_order_relaxed,memory_order_relaxed,&exchanged)!=SALTS_OK)abort();
        if(exchanged)return;
    }
}
static bool gty_app_runtime_drained(const gty_app_process *process) {
    uint64_t total=gty_app_cpu_bytes(process);
    return total>=process->retained_bytes && total-process->retained_bytes==gty_app_language_bytes(process);
}
static void gty_app_cpu_release(gty_app_process *process, size_t bytes) {
    if (!process->memory_open) abort();
    uint64_t current = gty_app_cpu_bytes(process);
    for (;;) {
        if (bytes > current) abort();
        bool exchanged;
        if (gty_app_cpu_counter_compare_exchange(&process->cpu_usage, &current, current-bytes,
            memory_order_relaxed, memory_order_relaxed, &exchanged) != SALTS_OK) abort();
        if (exchanged) return;
    }
}
/* Process-language storage remains admitted before activation and after joins;
 * unlike GUI-only retained storage, native intern callers may be concurrent. */
static stl_status gty_app_language_allocate(void *self,size_t bytes,void **out) {
    gty_app_process *process=self;*out=NULL;
    if(bytes==0u)return STL_INVALID_ARGUMENT;
    if(!gty_app_cpu_charge(process,bytes))return STL_CAPACITY_EXCEEDED;
    gty_app_language_adjust(process,bytes,true);
    stl_status status=process->cpu_upstream.allocate(process->cpu_upstream.context,bytes,out);
    if(status!=STL_OK) {gty_app_language_adjust(process,bytes,false);gty_app_cpu_release(process,bytes);}
    return status;
}
static void gty_app_language_deallocate(void *self,void *storage,size_t bytes) {
    gty_app_process *process=self;
    process->cpu_upstream.deallocate(process->cpu_upstream.context,storage,bytes);
    gty_app_language_adjust(process,bytes,false);gty_app_cpu_release(process,bytes);
}
static stl_status gty_app_cpu_allocate(void *self, size_t bytes, void **out) {
    gty_app_process *process = self;
    if (!process->cpu_active) abort();
    *out = NULL;
    if (bytes == 0u) return STL_INVALID_ARGUMENT;
    if (!gty_app_cpu_charge(process, bytes)) return STL_CAPACITY_EXCEEDED;
    stl_status status = process->cpu_upstream.allocate(process->cpu_upstream.context, bytes, out);
    if (status != STL_OK) gty_app_cpu_release(process, bytes);
    return status;
}
static void gty_app_cpu_deallocate(void *self, void *storage, size_t bytes) {
    gty_app_process *process = self;
    if (!process->cpu_active) abort();
    process->cpu_upstream.deallocate(process->cpu_upstream.context, storage, bytes);
    gty_app_cpu_release(process, bytes);
}

static gty_status gty_app_memory_open(gty_app_process *process,stl_allocator upstream) {
    if (process==NULL || !gty_allocator_valid(upstream)) return GTY_INVALID_ARGUMENT;
    if (process->memory_open || process->cpu_active || process->retained_bytes!=0u) return GTY_INVALID_STATE;
    if (gty_app_cpu_counter_init(&process->cpu_usage,0u)!=SALTS_OK) return GTY_DEPENDENCY_ERROR;
    if (gty_app_cpu_counter_init(&process->language_usage,0u)!=SALTS_OK) return GTY_DEPENDENCY_ERROR;
    process->cpu_upstream=upstream; process->memory_open=true; return GTY_OK;
}
static gty_status gty_app_memory_close(gty_app_process *process) {
    if (process==NULL) return GTY_INVALID_ARGUMENT;
    if (process->cpu_active || process->retained_bytes!=0u || gty_app_cpu_bytes(process)!=0u ||
        gty_font_language_active(&process->language_owner) || gty_app_language_bytes(process)!=0u ||
        !gty_win32_clipboard_idle(&process->native_clipboard)) return GTY_INVALID_STATE;
    process->memory_open=false; process->cpu_upstream=(stl_allocator){0}; return GTY_OK;
}
/* Control/bootstrap callbacks only. Subset mutation never races runtime workers;
 * their allocations share only the atomic total. Final close follows all joins
 * and modal callback returns, after every retained startup/report owner retires. */
static stl_status gty_app_retained_allocate(void *self,size_t bytes,void **out) {
    gty_app_process *process=self; *out=NULL;
    if (bytes==0u) return STL_INVALID_ARGUMENT;
    if (bytes>UINT64_MAX-process->retained_bytes || !gty_app_cpu_charge(process,bytes)) return STL_CAPACITY_EXCEEDED;
    stl_status status=process->cpu_upstream.allocate(process->cpu_upstream.context,bytes,out);
    if (status!=STL_OK) gty_app_cpu_release(process,bytes);
    else process->retained_bytes+=bytes;
    return status;
}
static void gty_app_retained_deallocate(void *self,void *storage,size_t bytes) {
    gty_app_process *process=self;
    if (!process->memory_open || bytes>process->retained_bytes) abort();
    process->cpu_upstream.deallocate(process->cpu_upstream.context,storage,bytes);
    process->retained_bytes-=bytes; gty_app_cpu_release(process,bytes);
}
static stl_allocator gty_app_retained_allocator(gty_app_process *process) {
    if (!process->memory_open) abort();
    return (stl_allocator){process,gty_app_retained_allocate,gty_app_retained_deallocate};
}

/* Exclusive GUI construction. The active process outlives every dynamic app;
 * registry adoption owns it through callback/worker drain and Control retire.
 * Initial app is stack-owned and never passes through this allocation path. */
static gty_status gty_app_window_adopt(gty_app_process *process,gty_window_token token,gty_app **out) {
    stl_allocator allocator={process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
    void *storage=NULL; size_t bytes=0u;
    gty_status status=gty_array_allocate(allocator,1u,sizeof(gty_app),&storage,&bytes);
    if (status!=GTY_OK) return status;
    gty_app *app=storage; app->process=process; app->registry_token=token;
    if (gty_window_registry_publish(process->windows,token,app)!=GTY_OK) abort();
    *out=app;
    return GTY_OK;
}
/* Own this reservation; refusal must cancel it before returning. Restore uses
 * adopt directly because its host owns all batch reservations until cleanup. */
static gty_status gty_app_window_reserve(gty_app_process *process,gty_app **out) {
    gty_window_token token;
    gty_status status=gty_window_registry_reserve(process->windows,1u,&token);
    if (status!=GTY_OK) return status;
    status=gty_app_window_adopt(process,token,out);
    if (status!=GTY_OK && gty_window_registry_retire(process->windows,token,NULL)!=GTY_OK) abort();
    return status;
}
typedef struct gty_app_inventory_memory { gty_app_process *process; size_t bytes; } gty_app_inventory_memory;
static stl_status gty_app_inventory_allocate(void *self, size_t bytes, void **out) {
    gty_app_inventory_memory *memory = self; *out = NULL;
    if (bytes > GTY_WORKSPACE_MAX_METADATA_BYTES-memory->bytes) return STL_CAPACITY_EXCEEDED;
    stl_status status = gty_app_cpu_allocate(memory->process, bytes, out);
    if (status == STL_OK) memory->bytes += bytes;
    return status;
}
static void gty_app_inventory_deallocate(void *self, void *data, size_t bytes) {
    gty_app_inventory_memory *memory = self;
    if (bytes > memory->bytes) abort();
    gty_app_cpu_deallocate(memory->process, data, bytes); memory->bytes -= bytes;
}
static gty_status gty_app_inventory_create(gty_app_inventory_memory *memory, uint32_t count, vec_alloc_t **out) {
    if (count == 0u || sizeof(gty_window_token) > SIZE_MAX/count ||
        count > GTY_WORKSPACE_MAX_METADATA_BYTES/sizeof(gty_window_token)) return GTY_CAPACITY_EXCEEDED;
    stl_allocator allocator = {memory, gty_app_inventory_allocate, gty_app_inventory_deallocate};
    vec_alloc_t *storage = NULL;
    stl_status status = vec_alloc_new_bytes(sizeof(gty_window_token), _Alignof(gty_window_token), count, &allocator, &storage);
    if (status == STL_OK) status = vec_alloc_resize(storage, count);
    if (status != STL_OK) {
        vec_alloc_destroy(storage);
        return status == STL_OUT_OF_MEMORY ? GTY_OUT_OF_MEMORY :
            status == STL_CAPACITY_EXCEEDED ? GTY_CAPACITY_EXCEEDED : GTY_DEPENDENCY_ERROR;
    }
    *out = storage; return GTY_OK;
}
/* Raw records borrow payload owners until ACK. Only backing bytes are owned by
 * this candidate. Allocation failure preserves source/output and all payloads. */
static gty_status gty_app_tabs_copy(const gty_app_tab_set *source, size_t capacity,
    const stl_allocator *allocator, gty_app_tab_set *out) {
    if (source == NULL || allocator == NULL || out == NULL || capacity == 0u) return GTY_INVALID_ARGUMENT;
    if (out->storage != NULL || out->items != NULL || out->capacity != 0u) return GTY_INVALID_STATE;
    if (source->model.count > source->capacity || (source->model.count != 0u && source->items == NULL)) return GTY_INVALID_DATA;
    if (capacity < source->model.count || capacity > SIZE_MAX/sizeof(gty_app_tab) || capacity > INT_MAX ||
        capacity >= UINT32_MAX) return GTY_CAPACITY_EXCEEDED;
    vec_alloc_t *storage = NULL;
    stl_status result = vec_alloc_new_bytes(sizeof(gty_app_tab), _Alignof(gty_app_tab), capacity, allocator, &storage);
    if (result == STL_OK) result = vec_alloc_resize(storage, capacity);
    if (result != STL_OK) {
        vec_alloc_destroy(storage);
        if (result == STL_OUT_OF_MEMORY) return GTY_OUT_OF_MEMORY;
        if (result == STL_CAPACITY_EXCEEDED) return GTY_CAPACITY_EXCEEDED;
        return GTY_DEPENDENCY_ERROR;
    }
    gty_app_tab *items = vec_alloc_at(storage, 0u);
    if (source->model.count != 0u) memcpy(items, source->items, source->model.count*sizeof(*items));
    *out = (gty_app_tab_set){source->model, storage, items, capacity}; return GTY_OK;
}
static gty_status gty_app_tabs_clone(gty_app *app, size_t capacity, gty_app_tab_set *out) {
    if (capacity > app->process->tabs.limit) return GTY_CAPACITY_EXCEEDED;
    stl_allocator allocator = {app->process, gty_app_cpu_allocate, gty_app_cpu_deallocate};
    return gty_app_tabs_copy(&app->tab_set, capacity, &allocator, out);
}
static void gty_app_tabs_discard(gty_app_tab_set *set) {
    vec_alloc_destroy(set->storage); *set = (gty_app_tab_set){0};
}
static gty_app_tab_set gty_app_tabs_borrow(const gty_app_tab_set *set) {
    gty_app_tab_set view = *set; view.storage = NULL; return view;
}
static size_t gty_app_tab_pane_count(const gty_app_tab *tab) {
    size_t count = 0u;
    for (size_t p = 0u; p < GTY_SPLIT_MAX_PANES; ++p) if (tab->owners[p] != NULL) ++count;
    return count;
}
static gty_status gty_app_process_prepare(gty_app_process *process) {
    if (!process->memory_open) return GTY_INVALID_STATE;
    if (process->initial == NULL || process->control.phase != GTY_PROCESS_NEW) return GTY_INVALID_STATE;
    if (process->restore != NULL) {
        gty_status valid = gty_workspace_validate(process->restore); if (valid != GTY_OK) return valid;
    }
    uint64_t limit = process->restore != NULL ? process->restore->windows[0].config.limits.windows_max :
        process->initial->config.limits.windows_max;
    uint64_t sessions_limit = process->restore != NULL ? process->restore->windows[0].config.limits.sessions_max :
        process->initial->config.limits.sessions_max;
    uint64_t tabs_limit = process->restore != NULL ? process->restore->windows[0].config.limits.tabs_max :
        process->initial->config.limits.tabs_max;
    uint64_t thread_limit = process->restore != NULL ? process->restore->windows[0].config.limits.runtime_threads_max :
        process->initial->config.limits.runtime_threads_max;
    uint64_t panes_limit = process->restore != NULL ? process->restore->windows[0].config.limits.panes_per_tab_max :
        process->initial->config.limits.panes_per_tab_max;
    uint64_t gpu_limit = process->restore != NULL ? process->restore->windows[0].config.limits.gpu_storage_bytes_max :
        process->initial->config.limits.gpu_storage_bytes_max;
    if (panes_limit > GTY_SPLIT_MAX_PANES) return GTY_INVALID_DATA;
    vstr limit_field = {0};
    const gty_config *admission = process->restore != NULL ? &process->restore->windows[0].config : &process->initial->config;
    gty_key_chord quick[GTY_QUICK_KEY_COUNT];
    gty_status quick_status = gty_quick_keys(&admission->quick_terminal,quick,&limit_field);
    if (quick_status != GTY_OK) return quick_status;
    if (process->restore != NULL) for (uint32_t w = 1u; w < process->restore->window_count; ++w) {
        gty_key_chord other[GTY_QUICK_KEY_COUNT];
        quick_status = gty_quick_keys(&process->restore->windows[w].config.quick_terminal,other,&limit_field);
        if (quick_status != GTY_OK) return quick_status;
        for (unsigned i = 0u; i < GTY_QUICK_KEY_COUNT; ++i)
            if (other[i].key != quick[i].key || other[i].mods != quick[i].mods) return GTY_INVALID_DATA;
    }
    gty_win32_hotkey native_keys[GTY_QUICK_KEY_COUNT];
    for (unsigned i = 0u; i < GTY_QUICK_KEY_COUNT; ++i) {
        UINT mods = ((quick[i].mods&GTY_MOD_CONTROL) != 0u ? MOD_CONTROL : 0u) |
            ((quick[i].mods&GTY_MOD_ALT) != 0u ? MOD_ALT : 0u) |
            ((quick[i].mods&GTY_MOD_SHIFT) != 0u ? MOD_SHIFT : 0u) |
            ((quick[i].mods&GTY_MOD_SUPER) != 0u ? MOD_WIN : 0u);
        native_keys[i] = (gty_win32_hotkey){quick[i].key,mods};
    }
    gty_status limit_status = gty_config_check_limits(admission,&limit_field);
    if (limit_status != GTY_OK) {
        gty_app *app = process->initial;
        gty_config_diagnostic_destroy(&app->config_error);
        app->config_error.status = GTY_INVALID_DATA; app->config_error.kind = GTY_CONFIG_ERROR_REQUIRED;
        const char *path = process->restore != NULL ? process->restore->windows[0].config_path.bytes.data : app->config_path.bytes.data;
        if (path != NULL) {
            const gty_config_diagnostic input={.status=GTY_INVALID_DATA,.kind=GTY_CONFIG_ERROR_REQUIRED,
                .path=vstr_from_cstr(path),.token=limit_field};
            app->config_error=(gty_config_diagnostic){0};
            gty_status copied=gty_config_diagnostic_copy(gty_app_retained_allocator(app->process),&input,&app->config_error);
            if (copied!=GTY_OK) { app->config_error.status=copied; return copied; }
        }
        return GTY_INVALID_DATA;
    }
    if (process->restore != NULL) {
        if (process->restore->window_count > limit) return GTY_CAPACITY_EXCEEDED;
        for (uint32_t i = 0u; i < process->restore->window_count; ++i)
            if (process->restore->windows[i].config.limits.windows_max != limit ||
                process->restore->windows[i].config.limits.sessions_max != sessions_limit ||
                process->restore->windows[i].config.limits.tabs_max != tabs_limit ||
                process->restore->windows[i].config.limits.runtime_threads_max != thread_limit ||
                process->restore->windows[i].config.limits.gpu_storage_bytes_max != gpu_limit ||
                process->restore->windows[i].config.limits.panes_per_tab_max != panes_limit) return GTY_INVALID_DATA;
        for (uint32_t w = 0u; w < process->restore->window_count; ++w) {
            const gty_workspace_window *saved = &process->restore->windows[w];
            for (uint32_t t = 0u; t < saved->tab_count; ++t) {
                size_t occupied = 0u;
                for (size_t p = 0u; p < GTY_SPLIT_MAX_PANES; ++p) if (saved->tabs[t].panes[p].present) ++occupied;
                if (occupied > panes_limit) return GTY_CAPACITY_EXCEEDED;
            }
        }
    }
    if (process->windows != NULL) {
        for (unsigned i = 0u; i < GTY_QUICK_KEY_COUNT; ++i)
            if (process->quick_keys[i].key != native_keys[i].key || process->quick_keys[i].modifiers != native_keys[i].modifiers) return GTY_INVALID_STATE;
        /* Explicit repeated preparation before open must refer to the SAME quota
         * and sole initial binding. It never replaces an existing registry. */
        gty_window_binding binding;
        if (gpu_limit != process->gpu_budget.limit || panes_limit != process->panes_per_tab_max || limit != process->window_capacity || process->sessions.limit != sessions_limit || process->sessions.used != 0u ||
            process->threads.limit != thread_limit || process->threads.used != 1u || process->gui_charge.budget != &process->threads ||
            process->tabs.limit != tabs_limit || process->tabs.used != 0u || process->session_registry == NULL || process->tab_registry == NULL ||
            gty_window_registry_used(process->windows) != 1u ||
            gty_window_registry_lookup(process->windows, process->initial->registry_token, &binding) != GTY_OK ||
            binding.owner != process->initial) return GTY_INVALID_STATE;
        return GTY_OK;
    }
    if (process->cpu_active) return GTY_INVALID_STATE;
    if (gty_gpu_budget_init(&process->gpu_budget,gpu_limit) != GTY_OK) return GTY_INVALID_STATE;
    process->panes_per_tab_max = (uint32_t)panes_limit;
    process->cpu_active = true;
    stl_allocator allocator = {process, gty_app_cpu_allocate, gty_app_cpu_deallocate};
    if (gty_count_budget_init(&process->sessions, sessions_limit) != GTY_OK) abort();
    if (gty_count_budget_init(&process->tabs, tabs_limit) != GTY_OK) abort();
    if (gty_count_budget_init(&process->threads, thread_limit) != GTY_OK) abort();
    gty_status status = gty_session_registry_create(&process->sessions, &allocator, &process->session_registry);
    if (status == GTY_OK) status = gty_window_registry_create(limit, &allocator, &process->windows);
    if (status == GTY_OK) status = gty_tab_registry_create(&process->tabs, process->windows, &allocator, &process->tab_registry);
    if (status != GTY_OK) {
        gty_tab_registry_destroy(process->tab_registry); process->tab_registry = NULL;
        gty_window_registry_destroy(process->windows); process->windows = NULL;
        gty_session_registry_destroy(process->session_registry); process->session_registry = NULL;
        gty_count_budget_destroy(&process->tabs); gty_count_budget_destroy(&process->sessions);
        gty_count_budget_destroy(&process->threads);
        if (!gty_app_runtime_drained(process)) abort();
        process->cpu_active = false;
        if (gty_gpu_budget_destroy(&process->gpu_budget) != GTY_OK) abort();
        return status;
    }
    process->window_capacity = gty_window_registry_capacity(process->windows);
    if (gty_window_registry_reserve(process->windows, 1u, &process->initial->registry_token) != GTY_OK ||
        gty_window_registry_publish(process->windows, process->initial->registry_token, process->initial) != GTY_OK) abort();
    gty_count_reservation gui = {0};
    if (gty_count_budget_reserve(&process->threads, 1u, &gui) != GTY_OK ||
        gty_count_reservation_take(&gui, &process->gui_charge) != GTY_OK) abort();
    gty_count_reservation_cancel(&gui);
    for (unsigned i = 0u; i < GTY_QUICK_KEY_COUNT; ++i) process->quick_keys[i] = native_keys[i];
    process->quick_target = process->initial->registry_token;
    return GTY_OK;
}

static void gty_app_release_storage(gty_app *app) {
    gty_owned_bytes_destroy(&app->command); gty_config_source_destroy(app->config_source);
    gty_config_diagnostic_destroy(&app->config_error); gty_owned_bytes_destroy(&app->config_path);
    gty_owned_bytes_destroy(&app->keybind_path); gty_session_find_reset(&app->search);
    gty_owned_bytes_destroy(&app->startup_profile); app->config_source = NULL;
}
static void gty_app_input_result(gty_app *app, gty_status status);
static gty_status gty_app_appearance_flush_dpi(gty_app *app);

static gty_status gty_app_tab_preview_clear(gty_app *app) {
    gty_window_binding binding;
    gty_window_token target = app->tab_drag_target;
    app->tab_drag_target = (gty_window_token){0};
    app->tab_drag_drop = GTY_TAB_DROP_CANCEL;
    if (target.id != 0u && gty_window_registry_lookup(app->process->windows,target,&binding) == GTY_OK && binding.owner != NULL) {
        gty_app *destination = binding.owner;
        destination->tab_drop_mark = false;
        if (destination->tab_control != NULL && !destination->lifecycle.stopping && !InvalidateRect(destination->tab_control,NULL,FALSE))
            return GTY_DEPENDENCY_ERROR;
    }
    return GTY_OK;
}

static gty_status gty_app_cancel_tab_drag(gty_app *app) {
    bool owned = app->tab_drag_id != 0u || app->tab_close_id != 0u;
    bool repaint = app->tab_close_id != 0u || app->tab_close_hot != 0u || app->tab_drop_mark;
    gty_status status = gty_app_tab_preview_clear(app);
    app->tab_drop_mark = false;
    app->tab_drag_id = 0u; app->tab_dragging = false;
    app->tab_close_id = app->tab_close_hot = 0u;
    if (owned && app->tab_control != NULL && GetCapture() == app->tab_control && !ReleaseCapture())
        return GTY_DEPENDENCY_ERROR;
    if (repaint && app->tab_control != NULL && !app->lifecycle.stopping && !InvalidateRect(app->tab_control,NULL,FALSE))
        return GTY_DEPENDENCY_ERROR;
    return status;
}

static gty_status gty_app_close_rename(gty_app *app) {
    return app->rename_dialog == NULL || DestroyWindow(app->rename_dialog) ? GTY_OK : GTY_DEPENDENCY_ERROR;
}

/* The replacement is independent even when value borrows the old owner. */
static gty_status gty_app_option_set(stl_allocator allocator,vstr value,size_t maximum,gty_owned_bytes *out) {
    if (out==NULL) return GTY_INVALID_ARGUMENT;
    gty_owned_bytes selected={0};
    gty_status status=gty_owned_bytes_copy(allocator,value,maximum,&selected);
    if (status!=GTY_OK) return status;
    gty_owned_bytes_destroy(out); *out=selected; return GTY_OK;
}


/* Initialized tab topology is the sole focus authority. owners[] owns sessions;
 * the returned pointer is borrowed until this tab's next committed mutation. */
static gty_session *gty_app_tab_session(const gty_app_tab *tab) {
    return tab->owners[tab->topology.focused_pane];
}
static gty_termio *gty_app_tab_termio(const gty_app_tab *tab) {
    return gty_session_io(gty_app_tab_session(tab));
}
static size_t gty_app_active_tab(const gty_app *app) {
    return app->tab_set.model.count == 0u ? SIZE_MAX : app->tab_set.model.selected;
}
static gty_session *gty_app_active_session(const gty_app *app) {
    size_t index = gty_app_active_tab(app);
    return index == SIZE_MAX ? NULL : gty_app_tab_session(&app->tab_set.items[index]);
}
static gty_status gty_app_progress_tick(gty_app *app) {
    gty_progress progress = {0};
    gty_session *session = gty_app_active_session(app);
    gty_status status = GTY_OK;
    if (app->config.window.taskbar_progress && session != NULL) status = gty_session_progress(session,&progress);
    return status == GTY_OK ? gty_win32_progress_publish(&app->taskbar_progress,progress) : status;
}

static gty_status gty_app_tab_init(gty_app_tab *tab, gty_session *session, uint32_t id) {
    *tab = (gty_app_tab){0};
    tab->owners[0] = session; tab->id = id;
    return gty_tab_topology_init(&tab->topology, 0u);
}

static gty_render_pane gty_app_focused_rect(const gty_app *app) {
    if (app->render_layout.count != 0u) return app->render_layout.panes[app->render_layout.focused];
    return (gty_render_pane){app->termio, 0u, 0u, app->cols, app->rows};
}

static void gty_app_cancel_link(gty_app *app) {
    bool owned = app->link_capture;
    app->link_capture = app->link_hand = false;
    app->link_source = (gty_session_token){0};
    gty_link_uri_destroy(&app->link_uri);
    if (app->link_tooltip != NULL)
        (void)SendMessageW(app->link_tooltip, TTM_TRACKACTIVATE, FALSE, (LPARAM)&app->link_tool);
    if (owned && GetCapture() == app->window) (void)ReleaseCapture();
}

static gty_status gty_app_close_links(gty_app *app) {
    return app->links_dialog == NULL || DestroyWindow(app->links_dialog) ? GTY_OK : GTY_DEPENDENCY_ERROR;
}

static void gty_app_cancel_divider(gty_app *app) {
    bool owned = app->divider_capture;
    app->selection_line_armed = false;
    gty_app_cancel_link(app);
    app->divider_capture = false; app->divider_gate.active = false;
    if (owned && GetCapture() == app->window) (void)ReleaseCapture();
}

static gty_status gty_app_destroy_window(HWND *owner) {
    if (*owner == NULL) return GTY_OK;
    if (!DestroyWindow(*owner)) return GTY_DEPENDENCY_ERROR;
    *owner = NULL;
    return GTY_OK;
}
static void gty_app_window_report(void *context, gty_status status) {
    gty_process_record_error(&((gty_app *)context)->process->control, status);
}
static gty_status gty_app_window_request_close(void *context) {
    gty_app *app = context;
    if (app->window == NULL) return GTY_OK; /* No native surface exists to notify. */
    return PostMessageW(app->window, WM_CLOSE, 0u, 0) ? GTY_OK : GTY_DEPENDENCY_ERROR;
}
static gty_status gty_app_window_quiesce(void *context) {
    gty_app *app = context;
    gty_status watch_status = gty_file_watch_close(&app->config_watch);
    gty_status candidate_status = gty_file_watch_close(&app->watch_candidate);
    if (watch_status != GTY_OK) return watch_status;
    if (candidate_status != GTY_OK) return candidate_status;
    HWND capture = GetCapture();
    if (capture != NULL && (capture == app->window || capture == app->tab_control) && !ReleaseCapture())
        return GTY_DEPENDENCY_ERROR;
    gty_status status = gty_app_destroy_window(&app->profile_dialog);
    if (status == GTY_OK) status = gty_app_close_rename(app);
    if (status == GTY_OK) status = gty_app_cancel_tab_drag(app);
    if (status == GTY_OK) status = gty_app_close_links(app);
    if (status != GTY_OK) return status;
    gty_app_cancel_divider(app);
    status = gty_app_destroy_window(&app->link_tooltip);
    if (status == GTY_OK) status = gty_app_destroy_window(&app->palette_dialog);
    if (status == GTY_OK) status = gty_app_destroy_window(&app->find_dialog);
    return status;
}
static gty_status gty_app_window_join_render(void *context) {
    gty_app *app = context;
    if (app->render_thread != NULL) {
        gty_status status = gty_render_thread_stop(app->render_thread);
        if (status != GTY_OK) return status;
        gty_render_thread_destroy(app->render_thread); app->render_thread = NULL;
    }
    gty_count_lease_release(&app->render_charge);
    return GTY_OK;
}
static gty_status gty_app_window_release_sessions(void *context) {
    gty_app *app = context;
    if (app->tab_set.model.count > app->tab_set.capacity) return GTY_INVALID_DATA;
    for (size_t index = 0u; index < app->tab_set.model.count; ++index)
        gty_tab_registration_close(app->tab_set.items[index].identity);
    for (size_t index = 0u; index < app->tab_set.model.count; ++index) {
        for (size_t pane = 0u; pane < GTY_SPLIT_MAX_PANES; ++pane)
            gty_session_destroy(app->tab_set.items[index].owners[pane]);
        gty_owned_bytes_destroy(&app->tab_set.items[index].name);
        gty_app_launch_destroy(&app->tab_set.items[index].launch);
        gty_tab_registration_destroy(app->tab_set.items[index].identity);
        app->tab_set.items[index] = (gty_app_tab){0};
    }
    gty_app_tabs_discard(&app->tab_set);
    app->termio = NULL; app->render_layout = (gty_render_layout){0};
    return GTY_OK;
}
static gty_status gty_app_window_release_graphics(void *context) {
    gty_app *app = context;
    if (app->renderer != NULL) {
        gty_status status = gty_gl_renderer_destroy(app->renderer);
        if (status != GTY_OK) return status;
        app->renderer = NULL;
    }
    gty_font_destroy(app->font); app->font = NULL;
    return GTY_OK;
}
static gty_status gty_app_window_destroy_surface(void *context) {
    gty_app *app = context;
    gty_status status = gty_app_destroy_window(&app->window);
    if (status != GTY_OK) return status;
    app->tab_control = NULL; app->services = (gty_app_services){0};
    return GTY_OK;
}
CMETA_IMPLEMENTS(gty_window_backend, gty_app_window, 0u,
    .report_error = gty_app_window_report, .request_close = gty_app_window_request_close,
    .quiesce_ui = gty_app_window_quiesce, .join_render = gty_app_window_join_render,
    .release_sessions = gty_app_window_release_sessions, .release_graphics = gty_app_window_release_graphics,
    .destroy_surface = gty_app_window_destroy_surface);
static gty_window_backend gty_app_window_port(gty_app *app) {
    return gty_window_backend_bind(app, &gty_app_window_vtable);
}
static void gty_app_close_surface(void *context) {
    gty_app *app = context;
    if (gty_window_close(&app->lifecycle, gty_app_window_port(app)) != GTY_OK) abort();
}

static gty_terminal_colors gty_app_colors(const gty_config *settings) {
    gty_terminal_colors colors = {.palette = settings->palette};
#define GTY_APP_COPY_COLOR(kind, section, type, member, initial, low, high, update) colors.member = settings->colors.member;
    Replay(GTY_COLORS_CONFIG_SCHEMA, GTY_APP_COPY_COLOR)
#undef GTY_APP_COPY_COLOR
    return colors;
}
static gty_status gty_app_spawn_archive(gty_app *app, const gty_app_launch *launch,
    vstr directory_view,uint32_t cols, uint32_t rows, vstr transcript, gty_count_reservation *reservation,
    gty_count_reservation *workers, gty_session **out) {
    gty_font_metrics metrics;
    gty_status status = gty_font_get_metrics(app->font, &metrics);
    if (status != GTY_OK) return status;
    gty_terminal_colors colors = gty_app_colors(&app->config);
    gty_owned_bytes directory={0};
    stl_allocator allocator = {app->process, gty_app_cpu_allocate, gty_app_cpu_deallocate};
    status = gty_app_snapshot_path(allocator,directory_view,&directory);
    if (status != GTY_OK) { gty_owned_bytes_destroy(&directory); return status; }
    gty_notification_mode notify_mode;
    status=gty_notification_mode_parse(app->config.notifications.command_finished,&notify_mode);
    if (status!=GTY_OK) { gty_owned_bytes_destroy(&directory); return status; }
    const gty_session_options request = {.cols = (uint16_t)cols, .rows = (uint16_t)rows,
        .command_line = launch->command.bytes, .directory = directory.bytes,
        .history_rows = (uint32_t)app->config.surface.scrollback_lines,
        .cell_width = metrics.cell_width, .cell_height = metrics.cell_height, .transcript = transcript,
        .cursor_style = (gty_cursor_style)app->config.cursor.style, .colors = colors,
        .keyboard_protocol = true,
        .notifications={app->config.notifications.desktop,notify_mode,(uint32_t)app->config.notifications.command_min_duration_ms},
        .clipboard_permissions = (app->config.clipboard.osc52_read ? GTY_OSC52_READ : 0u) |
            (app->config.clipboard.osc52_write ? GTY_OSC52_WRITE : 0u)};
    status = gty_session_create(allocator, app->process->session_registry, reservation, workers, app->services.ptys, &request, out);
    gty_owned_bytes_destroy(&directory); return status;
}
static gty_status gty_app_spawn(gty_app *app, const gty_app_launch *launch, gty_session **out) {
    gty_count_reservation reservation = {0}, workers = {0}; uint64_t demand;
    gty_status status = gty_session_backend_runtime_threads(&app->services.ptys, &demand);
    if (status == GTY_OK && demand != 0u) status = gty_count_budget_reserve(&app->process->threads, demand, &workers);
    if (status == GTY_OK) status = gty_count_budget_reserve(&app->process->sessions, 1u, &reservation);
    if (status == GTY_OK)
        status = gty_app_spawn_archive(app, launch, launch->directory.bytes,app->cols, app->rows, (vstr){0}, &reservation, &workers, out);
    gty_count_reservation_cancel(&reservation); gty_count_reservation_cancel(&workers); return status;
}
static gty_status gty_app_thread_plan(gty_app_process *process, uint64_t sessions, uint64_t windows, uint64_t *out) {
    uint64_t workers;
    gty_status status = gty_session_backend_runtime_threads(&process->services.ptys, &workers);
    if (status != GTY_OK) return status;
    if (workers != 0u && sessions > (UINT64_MAX-windows)/workers) return GTY_CAPACITY_EXCEEDED;
    *out = sessions*workers+windows; return GTY_OK;
}
static gty_status gty_app_session_room(gty_app *app, bool *out) {
    uint64_t workers;
    gty_status status = gty_session_backend_runtime_threads(&app->services.ptys, &workers);
    if (status == GTY_OK) *out = gty_count_budget_available(&app->process->sessions) != 0u &&
        workers <= gty_count_budget_available(&app->process->threads);
    return status;
}
static gty_status gty_app_start_render(gty_app *app, const gty_render_layout *layout) {
    if (app->render_thread != NULL || app->render_charge.budget != &app->process->threads || app->render_charge.units != 1u)
        return GTY_INVALID_STATE;
    gty_render_thread_backend backend = gty_gl_renderer_backend(app->renderer);
    stl_allocator allocator = {app->process, gty_app_cpu_allocate, gty_app_cpu_deallocate};
    gty_status status = gty_render_thread_create_layout(allocator, layout, &backend, app->config.colors.background, &app->render_thread);
    gty_win32_backdrop mode = gty_app_backdrop_mode(&app->config.window);
    if (status == GTY_OK && mode != GTY_WIN32_BACKDROP_OPAQUE) {
        app->backdrop_pending = false;
        app->applying_appearance = true;
        status = gty_win32_backdrop_apply(app->window,GTY_WIN32_BACKDROP_OPAQUE,mode);
        app->applying_appearance = false;
        if (status == GTY_OK) app->native_backdrop = mode;
        if (status == GTY_OK) {
            uint64_t frame;
            status = gty_render_thread_request_frame(app->render_thread,&frame);
            if (status != GTY_OK) return status;
            return gty_render_thread_wait_presented(app->render_thread,frame,(uint32_t)app->config.surface.resize_wait_ms);
        }
    }
    return status;
}

static void gty_app_input_result(gty_app *app, gty_status status) {
    if (status == GTY_OK) return;
    gty_status handled = gty_window_fail(&app->lifecycle, gty_app_window_port(app), status);
    if (handled != GTY_OK) gty_process_record_error(&app->process->control, handled);
}

static gty_status gty_app_text(void *context, vstr text) {
    gty_app *app = context;
    if (app->termio == NULL) return GTY_INVALID_STATE;
    if (app->vi_transition) return GTY_OK;
    gty_browse_request request = {.operation=GTY_BROWSE_GET}; gty_browse_state state;
    gty_status status = gty_session_browse(gty_app_active_session(app),&request,&state);
    if (status != GTY_OK) return status;
    if (state.cursor.active) return GTY_OK;
    return gty_session_send_text(gty_app_active_session(app), text);
}

static gty_status gty_app_vi_state(gty_app *app, gty_browse_state *out) {
    gty_browse_request request = {.operation=GTY_BROWSE_GET};
    return gty_session_browse(gty_app_active_session(app),&request,out);
}
static gty_status gty_app_observe_dead(gty_app *app) {
    HKL layout = GetKeyboardLayout(0u);
    if (layout == NULL) return GTY_DEPENDENCY_ERROR;
    app->keyboard.layout = layout; app->keyboard.dead = true; return GTY_OK;
}
static gty_status gty_app_discard_text(gty_app *app) {
    if (app->window == NULL) return GTY_OK;
    static const UINT kinds[] = {WM_CHAR,WM_DEADCHAR,WM_SYSCHAR,WM_SYSDEADCHAR,WM_UNICHAR,WM_IME_CHAR,
        WM_IME_STARTCOMPOSITION,WM_IME_ENDCOMPOSITION,WM_IME_COMPOSITION};
    MSG message;
    for (size_t i = 0u; i < sizeof(kinds)/sizeof(*kinds); ++i)
        while (PeekMessageW(&message,app->window,kinds[i],kinds[i],PM_REMOVE)) {
            if (kinds[i] == WM_DEADCHAR || kinds[i] == WM_SYSDEADCHAR) {
                gty_status status = gty_app_observe_dead(app);
                if (status != GTY_OK) return status;
            }
        }
    return GTY_OK;
}

static gty_status gty_app_keyboard_cancel(gty_app *app, bool discard_pending_text) {
    gty_input_cancel(&app->input); app->keyboard_session = (gty_session_token){0};
    gty_vi_cancel(&app->vi);
    gty_status status = discard_pending_text ? gty_app_discard_text(app) : GTY_OK;
    if (status != GTY_OK) return status;
    return gty_win32_keyboard_cancel(&app->keyboard,gty_win32_keyboard_native());
}
static gty_status gty_app_quiesce_text(gty_app *app) {
    app->vi_transition = true;
    gty_status status = GTY_OK;
    if (app->input.composing) {
        HIMC ime = ImmGetContext(app->window);
        BOOL cancelled = ime != NULL && ImmNotifyIME(ime,NI_COMPOSITIONSTR,CPS_CANCEL,0u);
        BOOL released = ime != NULL && ImmReleaseContext(app->window,ime);
        if (!cancelled || !released) status = GTY_DEPENDENCY_ERROR;
    }
    if (status == GTY_OK) status = gty_app_keyboard_cancel(app,true);
    if (status == GTY_OK) status = gty_session_preedit(gty_app_active_session(app),(vstr){0},NULL,0u,0u);
    if (status == GTY_OK && app->lifecycle.failure != GTY_OK) status = app->lifecycle.failure;
    app->vi_transition = false; return status;
}
static gty_status gty_app_toggle_vi(void *context) {
    gty_app *app = context; gty_browse_state state;
    gty_status status = gty_app_vi_state(app,&state);
    if (status != GTY_OK) return status;
    status = gty_app_cancel_tab_drag(app);
    if (status != GTY_OK) return status;
    gty_app_cancel_link(app); gty_app_cancel_divider(app);
    if ((app->selection_capture || app->mouse_capture) && GetCapture() == app->window && !ReleaseCapture())
        return GTY_DEPENDENCY_ERROR;
    status = gty_app_quiesce_text(app);
    if (status != GTY_OK) return status;
    gty_browse_request request = {.operation=state.cursor.active ? GTY_BROWSE_LEAVE : GTY_BROWSE_ENTER};
    status = gty_session_browse(gty_app_active_session(app),&request,&state);
    return status;
}
static gty_status gty_app_vi_execute(gty_app *app, const gty_vi_command *command);

/* Character/IME transactions deliberately use a distinct text callback. Raw
 * configured actions and already encoded key packets keep gty_app_text. */
typedef struct gty_app_character_dispatch {
    gty_app *app;
    gty_input_host original;
} gty_app_character_dispatch;
static gty_status gty_app_character_text(void *context, vstr text) {
    gty_app_character_dispatch *dispatch = context;
    gty_app *app = dispatch->app; gty_vt_input_modes modes;
    gty_status status = gty_session_input_modes(gty_app_active_session(app),&modes);
    if (status != GTY_OK) return status;
    if ((modes.keyboard_flags & GTY_KBD_ALL) == 0u) return dispatch->original.text(dispatch->original.context,text);
    gty_keyboard_event event = {.type = GTY_KBD_PRESS,.text_key = true,.text = text};
    gty_keyboard_result result;
    status = gty_keyboard_measure(modes.keyboard_flags,&event,&result);
    if (status != GTY_OK) return status;
    if (result.route != GTY_KBD_PACKET) return GTY_INVALID_STATE;
    gty_owned_bytes packet={0};
    status=gty_owned_bytes_allocate((stl_allocator){app->process,gty_app_cpu_allocate,gty_app_cpu_deallocate},result.length,GTY_KBD_PACKET_MAX_BYTES,&packet);
    if (status!=GTY_OK) return status;
    status = gty_keyboard_encode(modes.keyboard_flags,&event,(char *)packet.bytes.data,result.length+1u,&result);
    if (status == GTY_OK) status = dispatch->original.text(dispatch->original.context,packet.bytes);
    gty_owned_bytes_destroy(&packet); return status;
}
static gty_status gty_app_character(gty_app *app, uint16_t unit) {
    if (app->vi_transition) return GTY_OK;
    gty_browse_state state;
    gty_status mode = gty_app_vi_state(app,&state);
    if (mode != GTY_OK) return mode;
    if (state.cursor.active) {
        app->keyboard.dead = false; /* Native character delivery completed translation. */
        if (unit >= 0x80u) { gty_vi_cancel(&app->vi); return GTY_OK; }
        gty_vi_command command;
        gty_status status = gty_vi_text(&app->vi,unit,&command);
        return status == GTY_OK ? gty_app_vi_execute(app,&command) : status;
    }
    gty_app_character_dispatch dispatch = {app,app->input.host};
    app->input.host.context = &dispatch;
    app->input.host.text = gty_app_character_text;
    gty_status status = gty_input_utf16(&app->input,unit);
    app->input.host = dispatch.original;
    return status;
}
static gty_status gty_app_commit(gty_app *app, vstr text) {
    if (app->vi_transition) return GTY_OK;
    gty_browse_state state; gty_status mode = gty_app_vi_state(app,&state);
    if (mode != GTY_OK || state.cursor.active) return mode;
    bool handled;
    gty_app_character_dispatch dispatch = {app,app->input.host};
    app->input.host.context = &dispatch;
    app->input.host.text = gty_app_character_text;
    gty_status status = gty_input_action(&app->input,GTY_ACTION_TEXT,text,&handled);
    app->input.host = dispatch.original;
    return status;
}

static gty_status gty_app_scrollbar(gty_app *app) {
    gty_history_info history;
    SCROLLINFO scroll = {0};
    SCROLLINFO current = {0};
    gty_status status = gty_session_history_info(gty_app_active_session(app), &history);
    if (status != GTY_OK) return status;
    scroll.cbSize = sizeof(scroll);
    /* Keep the gutter stable even with no retained rows; auto-hiding it would
     * change columns and recursively rebuild the terminal/GPU during output. */
    scroll.fMask = SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL;
    scroll.nMax = (int)history.retained_rows + (int)app->rows - 1;
    scroll.nPage = (UINT)app->rows;
    scroll.nPos = (int)(history.retained_rows - history.view_offset);
    current.cbSize = sizeof(current);
    current.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    if (!GetScrollInfo(app->window, SB_VERT, &current)) return GTY_DEPENDENCY_ERROR;
    if (current.nMin == scroll.nMin && current.nMax == scroll.nMax &&
        current.nPage == scroll.nPage && current.nPos == scroll.nPos) return GTY_OK;
    (void)SetScrollInfo(app->window, SB_VERT, &scroll, TRUE);
    return GTY_OK;
}

static gty_status gty_app_scroll(void *context, int64_t rows) {
    gty_app *app = context;
    gty_status status;
    if (app->selection_capture && GetCapture() == app->window) (void)ReleaseCapture();
    status = gty_session_scroll_view(gty_app_active_session(app), rows);
    return status == GTY_OK ? gty_app_scrollbar(app) : status;
}

static gty_status gty_app_shell_action(void *context, bool output, bool backwards) {
    gty_app *app = context;
    if (app->selection_capture && GetCapture() == app->window) (void)ReleaseCapture();
    bool changed;
    gty_status status = gty_session_shell_action(gty_app_active_session(app),output,backwards,&changed);
    return status == GTY_OK && changed ? gty_app_scrollbar(app) : status;
}

/* Native clipboard buffers use required HGLOBAL storage. Reserve the actual
 * requested extent directly in the same retained ledger, never a dummy heap
 * allocation. The process survives any unresolved native obligation until exit. */
static gty_status gty_app_clipboard_charge(void *context,size_t bytes) {
    gty_app_process *process=context;
    if (process==NULL || bytes==0u) return GTY_INVALID_ARGUMENT;
    if (!process->memory_open) return GTY_INVALID_STATE;
    if (bytes>UINT64_MAX-process->retained_bytes || !gty_app_cpu_charge(process,bytes)) return GTY_CAPACITY_EXCEEDED;
    process->retained_bytes+=bytes; return GTY_OK;
}
static void gty_app_clipboard_release(void *context,size_t bytes) {
    gty_app_process *process=context;
    if (!process->memory_open || bytes>process->retained_bytes) abort();
    process->retained_bytes-=bytes; gty_app_cpu_release(process,bytes);
}
static gty_status gty_app_clipboard_write(void *context,vstr text) {
    gty_app *app=context;
    gty_win32_clipboard_budget budget={app->process,gty_app_clipboard_charge,gty_app_clipboard_release};
    const gty_win32_clipboard_api api=gty_win32_clipboard_native();
    return gty_win32_clipboard_write(&app->process->native_clipboard,&api,budget,app->window,text);
}

static gty_status gty_app_copy(void *context) {
    gty_app *app = context;
    gty_owned_bytes text={0};
    gty_status status=gty_owned_bytes_allocate((stl_allocator){app->process,gty_app_cpu_allocate,gty_app_cpu_deallocate},GTY_INPUT_MAX_TEXT_BYTES-1u,GTY_INPUT_MAX_TEXT_BYTES,&text);
    if (status!=GTY_OK) return status;
    size_t length;
    status = gty_session_copy_for_clipboard(gty_app_active_session(app),(char *)text.bytes.data,GTY_INPUT_MAX_TEXT_BYTES,&length);
    if (status == GTY_OK) status = gty_app_clipboard_write(app,vstr_from_buf(text.bytes.data,length));
    gty_owned_bytes_destroy(&text); return status;
}

static gty_status gty_app_clipboard_read_text(stl_allocator allocator,gty_app *app,size_t maximum,bool paste,gty_owned_bytes *out) {
    const gty_win32_clipboard_api api=gty_win32_clipboard_native();
    return gty_win32_clipboard_read(&app->process->native_clipboard,&api,allocator,app->window,maximum,paste,out);
}

static gty_status gty_app_clipboard_read(void *context,stl_allocator allocator,size_t maximum,gty_owned_bytes *out) {
    return gty_app_clipboard_read_text(allocator,context,maximum,false,out);
}
CMETA_IMPLEMENTS(gty_clipboard_port,gty_native_clipboard,0u,
    .read=gty_app_clipboard_read,.write=gty_app_clipboard_write);

static bool gty_app_paste_target(gty_app *app,gty_session_token token) {
    gty_session *current=gty_app_active_session(app);
    if (current==NULL || !gty_window_accept_work(&app->lifecycle) || app->process->control.failure!=GTY_OK) return false;
    gty_session_token live=gty_session_identity(current);
    return live.id==token.id && live.registry==token.registry;
}
static gty_status gty_app_paste_into(gty_app *app,gty_session_token token,vstr text) {
    if (!gty_app_paste_target(app,token)) return GTY_CLOSED;
    if (app->selection_capture && GetCapture()==app->window) (void)ReleaseCapture();
    if (!gty_app_paste_target(app,token)) return GTY_CLOSED;
    gty_session *session=gty_app_active_session(app);
    gty_status status=gty_session_scroll_view(session,INT64_MIN);
    if (status==GTY_OK) status=gty_app_scrollbar(app);
    /* Native scrollbar/capture work can send messages. Never redirect input
     * to whichever tab/pane happens to be current after that callout. */
    if (status==GTY_OK && !gty_app_paste_target(app,token)) status=GTY_CLOSED;
    return status==GTY_OK?gty_session_enqueue_paste(gty_app_active_session(app),text):status;
}
static gty_status gty_app_paste_text(void *context,vstr text) {
    gty_app *app=context;
    if (!app->drop_active || !gty_app_paste_target(app,app->drop_target) || app->vi_transition) return GTY_INVALID_STATE;
    gty_browse_state state; gty_status status=gty_app_vi_state(app,&state);
    if (status!=GTY_OK) return status;
    if (state.cursor.active) return GTY_INVALID_STATE;
    return gty_app_paste_into(app,app->drop_target,text);
}
static gty_status gty_app_paste(void *context) {
    gty_app *app = context;
    if (app->vi_transition) return GTY_OK;
    gty_browse_state state; gty_status mode = gty_app_vi_state(app,&state);
    if (mode != GTY_OK || state.cursor.active) return mode;
    gty_session_token target=gty_session_identity(gty_app_active_session(app));
    gty_owned_bytes text = {0};
    gty_status status = gty_app_clipboard_read_text((stl_allocator){app->process,gty_app_cpu_allocate,gty_app_cpu_deallocate},app,GTY_INPUT_MAX_TEXT_BYTES,true,&text);
    /* The clipboard borrow ends before the potentially failing queue write.
     * Paste is already inside the action chain; do not recursively dispatch. */
    if (status == GTY_OK && text.bytes.data != NULL) status=gty_app_paste_into(app,target,text.bytes);
    gty_owned_bytes_destroy(&text);
    return status;
}

/* The OS queue is the caret authority, including automatic retirement and
 * another window's CreateCaret replacing the shape. A focus notification is
 * not an ownership claim. Never destroy a different window's caret. */
static gty_status gty_app_release_caret(HWND window) {
    GUITHREADINFO gui = {0}; gui.cbSize = sizeof(gui);
    if (!GetGUIThreadInfo(GetCurrentThreadId(),&gui)) return GTY_DEPENDENCY_ERROR;
    if (gui.hwndCaret == window && !DestroyCaret()) return GTY_DEPENDENCY_ERROR;
    return GTY_OK;
}
static gty_status gty_app_ime_position(gty_app *app) {
    uint32_t row, col;
    gty_font_metrics metrics;
    HIMC ime;
    COMPOSITIONFORM composition = {0};
    CANDIDATEFORM candidate = {0};
    gty_status status = gty_font_get_metrics(app->font, &metrics);
    if (status != GTY_OK) return status;
    status = gty_session_ime_cursor(gty_app_active_session(app), &row, &col);
    if (status != GTY_OK) return status;
    composition.dwStyle = CFS_POINT;
    composition.ptCurrentPos.x = (LONG)((col + gty_app_focused_rect(app).col) * metrics.cell_width);
    composition.ptCurrentPos.y = (LONG)((row + gty_app_focused_rect(app).row) * metrics.cell_height);
    if (!SetCaretPos(composition.ptCurrentPos.x, composition.ptCurrentPos.y)) return GTY_DEPENDENCY_ERROR;
    candidate.dwStyle = CFS_CANDIDATEPOS;
    candidate.ptCurrentPos = composition.ptCurrentPos;
    candidate.ptCurrentPos.y += (LONG)metrics.cell_height;
    ime = ImmGetContext(app->window);
    if (ime == NULL) return GTY_DEPENDENCY_ERROR;
    if (!ImmSetCompositionWindow(ime, &composition)) status = GTY_DEPENDENCY_ERROR;
    if (status == GTY_OK && !ImmSetCandidateWindow(ime, &candidate)) status = GTY_DEPENDENCY_ERROR;
    if (!ImmReleaseContext(app->window, ime) && status == GTY_OK) status = GTY_DEPENDENCY_ERROR;
    return status;
}

static gty_status gty_app_ime_result(gty_app *app) {
    static const gty_win32_ime_result_api native={ImmGetContext,ImmGetCompositionStringW,ImmReleaseContext};
    stl_allocator allocator={app->process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
    gty_owned_bytes text = {0};
    gty_status status=gty_win32_ime_result_read(allocator,&native,app->window,&text);
    if (status == GTY_OK) status = gty_session_preedit(gty_app_active_session(app), vstr_from_buf(NULL, 0u), NULL, 0u, 0u);
    if (status == GTY_OK && text.bytes.data != NULL) {
        status = gty_app_commit(app,text.bytes);
    }
    gty_owned_bytes_destroy(&text);
    return status;
}

static gty_status gty_app_ime_preedit(gty_app *app, WPARAM character, LPARAM flags) {
    wchar_t wide[GTY_PREEDIT_MAX_UNITS]; uint8_t attributes[GTY_PREEDIT_MAX_UNITS];
    size_t units = 0u, caret = 0u; gty_owned_bytes text = {0}; gty_status status = GTY_OK;
    if ((flags & (GCS_COMPSTR | GCS_COMPATTR | GCS_CURSORPOS | GCS_COMPCLAUSE | GCS_DELTASTART)) == 0) {
        if ((flags & CS_INSERTCHAR) == 0) return GTY_OK;
        if (character > 0xffffu) return GTY_INVALID_DATA;
        wide[0] = (wchar_t)character; attributes[0] = ATTR_INPUT;
        units = 1u; caret = (flags & CS_NOMOVECARET) != 0 ? 0u : 1u;
    } else {
        HIMC ime = ImmGetContext(app->window);
        if (ime == NULL) return GTY_DEPENDENCY_ERROR;
        LONG bytes = ImmGetCompositionStringW(ime, GCS_COMPSTR, NULL, 0u);
        if (bytes < 0 || bytes % (LONG)sizeof(wchar_t) != 0) status = GTY_DEPENDENCY_ERROR;
        else if ((size_t)bytes > sizeof(wide)) status = GTY_CAPACITY_EXCEEDED;
        else {
            units = (size_t)bytes / sizeof(wchar_t);
            if (units != 0u) {
                if (ImmGetCompositionStringW(ime, GCS_COMPSTR, wide, (DWORD)bytes) != bytes) status = GTY_DEPENDENCY_ERROR;
                if (status == GTY_OK) {
                    LONG attrs = ImmGetCompositionStringW(ime, GCS_COMPATTR, NULL, 0u);
                    if (attrs < 0) status = GTY_DEPENDENCY_ERROR;
                    else if ((size_t)attrs != units) status = GTY_INVALID_DATA;
                    else if (ImmGetCompositionStringW(ime, GCS_COMPATTR, attributes, (DWORD)units) != attrs)
                        status = GTY_DEPENDENCY_ERROR;
                }
                if (status == GTY_OK) {
                    LONG position = ImmGetCompositionStringW(ime, GCS_CURSORPOS, NULL, 0u);
                    if (position < 0) status = GTY_DEPENDENCY_ERROR;
                    else if ((size_t)position > units) status = GTY_INVALID_DATA;
                    else caret = (size_t)position;
                }
            }
        }
        if (!ImmReleaseContext(app->window, ime) && status == GTY_OK) status = GTY_DEPENDENCY_ERROR;
    }
    if (status == GTY_OK) status = gty_input_text16((stl_allocator){app->process,gty_app_cpu_allocate,gty_app_cpu_deallocate},(const uint16_t *)wide, units, false, &text);
    if (status == GTY_OK) status = gty_session_preedit(gty_app_active_session(app), text.bytes, attributes, units, caret);
    gty_owned_bytes_destroy(&text); return status;
}

static void gty_app_surface_failed(gty_app *app, gty_status status) {
    gty_app_input_result(app, status);
    if (app->render_thread != NULL && gty_render_thread_stop(app->render_thread) != GTY_OK) abort();
}

static uint32_t gty_app_tab_height(gty_app *app, size_t count) {
    return count != 0u ? (uint32_t)MulDiv(GTY_APP_TAB_STRIP_DIP, (int)GetDpiForWindow(app->window), 96) : 0u;
}

static gty_status gty_app_tab_layout(gty_app *app) {
    RECT client;
    uint32_t height = gty_app_tab_height(app, app->tab_set.model.count);
    if (app->tab_control == NULL) return GTY_OK;
    gty_status status = gty_app_cancel_tab_drag(app);
    if (status != GTY_OK) return status;
    if (!GetClientRect(app->window, &client)) return GTY_DEPENDENCY_ERROR;
    UINT dpi = GetDpiForWindow(app->window);
    int width = MulDiv(GTY_APP_TAB_WIDTH_DIP,(int)dpi,96), item_height = MulDiv(GTY_APP_TAB_ITEM_HEIGHT_DIP,(int)dpi,96);
    if (dpi == 0u || width <= 0 || width > USHRT_MAX || item_height <= 0 || item_height > USHRT_MAX)
        return GTY_DEPENDENCY_ERROR;
    (void)SendMessageW(app->tab_control,TCM_SETITEMSIZE,0u,MAKELPARAM(width,item_height));
    if (!MoveWindow(app->tab_control, 0, client.bottom > (LONG)height ? client.bottom - (LONG)height : 0,
        client.right, (int)height, TRUE)) return GTY_DEPENDENCY_ERROR;
    (void)ShowWindow(app->tab_control, height != 0u ? SW_SHOWNA : SW_HIDE);
    return GTY_OK;
}


static gty_status gty_app_project_tab(const gty_app_tab *tab, uint32_t cols, uint32_t rows,
                                      bool full, gty_render_layout *out) {
    if (tab == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    uint32_t mask;
    gty_status status = gty_tab_topology_validate(&tab->topology, &mask);
    if (status != GTY_OK) return status;
    /* Validate all native bindings, including panes hidden by zoom. A session
     * has exactly one owner slot and cannot be aliased into another leaf. */
    for (uint32_t i = 0u; i < GTY_SPLIT_MAX_PANES; ++i) {
        if ((tab->owners[i] != NULL) != ((mask & (UINT32_C(1) << i)) != 0u)) return GTY_INVALID_STATE;
        if (tab->owners[i] != NULL) for (uint32_t j = 0u; j < i; ++j)
            if (gty_session_io(tab->owners[j]) == gty_session_io(tab->owners[i])) return GTY_INVALID_STATE;
    }
    gty_tab_projection projection;
    status = gty_tab_topology_project(&tab->topology, cols, rows, full, &projection);
    if (status != GTY_OK) return status;
    if ((size_t)projection.cols * projection.rows > GTY_GL_MAX_GRID_CELLS) return GTY_CAPACITY_EXCEEDED;
    gty_render_layout result = {.cols = projection.cols, .rows = projection.rows,
        .count = projection.count, .focused = projection.focused};
    for (uint32_t i = 0u; i < projection.count; ++i) {
        const gty_pane_rect *r = &projection.panes[i];
        result.panes[i] = (gty_render_pane){gty_session_io(tab->owners[r->pane]), r->col, r->row, r->cols, r->rows};
    }
    *out = result; return GTY_OK;
}

static gty_status gty_app_make_layout(const gty_app_tab *tab, uint32_t cols, uint32_t rows,
                                      gty_render_layout *out) {
    return gty_app_project_tab(tab, cols, rows, false, out);
}

static gty_status gty_app_pane_order(const gty_app_tab *tab, gty_render_layout *out) {
    return gty_app_project_tab(tab, 1u, 1u, true, out);
}

static void gty_app_geometry(gty_app *app, const gty_render_layout *layout) {
    app->render_layout = *layout;
    app->cols = layout->panes[layout->focused].cols;
    app->rows = layout->panes[layout->focused].rows;
}

static gty_status gty_app_resize_theme(gty_app *app, uint32_t width, uint32_t height,
    gty_font *replacement, const gty_config *settings, const gty_render_theme *theme) {
    if (app->tab_transfer_active) return GTY_INVALID_STATE;
    if (theme != NULL && replacement == NULL) return GTY_INVALID_ARGUMENT;
    gty_font *font = replacement != NULL ? replacement : app->font;
    gty_font_metrics metrics;
    gty_status metric_status = gty_font_get_metrics(font, &metrics);
    if (metric_status != GTY_OK) return metric_status;
    gty_gl_renderer_config config = {0};
    gty_gl_renderer *candidate = NULL;
    gty_render_thread_backend backend;
    gty_render_layout layout;
    gty_status status;
    uint32_t tab_height = gty_app_tab_height(app, app->tab_set.model.count);
    uint32_t cols = width / metrics.cell_width;
    uint32_t rows = (height > tab_height ? height - tab_height : 0u) / metrics.cell_height;
    uint64_t after_frame;
    gty_status close_status = gty_app_close_links(app);
    if (close_status != GTY_OK) return close_status;
    gty_app_cancel_divider(app);
    status = gty_app_tab_layout(app);
    if (status != GTY_OK) return status;
    if (cols == 0u) cols = 1u;
    if (rows == 0u) rows = 1u;
    if (replacement == NULL && cols == (app->render_layout.count ? app->render_layout.cols : app->cols) &&
        rows == (app->render_layout.count ? app->render_layout.rows : app->rows))
        return gty_render_thread_request_frame(app->render_thread, &after_frame);
    if (cols > 4096u || rows > 4096u || (size_t)cols * rows > GTY_GL_MAX_GRID_CELLS)
        return GTY_CAPACITY_EXCEEDED;
    status = gty_app_make_layout(&app->tab_set.items[gty_app_active_tab(app)], cols, rows, &layout);
    if (status != GTY_OK) return status;
    if (app->selection_capture && GetCapture() == app->window) (void)ReleaseCapture();
    if (replacement == NULL) {
        status = gty_render_thread_set_layout(app->render_thread, &layout, NULL, &after_frame);
        if (status != GTY_OK) { gty_app_surface_failed(app, status); return status; }
    } else {
        config.native_window = app->window;
        config.gpu_budget = &app->process->gpu_budget;
        config.allocator=(stl_allocator){app->process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
        config.cols = layout.cols;
        config.rows = layout.rows;
        config.font = font;
        config.show_cursor = true;
        config.min_contrast = settings->renderer.min_contrast;
        config.linear_correction = settings->renderer.linear_correction;
        config.background_transparency = 1.f-settings->window.opacity;
        config.continuous_frames = !settings->renderer.damage_driven;
        config.cursor_blink_interval_ms = (uint32_t)settings->cursor.blink_interval_ms;
        config.cursor_color = settings->colors.cursor;
        config.cursor_text_color = settings->colors.cursor_text;
        status = gty_app_render_factory_create(&app->services.renderers, &config, &candidate);
        if (status != GTY_OK) return status;
        backend = gty_gl_renderer_backend(candidate);
        status = theme != NULL ?
            gty_render_thread_set_layout_theme(app->render_thread,&layout,&backend,theme,&after_frame) :
            gty_render_thread_set_layout(app->render_thread, &layout, &backend, &after_frame);
        if (status != GTY_OK) {
            gty_app_surface_failed(app, status);
            (void)gty_gl_renderer_destroy(candidate); return status;
        }
        (void)gty_gl_renderer_destroy(candidate);
        gty_font_destroy(app->font);
        app->font = replacement;
    }
    gty_app_geometry(app, &layout);
    /* Frames remain monotonic across surface changes on the same worker. */
    status = gty_render_thread_wait_presented(app->render_thread, after_frame,
        (uint32_t)settings->surface.resize_wait_ms);
    if (status != GTY_OK) gty_app_surface_failed(app, status);
    return status;
}

static gty_status gty_app_resize(gty_app *app, uint32_t width, uint32_t height,
    gty_font *replacement, const gty_config *settings) {
    return gty_app_resize_theme(app,width,height,replacement,settings,NULL);
}

/* Exact selected allocation, bounded by the already admitted window topology.
 * The sole GUI owner pins Sessions and excludes topology retirement through the
 * call. The synchronous request ends the temporary array borrow on all paths. */
static gty_status gty_app_theme_sources(gty_app *app, stl_allocator allocator,
    gty_termio ***out_sources, size_t *out_count, size_t *out_bytes) {
    size_t count = 0u;
    for (size_t t = 0u; t < app->tab_set.model.count; ++t)
        for (size_t p = 0u; p < GTY_SPLIT_MAX_PANES; ++p) if (app->tab_set.items[t].owners[p] != NULL) {
            if (count == SIZE_MAX) return GTY_CAPACITY_EXCEEDED;
            ++count;
        }
    if (count == 0u) return GTY_INVALID_STATE;
    void *storage = NULL; size_t bytes = 0u;
    gty_status status = gty_array_allocate(allocator,count,sizeof(gty_termio *),&storage,&bytes);
    if (status != GTY_OK) return status;
    gty_termio **sources = storage; size_t i = 0u;
    for (size_t t = 0u; t < app->tab_set.model.count; ++t)
        for (size_t p = 0u; p < GTY_SPLIT_MAX_PANES; ++p) if (app->tab_set.items[t].owners[p] != NULL)
            sources[i++] = gty_session_io(app->tab_set.items[t].owners[p]);
    *out_sources = sources; *out_count = count; *out_bytes = bytes;
    return GTY_OK;
}

/* Resolve only against the explicitly owning file; no search or alternate path.
 * Salts filesystem calls use selected caller storage at the OS boundary. */
static gty_status gty_app_profile_launch(stl_allocator allocator,gty_app *app,size_t index,gty_app_launch *out) {
    if (!gty_allocator_valid(allocator) || out==NULL) return GTY_INVALID_ARGUMENT;
    if (!gty_app_launch_empty(out)) return GTY_INVALID_STATE;
    const gty_profile_config *profile;
    gty_status status = gty_config_profile_at(app->config_source, index, &profile);
    if (status != GTY_OK) return status;
    gty_app_launch launch = {0};
    status=gty_owned_bytes_copy(allocator,profile->id,GTY_PROFILE_MAX_ID_BYTES,&launch.id);
    if (status==GTY_OK) status=gty_owned_bytes_copy(allocator,profile->command,INT_MAX,&launch.command);
    if (status==GTY_OK) status=gty_owned_bytes_copy(allocator,profile->title,GTY_PROFILE_MAX_TITLE_BYTES,&launch.title);
    if (status==GTY_OK) status=gty_app_owned_path(allocator,profile->directory,vstr_from_cstr(profile->directory_origin),&launch.directory);
    if (status != GTY_OK) { gty_app_launch_destroy(&launch); return status; }
    *out = launch; return GTY_OK;
}
static gty_status gty_app_initial_launch(stl_allocator allocator,gty_app *app,gty_app_launch *out) {
    if (!gty_allocator_valid(allocator) || out==NULL) return GTY_INVALID_ARGUMENT;
    if (!gty_app_launch_empty(out)) return GTY_INVALID_STATE;
    if (app->startup_profile.bytes.data != NULL) {
        for (size_t i = 0u; i < gty_config_profile_count(app->config_source); ++i) {
            const gty_profile_config *profile;
            gty_status status = gty_config_profile_at(app->config_source, i, &profile);
            if (status != GTY_OK) return status;
            if (vstr_ieq(profile->id, app->startup_profile.bytes)) return gty_app_profile_launch(allocator,app,i,out);
        }
        gty_config_diagnostic_destroy(&app->config_error);
        gty_owned_bytes token={0};
        stl_allocator retained=gty_app_retained_allocator(app->process);
        gty_status prepared=gty_win32_text_allocate(retained,sizeof("profile.")-1u,&app->startup_profile.bytes,1u,
            GTY_CONFIG_MAX_SOURCE_BYTES,&token);
        if (prepared==GTY_OK) prepared=gty_win32_text_complete(&token,fmt((char *)token.bytes.data,token.bytes.len+1u,"profile.{}",app->startup_profile.bytes));
        if (prepared!=GTY_OK) { app->config_error.status=prepared; return prepared; }
        const gty_config_diagnostic input={.status=GTY_INVALID_DATA,.kind=GTY_CONFIG_ERROR_INVALID_VALUE,
            .path=app->config_path.bytes,.token=token.bytes};
        gty_status copied=gty_config_diagnostic_copy(gty_app_retained_allocator(app->process),&input,&app->config_error);
        gty_owned_bytes_destroy(&token);
        if (copied!=GTY_OK) { app->config_error.status=copied; return copied; }
        return GTY_INVALID_DATA;
    }
    if (app->command.bytes.len==0u) return GTY_INVALID_STATE;
    return gty_owned_bytes_copy(allocator,app->command.bytes,INT_MAX,&out->command);
}

static gty_status gty_app_select_startup(gty_app *app) {
    if (app->command_explicit) return app->command.bytes.data != NULL ? GTY_OK : GTY_INVALID_STATE;
    if (app->startup_profile.bytes.data == NULL && app->config.app.default_profile.len != 0u) {
        gty_status status=gty_app_option_set(gty_app_retained_allocator(app->process),
            app->config.app.default_profile,32u,&app->startup_profile);
        if (status!=GTY_OK) return status;
    }
    if (app->startup_profile.bytes.data != NULL) {
        gty_app_launch selected = {0};
        gty_status status = gty_app_initial_launch(gty_app_retained_allocator(app->process),app,&selected);
        if (status != GTY_OK) return status;
        gty_owned_bytes_destroy(&app->command); app->command=selected.command;
        selected.command=(gty_owned_bytes){0};
        gty_app_launch_destroy(&selected);
        return GTY_OK;
    }
    if (app->config.app.command.len == 0u) {
        gty_config_diagnostic_destroy(&app->config_error);
        const gty_config_diagnostic input={.status=GTY_INVALID_DATA,.kind=GTY_CONFIG_ERROR_REQUIRED,
            .path=app->config_path.bytes,.token=vstr_from_cstr("app.command or app.default_profile")};
        gty_status copied=gty_config_diagnostic_copy(gty_app_retained_allocator(app->process),&input,&app->config_error);
        if (copied!=GTY_OK) { app->config_error.status=copied; return copied; }
        return GTY_INVALID_DATA;
    }
    return gty_app_option_set(gty_app_retained_allocator(app->process),app->config.app.command,INT_MAX,&app->command);
}

static gty_status gty_app_key_path(const gty_app *app, const gty_config *config,
    const gty_config_source *source, gty_owned_bytes *out) {
    if (out==NULL) return GTY_INVALID_ARGUMENT;
    if (!gty_owned_bytes_empty(out)) return GTY_INVALID_STATE;
    if (app->keybinds_explicit) {
        if (app->keybind_path.bytes.data == NULL) return GTY_INVALID_STATE;
        return gty_owned_bytes_copy(gty_app_retained_allocator(app->process),app->keybind_path.bytes,GTY_CONFIG_MAX_PATH_BYTES,out);
    }
    if (config->app.keybinds.len == 0u) return GTY_OK;
    const char *origin = gty_config_keybinds_origin(source);
    if (origin == NULL) return GTY_INVALID_STATE;
    return gty_app_owned_path(gty_app_retained_allocator(app->process),config->app.keybinds,vstr_from_cstr(origin),out);
}

static gty_status gty_app_load_font(gty_app *app, const gty_config *settings,
    const gty_config_source *source, UINT dpi, gty_font **out_font) {
    if (out_font == NULL) return GTY_INVALID_ARGUMENT;
    *out_font = NULL;
    stl_allocator allocator = {app->process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
    gty_app_font_assets assets = {0};
    gty_status status = gty_app_font_prepare(allocator,settings,source,dpi,&assets);
    if (status == GTY_OK) status = gty_app_font_factory_create(&app->services.fonts,&assets.request,out_font);
    gty_app_font_assets_destroy(&assets); return status;
}

static gty_status gty_app_dpi_changed(gty_app *app, UINT dpi, const RECT *suggested) {
    gty_font *font = NULL;
    gty_status status = gty_app_load_font(app, &app->config, app->config_source, dpi, &font);
    RECT client;
    if (status != GTY_OK) return status;
    app->applying_dpi = true;
    if (!SetWindowPos(app->window, NULL, suggested->left, suggested->top,
        suggested->right - suggested->left, suggested->bottom - suggested->top,
        SWP_NOZORDER | SWP_NOACTIVATE) || !GetClientRect(app->window, &client)) {
        app->applying_dpi = false;
        gty_font_destroy(font);
        return GTY_DEPENDENCY_ERROR;
    }
    status = gty_app_resize(app, (uint32_t)client.right, (uint32_t)client.bottom, font, &app->config);
    if (app->font != font) gty_font_destroy(font);
    app->applying_dpi = false;
    return status;
}

static gty_status gty_app_config_title(gty_app *app, const char *reason, size_t line) {
    char title[192]; /* Bounded Win32 title boundary; contains no borrowed input. */
    int length;
    /* fmt returns characters written, not the required length on truncation.
     * Bound the variable input before formatting; fixed text + 20-digit line
     * + the admitted reason fit this buffer including its terminator. */
    if (reason != NULL && strnlen(reason, GTY_APP_MAX_CONFIG_REASON_BYTES + 1u) > GTY_APP_MAX_CONFIG_REASON_BYTES)
        return GTY_CAPACITY_EXCEEDED;
    if (reason == NULL)
        length = fmt(title, sizeof(title), "ClearTTY | config generation {}", app->config.generation);
    else if (line != 0u)
        length = fmt(title, sizeof(title), "ClearTTY | config reload failed: {} (line {})", reason, line);
    else length = fmt(title, sizeof(title), "ClearTTY | config reload failed: {}", reason);
    if (length <= 0 || (size_t)length >= sizeof(title)) return GTY_CAPACITY_EXCEEDED;
    if (!IsWindow(app->window)) return GTY_INVALID_STATE;
    return SetWindowTextA(app->window, title) ? GTY_OK : GTY_DEPENDENCY_ERROR;
}

static gty_status gty_app_set_title(gty_app *app, bool force, vstr custom) {
    char utf8[GTY_VT_MAX_TITLE_BYTES + 1]; /* Bounded Win32 conversion boundary. */
    wchar_t wide[GTY_VT_MAX_TITLE_BYTES + 1];
    size_t length;
    uint64_t generation;
    int units;
    gty_status status = gty_session_copy_title(gty_app_active_session(app), utf8, sizeof(utf8), &length, &generation);
    if (status != GTY_OK) return status;
    if (!force && (generation == 0u || generation == app->title_generation)) return GTY_OK;
    vstr display = custom.len != 0u ? custom : vstr_from_buf(utf8, length);
    if (display.len == 0u) {
        if (!SetWindowTextW(app->window, L"ClearTTY")) return GTY_DEPENDENCY_ERROR;
    } else {
        units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, display.data, (int)display.len,
            wide, GTY_VT_MAX_TITLE_BYTES);
        if (units <= 0) return GTY_INVALID_DATA;
        wide[units] = L'\0';
        if (!SetWindowTextW(app->window, wide)) return GTY_DEPENDENCY_ERROR;
    }
    app->title_generation = generation;
    return GTY_OK;
}

static gty_status gty_app_title(gty_app *app, bool force) {
    size_t index = gty_app_active_tab(app);
    if (index == SIZE_MAX) return GTY_INVALID_STATE;
    vstr name = app->tab_set.items[index].name.bytes;
    return gty_app_set_title(app, force, name);
}

static gty_status gty_app_read_keys(stl_allocator allocator, const char *path, gty_keybind_table *out_keys);
#include "app_theme.h"
#include "app_appearance.h"
#include "app_watch.h"

static gty_status gty_app_reload_config_impl(void *context) {
    gty_app *app = context;
    if (app->profile_dialog != NULL || app->links_dialog != NULL) return GTY_INVALID_STATE;
    gty_config_source *source = NULL;
    gty_config candidate;
    gty_keybind_table keys;
    gty_owned_bytes key_path = {0};
    gty_status status;
    vstr restart_field = {0};
    if (app->config_path.bytes.data == NULL || app->render_thread == NULL) {
        gty_app_config_title(app, "requires --config file", 0u);
        return GTY_INVALID_STATE;
    }
    if (IsIconic(app->window)) {
        gty_app_config_title(app, "restore the window before reload", 0u);
        return GTY_INVALID_STATE;
    }
    if (app->config.generation == INT_MAX) {
        gty_app_config_title(app, "generation limit", 0u);
        return GTY_CAPACITY_EXCEEDED;
    }
    stl_allocator allocator = {app->process, gty_app_cpu_allocate, gty_app_cpu_deallocate};
    gty_config_diagnostic_destroy(&app->config_error);
    status = gty_config_load(allocator,gty_app_retained_allocator(app->process),app->config_path.bytes, app->config.generation + 1,
        gty_app_config_reader, &allocator, &candidate, &source, &app->config_error);
    if (status != GTY_OK) {
        gty_app_config_title(app, "invalid config", app->config_error.line);
        return status;
    }
    bool system_dark;
    app->system_theme_pending = false;
    status = gty_app_resolve_theme(&candidate,source,&system_dark);
    if (status != GTY_OK) {
        (void)gty_app_config_title(app,"system theme admission failed",0u);
        gty_config_source_destroy(source); return status;
    }
    status = gty_config_check_reload(&app->config, &candidate, &restart_field);
    if (status != GTY_OK) {
        gty_app_config_title(app, "restart required for startup-only settings", 0u);
        gty_config_source_destroy(source);
        return status;
    }
    status=gty_app_hint_rules_admit(allocator,source,&restart_field);
    if(status!=GTY_OK) {
        (void)gty_app_config_title(app,"invalid hint executable",0u);gty_config_source_destroy(source);return status;
    }
    status = gty_keybind_table_init(&keys, gty_app_default_bindings,
        sizeof(gty_app_default_bindings)/sizeof(gty_app_default_bindings[0]));
    if (status == GTY_OK) status = gty_app_key_path(app, &candidate, source, &key_path);
    bool watch_changed = false, watch_failed = false;
    if (status == GTY_OK) {
        status = gty_app_build_watch(app,&candidate,source,key_path.bytes.data,false,&app->watch_candidate,&watch_changed);
        watch_failed = status != GTY_OK;
    }
    if (status == GTY_OK && key_path.bytes.data != NULL) status = candidate.app.watch_config ?
        gty_app_watch_keys(app->watch_candidate,source,&keys) : gty_app_read_keys(allocator, key_path.bytes.data, &keys);
    if (status != GTY_OK) {
        gty_app_config_title(app, watch_failed ? "configuration watch admission failed" :
            status == GTY_IO_ERROR ? "cannot read keybinds" : "invalid keybinds", 0u);
        (void)gty_file_watch_close(&app->watch_candidate);
        gty_owned_bytes_destroy(&key_path); gty_config_source_destroy(source); return status;
    }
    gty_app_frame_plan appearance;
    status = gty_app_appearance_prepare(app,&candidate,&appearance);
    bool appearance_refused = status != GTY_OK;
    if (status == GTY_OK) status = gty_app_apply_config_resources(app,&candidate,source,false);
    if (status == GTY_OK) status = gty_app_appearance_commit(app,&candidate,&appearance,app->backdrop_pending);
    if (status == GTY_OK) status = gty_file_watch_close(&app->config_watch);
    /* Publish only after resource acknowledgement and presentation. Any failure
     * propagates to shutdown; already adopted resources retain their owner. */
    if (status == GTY_OK) {
        app->config = candidate;
        app->system_dark = system_dark;
        app->config_watch = app->watch_candidate; app->watch_candidate = NULL;
        app->watch_state = (gty_config_watch_state){0}; app->watch_initial_change = watch_changed;
        app->config_from_snapshot = false;
        gty_config_source_destroy(app->config_source);
        app->config_source = source; source = NULL;
        app->input.keys = keys;
        app->input.prefix_pending = false;
        gty_owned_bytes_destroy(&app->keybind_path); app->keybind_path = key_path; key_path = (gty_owned_bytes){0};
        status = gty_app_config_title(app, NULL, 0u);
        if (status == GTY_OK) status = gty_app_appearance_flush_dpi(app);
    } else gty_app_config_title(app, appearance_refused ? "requested window appearance unavailable" : gty_status_string(status), 0u);
    gty_config_source_destroy(source);
    gty_owned_bytes_destroy(&key_path);
    gty_status watch_cleanup = gty_file_watch_close(&app->watch_candidate);
    if (status == GTY_OK) status = watch_cleanup;
    return status;
}

static gty_status gty_app_reload_config(void *context) {
    gty_app *app = context;
    if (app->config_reloading || app->native_sizing || app->native_menu_loop || app->applying_appearance) return GTY_INVALID_STATE;
    app->config_reloading = true;
    gty_status status = gty_app_reload_config_impl(context);
    app->config_reloading = false;
    return status;
}

static gty_status gty_app_watch_tick(gty_app *app) {
    if (app->lifecycle.stopping || app->lifecycle.failure != GTY_OK || !app->config.app.watch_config) return GTY_OK;
    if (app->config_watch == NULL) return GTY_INVALID_STATE;
    bool changed = false, reload = false;
    gty_status status = gty_file_watch_poll(app->config_watch,&changed);
    bool eligible = gty_app_config_eligible(app);
    if (status == GTY_OK) status = gty_config_watch_tick(&app->watch_state,GetTickCount64(),
        (uint32_t)app->config.app.watch_debounce_ms,changed || app->watch_initial_change,eligible,&reload);
    if (status == GTY_OK) {
        if (reload) {
            bool relevant = app->watch_initial_change;
            if (!relevant) status = gty_file_watch_refresh(app->config_watch,&relevant);
            if (status == GTY_OK) {
                app->watch_initial_change = false;
                if (relevant) status = gty_app_reload_config(app);
            }
        }
    }
    if (status != GTY_OK) (void)gty_app_config_title(app,"configuration watch failed",app->config_error.line);
    return status;
}

static gty_status gty_app_selection_point(gty_app *app, LPARAM point, uint32_t *row, uint32_t *col) {
    gty_font_metrics metrics;
    gty_status status = gty_font_get_metrics(app->font, &metrics);
    if (status != GTY_OK) return status;
    int x = GET_X_LPARAM(point), y = GET_Y_LPARAM(point);
    gty_render_pane pane = gty_app_focused_rect(app);
    x -= (int)(pane.col * metrics.cell_width); y -= (int)(pane.row * metrics.cell_height);
    *row = y <= 0 ? 0u : (uint32_t)y / metrics.cell_height;
    *col = x <= 0 ? 0u : (uint32_t)x / metrics.cell_width;
    if (*row >= app->rows) *row = app->rows - 1u;
    if (*col >= app->cols) *col = app->cols - 1u;
    return GTY_OK;
}

/* Strict pane-local hit testing: padding/separators never clamp to a URL cell. */
static gty_status gty_app_link_point(gty_app *app, LPARAM point, uint32_t *row, uint32_t *col, bool *hit) {
    gty_font_metrics metrics;
    gty_status status = gty_font_get_metrics(app->font, &metrics);
    if (status != GTY_OK) return status;
    gty_render_pane pane = gty_app_focused_rect(app);
    int x = GET_X_LPARAM(point), y = GET_Y_LPARAM(point);
    uint32_t r, c;
    *hit = false;
    if (x < 0 || y < 0) return GTY_OK;
    r = (uint32_t)y / metrics.cell_height; c = (uint32_t)x / metrics.cell_width;
    if (r < pane.row || r - pane.row >= pane.rows || c < pane.col || c - pane.col >= pane.cols) return GTY_OK;
    *row = r - pane.row; *col = c - pane.col;
    *hit = true;
    return GTY_OK;
}

static gty_status gty_app_link_tip(gty_app *app, const char *uri, size_t length, LPARAM point) {
    wchar_t text[GTY_LINK_MAX_BYTES + 1];
    POINT position = {GET_X_LPARAM(point), GET_Y_LPARAM(point)};
    TRACKMOUSEEVENT tracking = {sizeof(tracking), TME_LEAVE, app->window, 0u};
    int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, uri, (int)length,
        text, GTY_LINK_MAX_BYTES);
    bool text_changed;
    if (units <= 0) return GTY_INVALID_DATA;
    text[units] = L'\0';
    text_changed = wcscmp(text, app->link_tip_text) != 0;
    if (text_changed) memcpy(app->link_tip_text, text, ((size_t)units + 1u) * sizeof(wchar_t));
    if (app->link_tooltip == NULL) {
        app->link_tooltip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, NULL,
            WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, CW_USEDEFAULT, CW_USEDEFAULT,
            CW_USEDEFAULT, CW_USEDEFAULT, app->window, NULL, GetModuleHandleW(NULL), NULL);
        if (app->link_tooltip == NULL) return GTY_DEPENDENCY_ERROR;
        app->link_tool = (TOOLINFOW){0};
        /* The unthemed common-control ABI accepts the V2 prefix, excluding the
         * newer reserved tail. All fields used here are within that prefix. */
        app->link_tool.cbSize = TTTOOLINFOW_V2_SIZE;
        app->link_tool.uFlags = TTF_IDISHWND | TTF_TRACK | TTF_ABSOLUTE;
        app->link_tool.hwnd = app->window; app->link_tool.uId = (UINT_PTR)app->window;
        app->link_tool.lpszText = app->link_tip_text;
        if (!SendMessageW(app->link_tooltip, TTM_ADDTOOLW, 0u, (LPARAM)&app->link_tool)) {
            (void)DestroyWindow(app->link_tooltip); app->link_tooltip = NULL;
            return GTY_DEPENDENCY_ERROR;
        }
        (void)SendMessageW(app->link_tooltip, TTM_SETMAXTIPWIDTH, 0u,
            (LPARAM)MulDiv(460, (int)GetDpiForWindow(app->window), 96));
    }
    if (!ClientToScreen(app->window, &position) || !TrackMouseEvent(&tracking)) return GTY_DEPENDENCY_ERROR;
    position.x += 12; position.y += 20;
    /* Tooltip display can itself generate WM_MOUSEMOVE. Repeated stationary
     * notifications must not continuously update/relayout identical text. */
    if (text_changed) (void)SendMessageW(app->link_tooltip, TTM_UPDATETIPTEXTW, 0u, (LPARAM)&app->link_tool);
    if (!IsWindowVisible(app->link_tooltip) || position.x != app->link_tip_point.x || position.y != app->link_tip_point.y) {
        app->link_tip_point = position;
        (void)SendMessageW(app->link_tooltip, TTM_TRACKPOSITION, 0u, MAKELPARAM(position.x, position.y));
        (void)SendMessageW(app->link_tooltip, TTM_TRACKACTIVATE, TRUE, (LPARAM)&app->link_tool);
    }
    return GTY_OK;
}

static gty_status gty_app_link_cursor(bool hand) {
    HCURSOR cursor = LoadCursorW(NULL, MAKEINTRESOURCEW(hand ? 32649 : 32513));
    if (cursor == NULL) return GTY_DEPENDENCY_ERROR;
    (void)SetCursor(cursor);
    return GTY_OK;
}

static bool gty_app_link_source_current(const gty_app *app, gty_session_token token) {
    gty_session_token active = gty_session_identity(gty_app_active_session(app));
    return token.id != 0u && token.id == active.id && token.registry == active.registry;
}
static gty_status gty_app_link_mouse(gty_app *app, UINT message, WPARAM wparam, LPARAM point, bool *handled) {
    char uri[GTY_LINK_MAX_BYTES + 1];
    uint32_t row = 0u, col = 0u;
    uint64_t generation = 0u;
    size_t length = 0u;
    gty_status status;
    bool point_hit;
    bool control = (wparam & (MK_CONTROL | MK_SHIFT)) == MK_CONTROL;
    *handled = false;
    if (message == WM_LBUTTONDOWN && !app->link_capture) app->link_release = false;
    if (message == WM_LBUTTONUP && app->link_release && !app->link_capture) {
        app->link_release = false; *handled = true; return GTY_OK;
    }
    if (message == WM_SETCURSOR && app->link_hand && LOWORD(point) == HTCLIENT) {
        *handled = true;
        return gty_app_link_cursor(true);
    }
    if (app->link_capture) {
        if (message < WM_MOUSEFIRST || message > WM_MOUSELAST) return GTY_OK;
        *handled = true;
        if (message != WM_MOUSEMOVE && message != WM_LBUTTONUP) return GTY_OK;
        if (GetCapture() != app->window || !control || !gty_app_link_source_current(app, app->link_source)) {
            gty_link_uri_destroy(&app->link_uri);
        } else {
            status = gty_app_link_point(app, point, &row, &col, &point_hit);
            if (status != GTY_OK) return status;
            if (!point_hit || row != app->link_row || col != app->link_col) {
                gty_link_uri_destroy(&app->link_uri);
            }
        }
        if (message == WM_MOUSEMOVE && (wparam & MK_LBUTTON) == 0u) {
            gty_app_cancel_link(app); return GTY_OK;
        }
        if (message == WM_LBUTTONUP) {
            gty_link_uri opening = {0};
            status = GTY_OK;
            if (app->link_uri.uri.data != NULL) {
                status = gty_session_link_take(gty_app_active_session(app), row, col,
                    app->link_generation, &app->link_uri, &opening);
            }
            app->link_release = false;
            gty_app_cancel_link(app);
            /* Shell execution may pump messages. Local ownership survives GUI shutdown. */
            if (opening.uri.data != NULL) status = gty_hyperlink_open(opening.uri,
                app->window, gty_win32_open_uri);
            gty_link_uri_destroy(&opening);
            return status;
        }
        return GTY_OK;
    }
    if (message != WM_MOUSEMOVE && message != WM_LBUTTONDOWN) return GTY_OK;
    if (app->termio == NULL || app->lifecycle.stopping || app->input.composing || app->selection_capture ||
        app->mouse_capture || app->divider_capture || app->palette_dialog != NULL || !control) {
        gty_app_cancel_link(app); return GTY_OK;
    }
    status = gty_app_link_point(app, point, &row, &col, &point_hit);
    if (status != GTY_OK) return status;
    if (!point_hit) { gty_app_cancel_link(app); return GTY_OK; }
    status = gty_session_copy_hyperlink(gty_app_active_session(app), row, col, uri, sizeof(uri), &length, &generation);
    if (status != GTY_OK) return status;
    if (length == 0u) {
        gty_app_cancel_link(app);
        return message == WM_MOUSEMOVE ? gty_app_link_cursor(false) : GTY_OK;
    }
    if (message == WM_LBUTTONDOWN) {
        gty_link_uri pending = {0};
        gty_session_token source = gty_session_identity(gty_app_active_session(app));
        /* Ctrl clicks on disallowed schemes are consumed, never sent to Shell. */
        *handled = true;
        app->link_release = true;
        gty_app_cancel_link(app);
        if (!gty_hyperlink_uri_allowed(vstr_from_buf(uri, length))) return GTY_OK;
        status = gty_link_uri_copy(gty_app_retained_allocator(app->process),vstr_from_buf(uri,length),&pending);
        if (status != GTY_OK) return status;
        app->input.high_surrogate = 0u;
        (void)SetFocus(app->window);
        (void)SetCapture(app->window);
        if (GetCapture() != app->window || app->lifecycle.stopping || app->input.composing || !gty_app_link_source_current(app, source)) {
            gty_link_uri_destroy(&pending);
            if (GetCapture() == app->window) (void)ReleaseCapture();
            return GTY_DEPENDENCY_ERROR;
        }
        /* Focus/capture may synchronously dispatch cancellation messages. Keep
         * the new URI local until acquisition succeeds, then publish together. */
        gty_app_cancel_link(app);
        if (GetCapture() != app->window) { gty_link_uri_destroy(&pending); return GTY_DEPENDENCY_ERROR; }
        app->link_uri = pending; pending = (gty_link_uri){0};
        app->link_source = source; app->link_row = row; app->link_col = col;
        app->link_generation = generation;
        app->link_capture = true;
    } else {
        app->link_source = gty_session_identity(gty_app_active_session(app)); app->link_row = row; app->link_col = col;
        app->link_generation = generation;
        app->link_hand = gty_hyperlink_uri_allowed(vstr_from_buf(uri, length));
        status = gty_app_link_tip(app, uri, length, point);
        if (status == GTY_OK) status = gty_app_link_cursor(app->link_hand);
        if (status != GTY_OK) gty_app_cancel_link(app);
    }
    return status;
}

static bool gty_app_link_modifier_key(WPARAM key) {
    return key == VK_CONTROL || key == VK_LCONTROL || key == VK_RCONTROL ||
        key == VK_SHIFT || key == VK_LSHIFT || key == VK_RSHIFT;
}

static gty_status gty_app_link_modifier(gty_app *app, WPARAM key, bool down) {
    bool shift = key == VK_SHIFT || key == VK_LSHIFT || key == VK_RSHIFT;
    bool inside, handled;
    int x, y;
    gty_status status;
    if ((shift && down) || (!shift && !down)) {
        bool hand = app->link_hand;
        gty_app_cancel_link(app);
        if (!hand) return GTY_OK;
        status = gty_win32_link_pointer(app->window, &x, &y, &inside);
        return status != GTY_OK || !inside ? status : gty_app_link_cursor(false);
    }
    if (app->link_capture || app->divider_capture || app->selection_capture || app->mouse_capture ||
        app->palette_dialog != NULL || app->input.composing || app->lifecycle.stopping || app->font == NULL) return GTY_OK;
    if ((shift && (GetKeyState(VK_CONTROL) & 0x8000) == 0) ||
        (!shift && (GetKeyState(VK_SHIFT) & 0x8000) != 0)) return GTY_OK;
    status = gty_win32_link_pointer(app->window, &x, &y, &inside);
    if (status != GTY_OK) return status;
    if (!inside) { gty_app_cancel_link(app); return GTY_OK; }
    return gty_app_link_mouse(app, WM_MOUSEMOVE, MK_CONTROL, MAKELPARAM(x, y), &handled);
}

static bool gty_app_selection_near(const gty_app *app, LPARAM point) {
    int dx = GET_X_LPARAM(point) - app->selection_click_point.x;
    int dy = GET_Y_LPARAM(point) - app->selection_click_point.y;
    return abs(dx) * 2 <= GetSystemMetrics(SM_CXDOUBLECLK) &&
        abs(dy) * 2 <= GetSystemMetrics(SM_CYDOUBLECLK);
}

static gty_status gty_app_selection_press(gty_app *app, WPARAM mods, LPARAM point, bool double_click) {
    uint32_t row, col;
    gty_session *source = gty_app_active_session(app);
    DWORD now = (DWORD)GetMessageTime(); /* Input timestamps survive a busy GUI queue. */
    gty_selection_unit unit = double_click ? GTY_SELECT_WORD : GTY_SELECT_CHARACTER;
    gty_status status;
    if ((mods & (MK_CONTROL | MK_SHIFT)) == (MK_CONTROL | MK_SHIFT)) unit = GTY_SELECT_RECTANGLE;
    if (unit != GTY_SELECT_RECTANGLE && !double_click && app->selection_line_armed && gty_app_selection_near(app, point) &&
        (DWORD)(now - app->selection_click_time) <= GetDoubleClickTime() &&
        (mods & (MK_CONTROL | MK_SHIFT)) == app->selection_click_mods) {
        gty_selection current;
        status = gty_session_selection_get(source, &current);
        if (status != GTY_OK) return status;
        /* Output can invalidate or move the preceding word without a GUI
         * message. Only a word still under this click can promote to a line. */
        status = gty_app_selection_point(app, point, &row, &col);
        if (status != GTY_OK) return status;
        if (gty_selection_contains(&current, row, col)) unit = GTY_SELECT_LINE;
    }
    app->selection_line_armed = false;
    app->mouse_motion_valid = false;
    /* Acquire first: synchronous focus/capture callbacks must only end the old
     * terminal drag, never the new unit selection before capture is published. */
    (void)SetFocus(app->window);
    (void)SetCapture(app->window);
    if (GetCapture() != app->window) return GTY_DEPENDENCY_ERROR;
    if (app->lifecycle.stopping || app->input.composing || gty_app_active_session(app) != source) {
        (void)ReleaseCapture(); return GTY_INVALID_STATE;
    }
    status = gty_app_selection_point(app, point, &row, &col);
    if (status != GTY_OK) return status;
    status = gty_session_selection_begin_unit(source, row, col, unit);
    if (status != GTY_OK) { (void)ReleaseCapture(); return status; }
    app->selection_capture = true;
    app->selection_pointer = point;
    if (double_click && unit == GTY_SELECT_WORD) {
        app->selection_line_armed = true;
        app->selection_click_time = now;
        app->selection_click_point = (POINT){GET_X_LPARAM(point), GET_Y_LPARAM(point)};
        app->selection_click_mods = mods & (MK_CONTROL | MK_SHIFT);
    }
    return GTY_OK;
}

static gty_status gty_app_selection_motion(gty_app *app, LPARAM point, bool finish, int64_t scroll_rows) {
    uint32_t row, col; bool dragging;
    gty_status status = gty_app_selection_point(app, point, &row, &col);
    if (status != GTY_OK) return status;
    const gty_session_drag_request request = {.scroll_rows = scroll_rows, .row = row, .col = col, .finish = finish};
    status = gty_session_selection_drag(gty_app_active_session(app), &request, &dragging);
    if (status != GTY_OK) return status;
    app->selection_pointer = point;
    if (!dragging && GetCapture() == app->window && !ReleaseCapture()) return GTY_DEPENDENCY_ERROR;
    return GTY_OK;
}

static gty_status gty_app_selection_tick(gty_app *app) {
    enum { GTY_SELECTION_SCROLL_STEP = 1 };
    gty_font_metrics metrics;
    if (!app->selection_capture || GetCapture() != app->window) return GTY_OK;
    gty_status status = gty_font_get_metrics(app->font, &metrics);
    if (status != GTY_OK) return status;
    gty_render_pane pane = gty_app_focused_rect(app);
    int top = (int)(pane.row * metrics.cell_height);
    int bottom = top + (int)(app->rows * metrics.cell_height);
    int y = GET_Y_LPARAM(app->selection_pointer);
    int64_t rows = y < top ? GTY_SELECTION_SCROLL_STEP : y >= bottom ? -GTY_SELECTION_SCROLL_STEP : 0;
    return gty_app_selection_motion(app, app->selection_pointer, false, rows);
}

static gty_status gty_app_search(void *context) {
    gty_app *app = context;
    DWORD direction;
    if (app->input.composing || app->termio == NULL || app->rename_dialog != NULL || app->profile_dialog != NULL) return GTY_INVALID_STATE;
    gty_status drag_status = gty_app_cancel_tab_drag(app);
    if (drag_status != GTY_OK) return drag_status;
    app->input.high_surrogate = 0u; /* Opening a text UI ends the terminal text transaction. */
    if (app->find_dialog != NULL) {
        HWND edit = GetDlgItem(app->find_dialog, edt1);
        (void)SetForegroundWindow(app->find_dialog);
        (void)SendMessageW(edit, EM_SETSEL, 0u, -1);
        (void)SetFocus(edit);
        return GTY_OK;
    }
    if (app->find_message == 0u) {
        app->find_message = RegisterWindowMessageW(FINDMSGSTRINGW);
        if (app->find_message == 0u) return GTY_DEPENDENCY_ERROR;
    }
    /* Native Find's unused whole-word control carries the explicit Regex mode.
     * No whole-word matching policy is exposed by this application. */
    direction = app->find.lStructSize == 0u ? FR_DOWN : (app->find.Flags & (FR_DOWN | FR_WHOLEWORD));
    app->find = (FINDREPLACEW){0};
    app->find.lStructSize = sizeof(app->find);
    app->find.hwndOwner = app->window;
    app->find.lpstrFindWhat = app->find_text;
    app->find.wFindWhatLen = (WORD)(sizeof(app->find_text) / sizeof(app->find_text[0]));
    app->find.Flags = direction | FR_MATCHCASE | FR_HIDEMATCHCASE;
    app->find_dialog = FindTextW(&app->find);
    if (app->find_dialog != NULL) {
        if (!SetDlgItemTextW(app->find_dialog, chx1, L"&Regex")) return GTY_DEPENDENCY_ERROR;
        (void)SendMessageW(GetDlgItem(app->find_dialog, edt1), EM_SETLIMITTEXT,
            GTY_SEARCH_MAX_CODEPOINTS * 2u, 0);
    }
    return app->find_dialog != NULL ? GTY_OK : GTY_DEPENDENCY_ERROR;
}

static gty_status gty_app_find_next(gty_app *app) {
    size_t units = wcsnlen(app->find_text, sizeof(app->find_text) / sizeof(app->find_text[0]));
    gty_search_match match;
    gty_owned_bytes query = {0};
    gty_status status;
    if (units == 0u || units > GTY_SEARCH_MAX_CODEPOINTS * 2u) return GTY_INVALID_ARGUMENT;
    status = gty_input_text16(gty_app_retained_allocator(app->process),(const uint16_t *)app->find_text, units, false, &query);
    if (status != GTY_OK) return status;
    bool regex = (app->find.Flags & FR_WHOLEWORD) != 0u;
    status = gty_session_find_next(gty_app_active_session(app), &app->search, &query, regex,
        (app->find.Flags & FR_DOWN) == 0u, &match);
    if (status == GTY_OK) {
        if (!SetWindowTextW(app->find_dialog, !match.found ? L"Find - no match" :
            (match.wrapped ? L"Find - wrapped" : L"Find"))) status = GTY_DEPENDENCY_ERROR;
        if (status == GTY_OK) status = gty_app_scrollbar(app);
    }
    gty_owned_bytes_destroy(&query);
    return status;
}

static void gty_app_release_links(gty_app *app) {
    app->links_dialog = NULL; app->links_gate.active = false;
    gty_session_links_reset(&app->links);
    gty_session_regex_reset(&app->hint_regex);app->hint_rule=NULL;app->hint_loading=false;
}

static gty_status gty_app_vi_execute(gty_app *app, const gty_vi_command *command) {
    if (command->kind == GTY_VI_NONE) return GTY_OK;
    gty_browse_state state;
    gty_status status = gty_app_vi_state(app,&state);
    if (status != GTY_OK) return status;
    if (!state.cursor.active) return GTY_INVALID_STATE;
    if (command->kind == GTY_VI_FIND_FORWARD || command->kind == GTY_VI_FIND_BACKWARD) {
        status = gty_app_search(app);
        if (status != GTY_OK) return status;
        bool backwards = command->kind == GTY_VI_FIND_BACKWARD;
        if (backwards) app->find.Flags &= ~(DWORD)FR_DOWN; else app->find.Flags |= FR_DOWN;
        return CheckRadioButton(app->find_dialog,rad1,rad2,backwards ? rad1 : rad2) ? GTY_OK : GTY_DEPENDENCY_ERROR;
    }
    if (command->kind == GTY_VI_FIND_NEXT || command->kind == GTY_VI_FIND_PREVIOUS) {
        /* No previous query is a rejected browse command, not terminal input. */
        if (app->search.query.bytes.data == NULL) return GTY_OK;
        bool backwards = ((app->find.Flags & FR_DOWN) == 0u) != (command->kind == GTY_VI_FIND_PREVIOUS);
        for (uint32_t i = 0u; i < command->repeat; ++i) {
            gty_owned_bytes query={0};
            status=gty_owned_bytes_copy(gty_app_retained_allocator(app->process),app->search.query.bytes,GTY_SESSION_SEARCH_MAX_BYTES,&query);
            if (status!=GTY_OK) return status;
            gty_search_match match;
            status = gty_session_find_next(gty_app_active_session(app),&app->search,&query,app->search.regex,backwards,&match);
            gty_owned_bytes_destroy(&query);
            if (status != GTY_OK) return status;
        }
        return gty_app_scrollbar(app);
    }
    gty_browse_request request = command->request;
    if (command->kind == GTY_VI_ESCAPE) request.operation = state.selecting ? GTY_BROWSE_CLEAR : GTY_BROWSE_LEAVE;
    else if (command->kind == GTY_VI_COPY) {
        if (!state.selecting) {
            request = (gty_browse_request){.operation=GTY_BROWSE_SELECT,.unit=GTY_SELECT_LINE};
            status = gty_session_browse(gty_app_active_session(app),&request,&state);
            if (status != GTY_OK) return status;
        }
        bool handled;
        status = gty_input_action(&app->input,GTY_ACTION_COPY,(vstr){0},&handled);
        if (status != GTY_OK) return status;
        request.operation = GTY_BROWSE_CLEAR;
    } else if (request.operation == GTY_BROWSE_SELECT && state.selecting && request.unit == state.unit)
        request.operation = GTY_BROWSE_CLEAR;
    if (request.operation == GTY_BROWSE_LEAVE) {
        status = gty_app_quiesce_text(app);
        if (status != GTY_OK) return status;
    }
    status = gty_session_browse(gty_app_active_session(app),&request,&state);
    return status == GTY_OK ? gty_app_scrollbar(app) : status;
}

#include "app_hints.h"

static gty_status gty_app_links_preview(gty_app *app) {
    if(app->hint_rule!=NULL) return gty_app_hint_preview(app);
    LRESULT selected = SendDlgItemMessageW(app->links_dialog, GTY_IDC_LINKS_LIST, LB_GETCURSEL, 0u, 0);
    wchar_t text[GTY_LINK_MAX_BYTES + 1u];
    if (app->links.snapshot->count == 0u) text[0] = L'\0';
    else {
        if (selected < 0 || (size_t)selected >= app->links.snapshot->count) return GTY_INVALID_STATE;
        vstr target = app->links.snapshot->targets[selected].uri;
        int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, target.data, (int)target.len,
            text, GTY_LINK_MAX_BYTES);
        if (units <= 0) return GTY_INVALID_DATA;
        text[units] = L'\0';
    }
    return SetDlgItemTextW(app->links_dialog, GTY_IDC_LINKS_TARGET, text) ? GTY_OK : GTY_DEPENDENCY_ERROR;
}

static gty_status gty_app_links_open(gty_app *app) {
    if(app->hint_rule!=NULL) return gty_app_hint_open(app);
    LRESULT selected = SendDlgItemMessageW(app->links_dialog, GTY_IDC_LINKS_LIST, LB_GETCURSEL, 0u, 0);
    if (app->links.snapshot->count == 0u) return GTY_OK;
    if (selected < 0 || (size_t)selected >= app->links.snapshot->count) return GTY_INVALID_STATE;
    gty_link_uri opening = {0};
    gty_status status = gty_session_links_prepare_open(gty_app_retained_allocator(app->process),
        &app->links, gty_app_active_session(app), (size_t)selected, &opening);
    if (status != GTY_OK) return status;
    /* The independent URI survives dialog/source cleanup if Shell pumps messages. */
    if (!DestroyWindow(app->links_dialog)) status = GTY_DEPENDENCY_ERROR;
    else if (opening.uri.data != NULL) status = gty_hyperlink_open(opening.uri, app->window, gty_win32_open_uri);
    gty_link_uri_destroy(&opening);
    return status;
}

static INT_PTR CALLBACK gty_app_links_proc(HWND dialog, UINT message, WPARAM wparam, LPARAM lparam) {
    gty_app *app = (gty_app *)GetWindowLongPtrW(dialog, DWLP_USER);
    if (message == WM_INITDIALOG) {
        app = (gty_app *)lparam;
        (void)SetWindowLongPtrW(dialog, DWLP_USER, (LONG_PTR)app);
        app->links_dialog = dialog;
        app->hint_status=GTY_OK;
        app->links_start_status=gty_app_hint_catalog(app);
        if(app->links_start_status!=GTY_OK) {
            gty_status failure=app->links_start_status;
            (void)EnableWindow(GetDlgItem(dialog,GTY_IDC_HINT_RULE),FALSE);
            (void)EnableWindow(GetDlgItem(dialog,GTY_IDC_HINT_LABEL),FALSE);
            (void)EnableWindow(GetDlgItem(dialog,IDOK),FALSE);
            app->links_start_status=gty_app_hint_report(app,failure);
            (void)SetFocus(GetDlgItem(dialog,IDCANCEL));return FALSE;
        }
        HWND list = GetDlgItem(dialog, GTY_IDC_LINKS_LIST);
        for (size_t i = 0u; i < app->links.snapshot->count; ++i) {
            wchar_t text[GTY_LINK_MAX_BYTES + 1u];
            vstr target = app->links.snapshot->targets[i].uri;
            int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, target.data, (int)target.len,
                text, GTY_LINK_MAX_BYTES);
            if (units <= 0) { app->links_start_status = GTY_INVALID_DATA; return TRUE; }
            text[units] = L'\0';
            if (SendMessageW(list, LB_ADDSTRING, 0u, (LPARAM)text) < 0) {
                app->links_start_status = GTY_OUT_OF_MEMORY; return TRUE;
            }
        }
        bool any = app->links.snapshot->count != 0u;
        if (any && SendMessageW(list, LB_SETCURSEL, 0u, 0) == LB_ERR) {
            app->links_start_status = GTY_DEPENDENCY_ERROR; return TRUE;
        }
        (void)EnableWindow(GetDlgItem(dialog, IDOK), any);
        app->links_start_status = gty_app_links_preview(app);
        if (app->links_start_status == GTY_OK && !SetDlgItemTextW(dialog, GTY_IDC_LINKS_STATUS,
            any ? L"Up/Down selects; Enter opens; Esc closes." : L"No links in visible viewport."))
            app->links_start_status = GTY_DEPENDENCY_ERROR;
        (void)SetFocus(any ? list : GetDlgItem(dialog, IDCANCEL));
        return FALSE;
    }
    if (app == NULL) return FALSE;
    if (message == WM_DESTROY) {
        gty_app_release_links(app);
        if (!app->lifecycle.stopping) {
            (void)EnableWindow(app->window, TRUE);
            if (app->find_dialog != NULL) (void)EnableWindow(app->find_dialog, TRUE);
            (void)SetFocus(app->window);
        }
        return TRUE;
    }
    if ((!gty_window_accept_work(&app->lifecycle) || app->process->control.failure != GTY_OK) && message != WM_CLOSE) return FALSE;
    if (message == WM_CLOSE || (message == WM_COMMAND && LOWORD(wparam) == IDCANCEL)) {
        if (!DestroyWindow(dialog)) gty_app_input_result(app, GTY_DEPENDENCY_ERROR);
        return TRUE;
    }
    if (message == WM_COMMAND) {
        if(LOWORD(wparam)==GTY_IDC_HINT_RULE && HIWORD(wparam)==CBN_SELCHANGE) {
            gty_status status=gty_app_hint_choose(app);
            if(status!=GTY_OK) {
                gty_status report=gty_app_hint_report(app,status);if(report!=GTY_OK) gty_app_input_result(app,report);
            }
            return TRUE;
        }
        if(LOWORD(wparam)==GTY_IDC_HINT_LABEL && HIWORD(wparam)==EN_CHANGE) {
            gty_status status=gty_app_hint_label_input(app);
            if(status!=GTY_OK) { gty_status report=gty_app_hint_report(app,status);if(report!=GTY_OK) gty_app_input_result(app,report); }
            return TRUE;
        }
        if (LOWORD(wparam) == IDOK || (LOWORD(wparam) == GTY_IDC_LINKS_LIST && HIWORD(wparam) == LBN_DBLCLK)) {
            if(!IsWindowEnabled(GetDlgItem(dialog,IDOK))) return TRUE;
            if(gty_app_hint_count(app)==0u) return TRUE;
            if(app->hint_rule!=NULL) {
                gty_status status=gty_app_hint_open(app);
                if(status!=GTY_OK) {
                    app->hint_status=status;
                    if(app->links_dialog!=NULL) {
                        (void)EnableWindow(GetDlgItem(app->links_dialog,IDOK),FALSE);
                        gty_status report=gty_app_hint_report(app,status);if(report!=GTY_OK) gty_app_input_result(app,report);
                    } else {
                        gty_status shown=gty_app_config_title(app,gty_status_string(status),0u);
                        if(shown!=GTY_OK) gty_app_input_result(app,shown);
                    }
                }
                return TRUE;
            }
            gty_app_input_result(app, gty_app_links_open(app)); return TRUE;
        }
        if (LOWORD(wparam) == GTY_IDC_LINKS_LIST && HIWORD(wparam) == LBN_SELCHANGE) {
            if(app->hint_rule!=NULL) {
                gty_status status=gty_app_hint_select(app);
                if(status!=GTY_OK) {
                    (void)EnableWindow(GetDlgItem(dialog,IDOK),FALSE);
                    gty_status report=gty_app_hint_report(app,status);if(report!=GTY_OK) gty_app_input_result(app,report);
                }
                return TRUE;
            }
            gty_app_input_result(app, gty_app_links_preview(app)); return TRUE;
        }
    }
    return FALSE;
}

static gty_status gty_app_links(void *context) {
    gty_app *app = context;
    if (app->input.composing || app->termio == NULL || app->rename_dialog != NULL || app->profile_dialog != NULL) return GTY_INVALID_STATE;
    gty_status drag_status = gty_app_cancel_tab_drag(app);
    if (drag_status != GTY_OK) return drag_status;
    if (app->links_dialog != NULL) {
        (void)SetForegroundWindow(app->links_dialog);
        (void)SetFocus(GetDlgItem(app->links_dialog, GTY_IDC_LINKS_LIST));
        return GTY_OK;
    }
    gty_app_cancel_divider(app);
    app->input.high_surrogate = 0u;
    gty_status status = gty_session_links_capture(gty_app_active_session(app), &app->links);
    if (status != GTY_OK) return status;
    app->links_gate.active = true;
    app->links_start_status = GTY_OK;
    HWND dialog = CreateDialogParamW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(GTY_IDD_LINKS), app->window,
        gty_app_links_proc, (LPARAM)app);
    status = app->links_start_status;
    if (dialog == NULL) { gty_app_release_links(app); return GTY_DEPENDENCY_ERROR; }
    if (status != GTY_OK) { (void)DestroyWindow(dialog); return status; }
    (void)EnableWindow(app->window, FALSE);
    if (app->find_dialog != NULL) (void)EnableWindow(app->find_dialog, FALSE);
    (void)ShowWindow(dialog, SW_SHOWNORMAL);
    return GTY_OK;
}

static gty_status gty_app_focus(gty_app *app, bool focused);


static gty_status gty_app_tab_titles(gty_app *app) {
    size_t index;
    for (index = 0u; index < app->tab_set.model.count; ++index) {
        gty_app_tab tab = app->tab_set.items[index]; /* No record address crosses native dispatch. */
        char title[GTY_VT_MAX_TITLE_BYTES + 1], numbered[32];
        wchar_t wide[GTY_VT_MAX_TITLE_BYTES + 32];
        size_t length;
        uint64_t generation;
        TCITEMW item = {0};
        gty_status status = gty_session_copy_title(gty_app_tab_session(&tab), title, sizeof(title), &length, &generation);
        int units;
        if (status != GTY_OK) return status;
        if (tab.title_valid && tab.title_generation == generation) continue;
        vstr display = tab.name.bytes.data != NULL ? tab.name.bytes : vstr_from_buf(title, length);
        int count = fmt(numbered,sizeof(numbered),"{}: ",index+1u);
        if (count <= 0 || (size_t)count >= sizeof(numbered)) return GTY_CAPACITY_EXCEEDED;
        int prefix = MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,numbered,count,wide,32);
        if (prefix <= 0) return GTY_INVALID_DATA;
        if (display.len == 0u) display = vstr_from_cstr("Terminal");
        units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, display.data, (int)display.len,
            wide+prefix, GTY_VT_MAX_TITLE_BYTES);
        if (units <= 0) return GTY_INVALID_DATA;
        /* Short tab labels; the complete active title still uses SetWindowTextW. */
        if (units > 32) units = 32;
        if (wide[prefix+units-1] >= 0xd800u && wide[prefix+units-1] <= 0xdbffu) --units;
        wide[prefix+units] = L'\0';
        item.mask = TCIF_TEXT; item.pszText = wide;
        if (!SendMessageW(app->tab_control, TCM_SETITEMW, index, (LPARAM)&item)) return GTY_DEPENDENCY_ERROR;
        /* An opening borrow retains all records while normal close is deferred.
         * After construction, stopping can mean the callback freed the Vec. */
        if (app->lifecycle.stopping && !app->lifecycle.opening) return app->lifecycle.failure != GTY_OK ? app->lifecycle.failure : GTY_CLOSED;
        if (index >= app->tab_set.model.count || app->tab_set.items[index].id != tab.id) return GTY_INVALID_STATE;
        app->tab_set.items[index].title_generation = generation; app->tab_set.items[index].title_valid = true;
    }
    return GTY_OK;
}

static gty_status gty_app_tabs_rebuild(gty_app *app) {
    size_t index;
    gty_status status = gty_app_cancel_tab_drag(app);
    if (status != GTY_OK) return status;
    (void)SendMessageW(app->tab_control, TCM_DELETEALLITEMS, 0u, 0);
    if (app->lifecycle.stopping && !app->lifecycle.opening) return app->lifecycle.failure != GTY_OK ? app->lifecycle.failure : GTY_CLOSED;
    if (SendMessageW(app->tab_control, TCM_GETITEMCOUNT, 0u, 0) != 0) return GTY_DEPENDENCY_ERROR;
    for (index = 0u; index < app->tab_set.model.count; ++index) {
        uint32_t id = app->tab_set.items[index].id;
        TCITEMW item = {0};
        item.mask = TCIF_TEXT; item.pszText = L"Terminal";
        if (SendMessageW(app->tab_control, TCM_INSERTITEMW, index, (LPARAM)&item) < 0)
            return GTY_OUT_OF_MEMORY;
        if (app->lifecycle.stopping && !app->lifecycle.opening) return app->lifecycle.failure != GTY_OK ? app->lifecycle.failure : GTY_CLOSED;
        if (index >= app->tab_set.model.count || app->tab_set.items[index].id != id) return GTY_INVALID_STATE;
        app->tab_set.items[index].title_valid = false;
    }
    (void)SendMessageW(app->tab_control, TCM_SETCURSEL, gty_app_active_tab(app), 0);
    if (SendMessageW(app->tab_control, TCM_GETITEMCOUNT, 0u, 0) != (LRESULT)app->tab_set.model.count ||
        SendMessageW(app->tab_control, TCM_GETCURSEL, 0u, 0) != (LRESULT)gty_app_active_tab(app))
        return GTY_DEPENDENCY_ERROR;
    status = gty_app_tab_layout(app);
    return status == GTY_OK ? gty_app_tab_titles(app) : status;
}

static size_t gty_app_tab_id(const gty_app *app, uint32_t id) {
    for (size_t i = 0u; i < app->tab_set.model.count; ++i) if (app->tab_set.items[i].id == id) return i;
    return SIZE_MAX;
}

/* Resolve scalars afresh; no movable tab-record pointer escapes this lookup. */
static gty_status gty_app_lookup_tab(gty_app_process *process, gty_tab_token token, gty_app **out_app, size_t *out_index) {
    gty_tab_location location;
    gty_status status = gty_tab_registry_lookup(process->tab_registry, token, &location);
    if (status != GTY_OK) return status;
    gty_window_binding window;
    status = gty_window_registry_lookup(process->windows, location.window, &window);
    if (status != GTY_OK || window.owner == NULL) return GTY_INVALID_STATE;
    gty_app *app = window.owner;
    size_t index = gty_app_tab_id(app, location.local_id);
    if (index == SIZE_MAX) return GTY_INVALID_STATE;
    gty_tab_token actual = gty_tab_registration_identity(app->tab_set.items[index].identity);
    if (actual.id != token.id || actual.registry != token.registry) return GTY_INVALID_STATE;
    *out_app = app; *out_index = index; return GTY_OK;
}
static gty_status gty_app_rename_index(gty_app *app, size_t *out_index) {
    gty_app *owner; size_t index;
    gty_status status = gty_app_lookup_tab(app->process, app->rename_tab, &owner, &index);
    if (status != GTY_OK) return status;
    if (owner != app) return GTY_INVALID_STATE;
    *out_index = index; return GTY_OK;
}

static gty_status gty_app_set_tab_name(gty_app *app, uint32_t id, vstr name) {
    if (app->tab_transfer_active) return GTY_INVALID_STATE;
    size_t index = gty_app_tab_id(app, id), units = 0u;
    uint32_t scalar;
    vstr remaining = name;
    gty_owned_bytes candidate={0};
    if (app->lifecycle.stopping || app->lifecycle.failure != GTY_OK || index == SIZE_MAX) return GTY_INVALID_STATE;
    if (!vstr_is_valid(name)) return GTY_INVALID_ARGUMENT;
    if (name.len > GTY_APP_MAX_TAB_NAME_BYTES) return GTY_CAPACITY_EXCEEDED;
    while (remaining.len != 0u) {
        if (!vstr_utf8_next(&remaining, &scalar) || scalar < 0x20u || (scalar >= 0x7fu && scalar <= 0x9fu))
            return GTY_INVALID_DATA;
        units += scalar >= 0x10000u ? 2u : 1u;
        if (units > GTY_APP_MAX_TAB_NAME_UNITS) return GTY_CAPACITY_EXCEEDED;
    }
    if (name.len != 0u) {
        gty_status copied=gty_owned_bytes_copy((stl_allocator){app->process,gty_app_cpu_allocate,gty_app_cpu_deallocate},name,GTY_APP_MAX_TAB_NAME_BYTES,&candidate);
        if (copied!=GTY_OK) return copied;
    }
    gty_owned_bytes previous = app->tab_set.items[index].name;
    app->tab_set.items[index].name = candidate; candidate=(gty_owned_bytes){0};
    app->tab_set.items[index].title_valid = false;
    gty_owned_bytes_destroy(&previous);
    gty_status status = gty_app_tab_titles(app);
    if (status == GTY_OK && index == gty_app_active_tab(app)) status = gty_app_title(app, true);
    if (status != GTY_OK) gty_app_surface_failed(app, status);
    return status;
}

static gty_status gty_app_rename_buttons(gty_app *app) {
    HWND edit = GetDlgItem(app->rename_dialog, GTY_IDC_TAB_NAME);
    HWND save = GetDlgItem(app->rename_dialog, IDOK);
    if (edit == NULL || save == NULL) return GTY_DEPENDENCY_ERROR;
    SetLastError(ERROR_SUCCESS);
    int units = GetWindowTextLengthW(edit);
    if (units == 0 && GetLastError() != ERROR_SUCCESS) return GTY_DEPENDENCY_ERROR;
    (void)EnableWindow(save, units > 0);
    return GTY_OK;
}

static INT_PTR CALLBACK gty_app_rename_proc(HWND dialog, UINT message, WPARAM wparam, LPARAM lparam) {
    gty_app *app = (gty_app *)GetWindowLongPtrW(dialog, DWLP_USER);
    if (message == WM_INITDIALOG) {
        app = (gty_app *)lparam;
        (void)SetWindowLongPtrW(dialog, DWLP_USER, (LONG_PTR)app);
        app->rename_dialog = dialog;
        size_t index;
        app->rename_start_status = gty_app_rename_index(app, &index);
        if (app->rename_start_status != GTY_OK) return TRUE;
        wchar_t name[GTY_APP_MAX_TAB_NAME_UNITS + 1u] = L"";
        if (app->tab_set.items[index].name.bytes.data != NULL) {
            vstr text = app->tab_set.items[index].name.bytes;
            int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data, (int)text.len,
                name, GTY_APP_MAX_TAB_NAME_UNITS);
            if (units <= 0) { app->rename_start_status = GTY_INVALID_DATA; return TRUE; }
            name[units] = L'\0';
        }
        (void)SendDlgItemMessageW(dialog, GTY_IDC_TAB_NAME, EM_SETLIMITTEXT, GTY_APP_MAX_TAB_NAME_UNITS, 0);
        if (!SetDlgItemTextW(dialog, GTY_IDC_TAB_NAME, name)) {
            app->rename_start_status = GTY_DEPENDENCY_ERROR; return TRUE;
        }
        (void)SendDlgItemMessageW(dialog, GTY_IDC_TAB_NAME, EM_SETSEL, 0u, -1);
        HWND reset = GetDlgItem(dialog, GTY_IDC_TAB_NAME_RESET);
        if (reset == NULL) { app->rename_start_status = GTY_DEPENDENCY_ERROR; return TRUE; }
        (void)EnableWindow(reset, app->tab_set.items[index].name.bytes.data != NULL);
        app->rename_start_status = gty_app_rename_buttons(app);
        return TRUE;
    }
    if (app == NULL) return FALSE;
    if (message == WM_DESTROY) {
        app->rename_dialog = NULL; app->rename_tab = (gty_tab_token){0}; app->rename_gate.active = false;
        if (!app->lifecycle.stopping && app->lifecycle.failure == GTY_OK && app->window != NULL) {
            (void)EnableWindow(app->window, TRUE);
            if (app->find_dialog != NULL) (void)EnableWindow(app->find_dialog, TRUE);
            (void)SetFocus(app->window);
        }
        return TRUE;
    }
    if (app->lifecycle.failure != GTY_OK) return FALSE;
    if (message == WM_CLOSE || (message == WM_COMMAND && LOWORD(wparam) == IDCANCEL)) {
        gty_app_input_result(app, DestroyWindow(dialog) ? GTY_OK : GTY_DEPENDENCY_ERROR); return TRUE;
    }
    if (message == WM_COMMAND && LOWORD(wparam) == GTY_IDC_TAB_NAME && HIWORD(wparam) == EN_CHANGE) {
        gty_app_input_result(app, gty_app_rename_buttons(app)); return TRUE;
    }
    if (message == WM_COMMAND && (LOWORD(wparam) == IDOK || LOWORD(wparam) == GTY_IDC_TAB_NAME_RESET)) {
        gty_status status = GTY_OK;
        gty_owned_bytes text = {0};
        bool reset = LOWORD(wparam) == GTY_IDC_TAB_NAME_RESET;
        if (!reset) {
            wchar_t name[GTY_APP_MAX_TAB_NAME_UNITS + 1u];
            HWND edit = GetDlgItem(dialog, GTY_IDC_TAB_NAME);
            SetLastError(ERROR_SUCCESS);
            int count = edit != NULL ? GetWindowTextLengthW(edit) : 0;
            if (edit == NULL || (count == 0 && GetLastError() != ERROR_SUCCESS)) status = GTY_DEPENDENCY_ERROR;
            else if (count == 0) status = GTY_INVALID_DATA;
            else if (count > GTY_APP_MAX_TAB_NAME_UNITS) status = GTY_CAPACITY_EXCEEDED;
            else if (GetDlgItemTextW(dialog, GTY_IDC_TAB_NAME, name, GTY_APP_MAX_TAB_NAME_UNITS + 1) != (UINT)count)
                status = GTY_DEPENDENCY_ERROR;
            else status = gty_input_text16((stl_allocator){app->process,gty_app_cpu_allocate,gty_app_cpu_deallocate},(const uint16_t *)name, (size_t)count, false, &text);
            if (status == GTY_OK && text.bytes.data == NULL) status = GTY_INVALID_STATE;
        }
        if (status == GTY_OK) {
            size_t index;
            status = gty_app_rename_index(app, &index);
            if (status == GTY_OK) status = gty_app_set_tab_name(app, app->tab_set.items[index].id,
                reset ? vstr_from_buf(NULL, 0u) : text.bytes);
        }
        gty_owned_bytes_destroy(&text);
        if (status == GTY_OK && !DestroyWindow(dialog)) status = GTY_DEPENDENCY_ERROR;
        gty_app_input_result(app, status); return TRUE;
    }
    return FALSE;
}

static gty_status gty_app_rename_tab(void *context) {
    gty_app *app = context;
    size_t index = gty_app_active_tab(app);
    if (app->lifecycle.stopping || app->input.composing || app->lifecycle.failure != GTY_OK || index == SIZE_MAX ||
        app->palette_dialog != NULL || app->links_dialog != NULL || app->profile_dialog != NULL) return GTY_INVALID_STATE;
    gty_status status = gty_app_cancel_tab_drag(app);
    if (status != GTY_OK) return status;
    gty_app_cancel_divider(app);
    app->input.high_surrogate = 0u;
    if (app->rename_dialog != NULL) {
        (void)SetForegroundWindow(app->rename_dialog);
        (void)SetFocus(GetDlgItem(app->rename_dialog, GTY_IDC_TAB_NAME)); return GTY_OK;
    }
    app->rename_tab = gty_tab_registration_identity(app->tab_set.items[index].identity);
    app->rename_gate.active = true; app->rename_start_status = GTY_OK;
    HWND dialog = CreateDialogParamW(app->instance, MAKEINTRESOURCEW(GTY_IDD_RENAME_TAB), app->window,
        gty_app_rename_proc, (LPARAM)app);
    status = dialog == NULL ? GTY_DEPENDENCY_ERROR : app->rename_start_status;
    if (app->lifecycle.failure != GTY_OK) status = app->lifecycle.failure;
    if (status != GTY_OK) {
        if (dialog != NULL) (void)DestroyWindow(dialog);
        app->rename_tab = (gty_tab_token){0}; app->rename_gate.active = false; return status;
    }
    (void)EnableWindow(app->window, FALSE);
    if (app->find_dialog != NULL) (void)EnableWindow(app->find_dialog, FALSE);
    (void)ShowWindow(dialog, SW_SHOWNORMAL); return GTY_OK;
}

typedef struct gty_app_tab_adoption {
    gty_app *destination;
    gty_app_tab_set *tabs;
} gty_app_tab_adoption;

static gty_status gty_app_tabs_validate(const gty_app *app, const gty_app_tab_set *tabs) {
    gty_status status = gty_window_tabs_validate(&tabs->model);
    if (status != GTY_OK) return status;
    if (tabs->model.count == 0u) return GTY_INVALID_STATE;
    if (tabs->model.count > tabs->capacity) return GTY_CAPACITY_EXCEEDED;
    if (tabs->items == NULL) return GTY_INVALID_DATA;
    for (size_t i = 0u; i < tabs->model.count; ++i) {
        if (tabs->items[i].identity == NULL) return GTY_INVALID_DATA;
        if (gty_tab_registration_identity(tabs->items[i].identity).registry != app->process->tab_registry) return GTY_INVALID_DATA;
        if (tabs->items[i].id == 0u || tabs->items[i].id >= tabs->model.next_id) return GTY_INVALID_DATA;
        for (size_t j = 0u; j < i; ++j)
            if (tabs->items[j].id == tabs->items[i].id || tabs->items[j].identity == tabs->items[i].identity) return GTY_INVALID_DATA;
    }
    return GTY_OK;
}
static void gty_app_adopt_tabs(gty_app *app, gty_app_tab_set *next) {
    if (next->storage != NULL) {
        vec_alloc_t *previous = app->tab_set.storage;
        app->tab_set = *next; *next = (gty_app_tab_set){0};
        vec_alloc_destroy(previous);
    } else {
        if (next->items != app->tab_set.items || next->capacity != app->tab_set.capacity) abort();
        app->tab_set.model = next->model;
    }
    app->termio = app->tab_set.model.count != 0u ?
        gty_app_tab_termio(&app->tab_set.items[app->tab_set.model.selected]) : NULL;
}
static bool gty_app_tabs_contain(const gty_app_tab_set *tabs, const gty_tab_registration *identity) {
    for (size_t i = 0u; i < tabs->model.count; ++i) if (tabs->items[i].identity == identity) return true;
    return false;
}
static void gty_app_bind_tabs(gty_app *app) {
    app->input.prefix_pending = false;
    for (size_t i = 0u; i < app->tab_set.model.count; ++i)
        if (gty_tab_registration_bind(app->tab_set.items[i].identity, app->registry_token, app->tab_set.items[i].id) != GTY_OK) abort();
}
static void gty_app_publish_tabs(gty_app *app, gty_app_tab_set *next, const gty_app_tab_adoption *adoption) {
    /* No native/provider callback between hiding removals, adopting both owners
     * and rebinding moved identities. Removed registrations still own charges. */
    for (size_t i = 0u; i < app->tab_set.model.count; ++i) {
        gty_tab_registration *identity = app->tab_set.items[i].identity;
        if (!gty_app_tabs_contain(next, identity) &&
            (adoption == NULL || !gty_app_tabs_contain(adoption->tabs, identity))) gty_tab_registration_close(identity);
    }
    gty_app_adopt_tabs(app, next);
    if (adoption != NULL) {
        gty_app_adopt_tabs(adoption->destination, adoption->tabs);
    }
    gty_app_bind_tabs(app);
    if (adoption != NULL) gty_app_bind_tabs(adoption->destination);
}

/* One render worker/context serves the selected session. The acknowledgement is
 * the lifetime boundary; callers publish/remove session ownership only after it. */
static gty_status gty_app_activate(gty_app *app, gty_app_tab_set *next,
    const gty_app_tab_adoption *adoption, bool *committed) {
    *committed = false;
    if (app->tab_transfer_active) return GTY_INVALID_STATE;
    RECT client;
    gty_font_metrics metrics;
    gty_status metric_status = gty_font_get_metrics(app->font, &metrics);
    if (metric_status != GTY_OK) return metric_status;
    gty_status admitted = gty_app_tabs_validate(app, next);
    if (adoption != NULL) {
        if (adoption->destination == NULL || adoption->destination == app || adoption->destination->process != app->process)
            return GTY_INVALID_ARGUMENT;
        if (adoption->destination->tab_set.model.count != 0u) return GTY_INVALID_STATE;
        if (admitted == GTY_OK) admitted = gty_app_tabs_validate(app, adoption->tabs);
        if (admitted == GTY_OK) for (size_t i = 0u; i < next->model.count; ++i)
            if (gty_app_tabs_contain(adoption->tabs, next->items[i].identity)) return GTY_INVALID_DATA;
    }
    if (admitted != GTY_OK) return admitted;
    const gty_app_tab tab_value = next->items[next->model.selected];
    const gty_app_tab *tab = &tab_value; /* Native callbacks cannot invalidate record storage. */
    vstr tab_name = tab->name.bytes; /* Binding storage transfers at ACK. */
    uint32_t cols, rows, strip = gty_app_tab_height(app, next->model.count);
    uint64_t frame;
    gty_termio *target = gty_app_tab_termio(tab);
    gty_render_layout layout;
    bool changed = target != app->termio;
    gty_status status;
    status = gty_app_cancel_tab_drag(app);
    if (status != GTY_OK) return status;
    status = gty_app_close_rename(app);
    if (status != GTY_OK) return status;
    if (changed && app->termio != NULL) {
        status = gty_session_preedit(gty_app_active_session(app), vstr_from_buf(NULL, 0u), NULL, 0u, 0u);
        if (status != GTY_OK) return status;
    }
    status = gty_app_close_links(app);
    if (status != GTY_OK) return status;
    if (!app->divider_applying) gty_app_cancel_divider(app);
    if (!GetClientRect(app->window, &client)) return GTY_DEPENDENCY_ERROR;
    cols = (uint32_t)client.right / metrics.cell_width;
    rows = (client.bottom > (LONG)strip ? (uint32_t)client.bottom - strip : 0u) / metrics.cell_height;
    if (cols == 0u) cols = 1u;
    if (rows == 0u) rows = 1u;
    if (cols > 4096u || rows > 4096u || (size_t)cols * rows > GTY_GL_MAX_GRID_CELLS)
        return GTY_CAPACITY_EXCEEDED;
    status = gty_app_make_layout(tab, cols, rows, &layout);
    if (status != GTY_OK) return status;
    if ((app->selection_capture || app->mouse_capture) && GetCapture() == app->window) (void)ReleaseCapture();
    if (changed && app->termio != NULL) {
        status = gty_app_quiesce_text(app);
        if (status != GTY_OK) return status;
    }
    if (changed && GetFocus() == app->window) {
        status = gty_app_focus(app, false);
        if (status != GTY_OK) { gty_app_input_result(app, status); return status; }
    }
    /* Sent native callbacks may report an application failure while the Win32
     * operation itself succeeds. Do not cross ACK after that failure. */
    if (app->lifecycle.failure != GTY_OK) return app->lifecycle.failure;
    if (app->process->control.failure != GTY_OK) return app->process->control.failure;
    status = gty_render_thread_set_layout(app->render_thread, &layout, NULL, &frame);
    if (status != GTY_OK) { gty_app_surface_failed(app, status); return status; }
    gty_app_publish_tabs(app, next, adoption); gty_app_geometry(app, &layout);
    *committed = true;
    if (changed) {
        gty_status cancelled = gty_app_keyboard_cancel(app,true);
        if (cancelled != GTY_OK) return cancelled;
    }
    app->wheel_remainder = 0;
    app->mouse_wheel_remainder[0] = app->mouse_wheel_remainder[1] = 0;
    app->mouse_motion_valid = false;
    if (changed) {
        if (app->find_dialog != NULL) (void)SendMessageW(app->find_dialog, WM_CLOSE, 0u, 0);
        gty_session_find_reset(&app->search);
    }
    if (changed && GetFocus() == app->window) {
        status = gty_app_focus(app, true);
        if (status != GTY_OK) { gty_app_input_result(app, status); return status; }
    }
    /* Ownership and selection are already coherent before these callbacks. */
    status = app->lifecycle.failure != GTY_OK ? app->lifecycle.failure : app->process->control.failure;
    if (status == GTY_OK)
        status = gty_app_set_title(app, true, tab_name);
    if (app->lifecycle.failure != GTY_OK) status = app->lifecycle.failure;
    else if (app->process->control.failure != GTY_OK) status = app->process->control.failure;
    if (status == GTY_OK) status = gty_render_thread_wait_presented(app->render_thread, frame,
        (uint32_t)app->config.surface.resize_wait_ms);
    if (status != GTY_OK) gty_app_surface_failed(app, status);
    return status;
}

/* A pane edit retains the ordered tab model but publishes its owner record
 * at the same ACK boundary as every window-level tab change. */
static gty_status gty_app_activate_pane(gty_app *app, const gty_app_tab *tab, bool *committed) {
    *committed = false;
    gty_app_tab_set next = {0};
    gty_status status = gty_app_tabs_clone(app, app->tab_set.model.count, &next);
    if (status != GTY_OK) return status;
    next.items[next.model.selected] = *tab;
    status = gty_app_activate(app, &next, NULL, committed);
    gty_app_tabs_discard(&next); return status;
}

static size_t gty_app_session_count(const gty_app *app) {
    size_t i, p, count = 0u;
    for (i = 0u; i < app->tab_set.model.count; ++i)
        for (p = 0u; p < GTY_SPLIT_MAX_PANES; ++p) if (app->tab_set.items[i].owners[p] != NULL) ++count;
    return count;
}

/* OSC7 authority is metadata, never an invitation to resolve another host or
 * construct a UNC/device name. Errors are not converted to absent reports. */
static gty_status gty_app_inherit_directory(gty_app *app, gty_app_launch *launch) {
    gty_session *session = gty_app_active_session(app);
    vstr selected;
    gty_status status = gty_session_launch_directory(session,&selected);
    if (status != GTY_OK) return status;
    if (selected.len == 0u) return GTY_INVALID_STATE;
    gty_shell_directory directory;
    status = gty_session_directory(session,&directory);
    if (status != GTY_OK) return status;
    if (directory.path_length != 0u) {
        vstr host = vstr_from_buf(directory.host,directory.host_length);
        bool local = host.len == 0u || vstr_ieq(host,vstr_from_cstr("localhost"));
        if (!local) {
            wchar_t reported[GTY_SHELL_HOST_MAX_BYTES+1], machine[256];
            int units = MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,host.data,(int)host.len,
                reported,GTY_SHELL_HOST_MAX_BYTES);
            if (units <= 0) return GTY_INVALID_DATA;
            DWORD count = 256u;
            if (!GetComputerNameW(machine,&count)) return GTY_DEPENDENCY_ERROR;
            int same = CompareStringOrdinal(reported,units,machine,(int)count,TRUE);
            if (same == 0) return GTY_DEPENDENCY_ERROR;
            local = same == CSTR_EQUAL;
            count = 256u;
            if (!GetComputerNameExW(ComputerNameDnsFullyQualified,machine,&count)) return GTY_DEPENDENCY_ERROR;
            same = CompareStringOrdinal(reported,units,machine,(int)count,TRUE);
            if (same == 0) return GTY_DEPENDENCY_ERROR;
            local = local || same == CSTR_EQUAL;
        }
        vstr path = vstr_from_buf(directory.path,directory.path_length);
        /* A POSIX/UNC path reported by a local WSL/remote process is not a native
         * absolute drive path. No filesystem or automatic path translation occurs. */
        bool native = path.len >= 4u && path.data[0] == '/' && path.data[2] == ':' && path.data[3] == '/' &&
            ((path.data[1] >= 'a' && path.data[1] <= 'z') || (path.data[1] >= 'A' && path.data[1] <= 'Z'));
        if (local && native) selected = vstr_from_buf(path.data+1u,path.len-1u);
    }
    gty_owned_bytes owned={0};
    status=gty_owned_bytes_copy(gty_app_retained_allocator(app->process),selected,GTY_CONFIG_MAX_PATH_BYTES,&owned);
    if (status!=GTY_OK) return status;
    gty_owned_bytes_destroy(&launch->directory); launch->directory=owned;
    return GTY_OK;
}

static gty_status gty_app_new_tab(void *context) {
    gty_app *app = context;
    size_t active = gty_app_active_tab(app);
    if (active == SIZE_MAX) return GTY_INVALID_STATE;
    gty_app_launch launch = {0};
    gty_status status = gty_app_launch_copy(gty_app_retained_allocator(app->process),&app->tab_set.items[active].launch,&launch);
    if (status == GTY_OK) status = gty_app_inherit_directory(app,&launch);
    if (status == GTY_OK) status = gty_app_new_tab_launch(app, &launch);
    gty_app_launch_destroy(&launch); return status;
}

/* Adopts launch only after activation commits; caller retains it on failure. */
static gty_status gty_app_new_tab_launch(gty_app *app, gty_app_launch *launch) {
    if (app->tab_transfer_active) return GTY_INVALID_STATE;
    gty_session *candidate = NULL;
    gty_tab_registration *identity = NULL;
    gty_app_tab tab = {0}; gty_app_tab_set next = {0};
    gty_count_reservation reservation = {0};
    bool committed = false;
    if (app->lifecycle.stopping || app->input.composing || app->render_thread == NULL || app->profile_dialog != NULL) return GTY_INVALID_STATE;
    if (gty_count_budget_available(&app->process->tabs) == 0u || gty_count_budget_available(&app->process->sessions) == 0u ||
        app->tab_set.model.next_id == UINT32_MAX) return GTY_CAPACITY_EXCEEDED;
    bool room;
    gty_status status = gty_app_session_room(app, &room);
    if (status != GTY_OK) return status;
    if (!room) return GTY_CAPACITY_EXCEEDED;
    status = gty_count_budget_reserve(&app->process->tabs, 1u, &reservation);
    if (status != GTY_OK) return status;
    status = gty_app_tabs_clone(app, app->tab_set.model.count+1u, &next);
    if (status != GTY_OK) goto done;
    uint32_t id;
    status = gty_window_tabs_append(&next.model, next.capacity, &id);
    if (status != GTY_OK) goto done;
    status = gty_tab_registration_create(app->process->tab_registry, &reservation, &identity);
    if (status != GTY_OK) goto done;
    status = gty_app_spawn(app, launch, &candidate);
    if (status != GTY_OK) goto done;
    status = gty_app_tab_init(&tab, candidate, id);
    if (status != GTY_OK) goto done;
    tab.identity = identity;
    if (launch->title.bytes.data != NULL) {
        status=gty_owned_bytes_copy((stl_allocator){app->process,gty_app_cpu_allocate,gty_app_cpu_deallocate},launch->title.bytes,GTY_APP_MAX_TAB_NAME_BYTES,&tab.name);
        if (status!=GTY_OK) goto done;
    }
    tab.launch = *launch; /* Borrow until ownership commit below. */
    next.items[next.model.selected] = tab;
    status = gty_app_activate(app, &next, NULL, &committed);
    if (committed) {
        *launch = (gty_app_launch){0};
        gty_status ui_status = gty_app_tabs_rebuild(app);
        if (ui_status == GTY_OK) ui_status = gty_app_scrollbar(app);
        if (ui_status != GTY_OK) { gty_app_surface_failed(app, ui_status); status = ui_status; }
    }
done:
    if (!committed) { gty_session_destroy(candidate); gty_owned_bytes_destroy(&tab.name); gty_tab_registration_destroy(identity); }
    gty_app_tabs_discard(&next); gty_count_reservation_cancel(&reservation);
    return status;
}

static gty_status gty_app_profile_text(stl_allocator allocator, HWND dialog, int control, vstr text) {
    if (!gty_allocator_valid(allocator) || !vstr_is_valid(text)) return GTY_INVALID_ARGUMENT;
    if (text.len > INT_MAX) return GTY_CAPACITY_EXCEEDED;
    if (text.len!=0u && memchr(text.data,0,text.len)!=NULL) return GTY_INVALID_DATA;
    int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data, (int)text.len, NULL, 0);
    if (units <= 0) return GTY_INVALID_DATA;
    if (units > 32766) return GTY_CAPACITY_EXCEEDED;
    void *storage=NULL; size_t bytes=0u;
    gty_status status=gty_array_allocate(allocator,(size_t)units+1u,sizeof(wchar_t),&storage,&bytes);
    if (status!=GTY_OK) return status;
    wchar_t *wide=storage;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data, (int)text.len, wide, units) != units) status = GTY_INVALID_DATA;
    else {
        wide[units] = L'\0';
        if (!SetDlgItemTextW(dialog, control, wide)) status = GTY_DEPENDENCY_ERROR;
    }
    allocator.deallocate(allocator.context,storage,bytes); return status;
}
static gty_status gty_app_profile_preview(gty_app *app) {
    LRESULT index = SendDlgItemMessageW(app->profile_dialog, GTY_IDC_PROFILES_LIST, LB_GETCURSEL, 0u, 0);
    if (index < 0) return GTY_INVALID_STATE;
    gty_app_launch launch = {0};
    gty_status status = gty_app_profile_launch(gty_app_retained_allocator(app->process),app,(size_t)index,&launch);
    stl_allocator allocator={app->process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
    if (status == GTY_OK) status = gty_app_profile_text(allocator,app->profile_dialog, GTY_IDC_PROFILES_COMMAND, launch.command.bytes);
    if (status == GTY_OK) status = gty_app_profile_text(allocator,app->profile_dialog, GTY_IDC_PROFILES_DIRECTORY, launch.directory.bytes);
    gty_app_launch_destroy(&launch); return status;
}
static gty_status gty_app_profile_create(gty_app *app) {
    LRESULT index = SendDlgItemMessageW(app->profile_dialog, GTY_IDC_PROFILES_LIST, LB_GETCURSEL, 0u, 0);
    if (index < 0) return GTY_INVALID_STATE;
    gty_app_launch launch = {0};
    gty_status status = gty_app_profile_launch(gty_app_retained_allocator(app->process),app,(size_t)index,&launch);
    if (status == GTY_OK && !DestroyWindow(app->profile_dialog)) status = GTY_DEPENDENCY_ERROR;
    if (status == GTY_OK) status = gty_app_new_tab_launch(app, &launch);
    gty_app_launch_destroy(&launch); return status;
}
static INT_PTR CALLBACK gty_app_profiles_proc(HWND dialog, UINT message, WPARAM wparam, LPARAM lparam) {
    gty_app *app = (gty_app *)GetWindowLongPtrW(dialog, DWLP_USER);
    if (message == WM_INITDIALOG) {
        app = (gty_app *)lparam; app->profile_dialog = dialog;
        (void)SetWindowLongPtrW(dialog, DWLP_USER, (LONG_PTR)app);
        HWND list = GetDlgItem(dialog, GTY_IDC_PROFILES_LIST);
        for (size_t i = 0u; i < gty_config_profile_count(app->config_source); ++i) {
            const gty_profile_config *profile;
            app->profile_start_status = gty_config_profile_at(app->config_source, i, &profile);
            if (app->profile_start_status != GTY_OK) return TRUE;
            gty_owned_bytes label={0}; const vstr fields[]={profile->title,profile->id};
            stl_allocator allocator={app->process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
            app->profile_start_status=gty_win32_text_allocate(allocator,3u,fields,2u,
                GTY_PROFILE_MAX_TITLE_BYTES+GTY_PROFILE_MAX_ID_BYTES+3u,&label);
            if (app->profile_start_status==GTY_OK) app->profile_start_status=gty_win32_text_complete(&label,
                fmt((char *)label.bytes.data,label.bytes.len+1u,"{} ({})",fields[0],fields[1]));
            if (app->profile_start_status!=GTY_OK) return TRUE;
            wchar_t wide[GTY_PROFILE_MAX_TITLE_BYTES + GTY_PROFILE_MAX_ID_BYTES + 4u];
            int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, label.bytes.data, -1, wide, (int)(sizeof(wide)/sizeof(*wide)));
            gty_owned_bytes_destroy(&label);
            if (units <= 0) { app->profile_start_status = GTY_INVALID_DATA; return TRUE; }
            if (SendMessageW(list, LB_ADDSTRING, 0u, (LPARAM)wide) < 0) { app->profile_start_status = GTY_OUT_OF_MEMORY; return TRUE; }
        }
        if (SendMessageW(list, LB_SETCURSEL, 0u, 0) == LB_ERR) { app->profile_start_status = GTY_DEPENDENCY_ERROR; return TRUE; }
        app->profile_start_status = gty_app_profile_preview(app);
        (void)SetFocus(list); return FALSE;
    }
    if (app == NULL) return FALSE;
    if (message == WM_DESTROY) {
        app->profile_dialog = NULL; app->profile_gate.active = false;
        if (!app->lifecycle.stopping) {
            (void)EnableWindow(app->window, TRUE);
            if (app->find_dialog != NULL) (void)EnableWindow(app->find_dialog, TRUE);
            (void)SetFocus(app->window);
        }
        return TRUE;
    }
    if ((!gty_window_accept_work(&app->lifecycle) || app->process->control.failure != GTY_OK) && message != WM_CLOSE) return FALSE;
    if (message == WM_CLOSE || (message == WM_COMMAND && LOWORD(wparam) == IDCANCEL)) {
        if (!DestroyWindow(dialog)) gty_app_input_result(app, GTY_DEPENDENCY_ERROR);
        return TRUE;
    }
    if (message == WM_COMMAND) {
        if (LOWORD(wparam) == IDOK || (LOWORD(wparam) == GTY_IDC_PROFILES_LIST && HIWORD(wparam) == LBN_DBLCLK)) {
            gty_app_input_result(app, gty_app_profile_create(app)); return TRUE;
        }
        if (LOWORD(wparam) == GTY_IDC_PROFILES_LIST && HIWORD(wparam) == LBN_SELCHANGE) {
            gty_app_input_result(app, gty_app_profile_preview(app)); return TRUE;
        }
    }
    return FALSE;
}
static gty_status gty_app_profiles(void *context) {
    gty_app *app = context;
    if (app->lifecycle.stopping || app->input.composing || app->termio == NULL || app->palette_dialog != NULL ||
        app->rename_dialog != NULL || app->links_dialog != NULL) return GTY_INVALID_STATE;
    if (app->profile_dialog != NULL) {
        (void)SetForegroundWindow(app->profile_dialog);
        (void)SetFocus(GetDlgItem(app->profile_dialog, GTY_IDC_PROFILES_LIST)); return GTY_OK;
    }
    if (gty_config_profile_count(app->config_source) == 0u) return GTY_INVALID_STATE;
    if (gty_count_budget_available(&app->process->tabs) == 0u || gty_count_budget_available(&app->process->sessions) == 0u || app->tab_set.model.next_id == UINT32_MAX)
        return GTY_CAPACITY_EXCEEDED;
    bool room;
    gty_status status = gty_app_session_room(app, &room);
    if (status != GTY_OK) return status;
    if (!room) return GTY_CAPACITY_EXCEEDED;
    status = gty_app_cancel_tab_drag(app); if (status != GTY_OK) return status;
    gty_app_cancel_divider(app); app->input.high_surrogate = 0u;
    app->profile_gate.active = true; app->profile_start_status = GTY_OK;
    HWND dialog = CreateDialogParamW(app->instance, MAKEINTRESOURCEW(GTY_IDD_PROFILES), app->window, gty_app_profiles_proc, (LPARAM)app);
    status = dialog == NULL ? GTY_DEPENDENCY_ERROR : app->profile_start_status;
    if (app->process->control.failure != GTY_OK) status = app->process->control.failure;
    if (status != GTY_OK) {
        if (dialog != NULL) (void)DestroyWindow(dialog);
        app->profile_gate.active = false; return status;
    }
    (void)EnableWindow(app->window, FALSE);
    if (app->find_dialog != NULL) (void)EnableWindow(app->find_dialog, FALSE);
    (void)ShowWindow(dialog, SW_SHOWNORMAL); return GTY_OK;
}

static gty_status gty_app_close_index(gty_app *app, size_t index) {
    if (app->tab_transfer_active) return GTY_INVALID_STATE;
    gty_app_tab victim;
    bool committed;
    gty_status status;
    if (index >= app->tab_set.model.count) return GTY_INVALID_ARGUMENT;
    if (app->tab_set.model.count == 1u) { (void)PostMessageW(app->window, WM_CLOSE, 0u, 0); return GTY_OK; }
    victim = app->tab_set.items[index];
    gty_app_tab_set next = {0};
    status = gty_app_tabs_clone(app, app->tab_set.model.count, &next);
    if (status != GTY_OK) return status;
    status = gty_window_tabs_remove(&next.model, index);
    if (status != GTY_OK) { gty_app_tabs_discard(&next); return status; }
    memmove(next.items + index, next.items + index + 1u, (app->tab_set.model.count-index-1u)*sizeof(next.items[0]));
    next.items[next.model.count] = (gty_app_tab){0};
    status = gty_app_activate(app, &next, NULL, &committed);
    gty_app_tabs_discard(&next);
    if (!committed) return status;
    for (size_t pane = 0u; pane < GTY_SPLIT_MAX_PANES; ++pane) gty_session_destroy(victim.owners[pane]);
    gty_owned_bytes_destroy(&victim.name);
    gty_app_launch_destroy(&victim.launch);
    gty_tab_registration_destroy(victim.identity);
    {
        gty_status ui_status = gty_app_tabs_rebuild(app);
        if (ui_status == GTY_OK) ui_status = gty_app_scrollbar(app);
        if (ui_status != GTY_OK) { gty_app_surface_failed(app, ui_status); return ui_status; }
    }
    return status;
}

static gty_status gty_app_close_tab(void *context) {
    gty_app *app = context;
    if (app->input.composing || app->lifecycle.stopping) return GTY_INVALID_STATE;
    return gty_app_close_index(app, gty_app_active_tab(app));
}

static gty_status gty_app_select_tab(gty_app *app, size_t index) {
    bool committed;
    gty_status status;
    if (app->input.composing || app->palette_dialog != NULL || app->profile_dialog != NULL || index >= app->tab_set.model.count) return GTY_INVALID_STATE;
    if (index == app->tab_set.model.selected) return GTY_OK;
    gty_app_tab_set next = gty_app_tabs_borrow(&app->tab_set);
    status = gty_window_tabs_select(&next.model, index);
    if (status != GTY_OK) return status;
    status = gty_app_activate(app, &next, NULL, &committed);
    if (committed) {
        (void)SendMessageW(app->tab_control, TCM_SETCURSEL, index, 0);
        gty_status ui_status = gty_app_scrollbar(app);
        if (ui_status != GTY_OK) { gty_app_surface_failed(app, ui_status); return ui_status; }
        (void)SetFocus(app->window);
    }
    return status;
}

static gty_status gty_app_cycle_tab(void *context, bool backwards) {
    gty_app *app = context;
    size_t next;
    gty_status status = gty_window_tabs_neighbor(&app->tab_set.model, backwards, &next);
    return status == GTY_OK ? gty_app_select_tab(app, next) : status;
}

static size_t gty_app_pane_slot(const gty_app_tab *tab, gty_termio *termio) {
    size_t p;
    for (p = 0u; p < GTY_SPLIT_MAX_PANES; ++p) if (gty_session_io(tab->owners[p]) == termio) return p;
    return SIZE_MAX;
}

static gty_status gty_app_reorder_tab(gty_app *app, size_t from, size_t to) {
    if (app->tab_transfer_active) return GTY_INVALID_STATE;
    gty_app_tab moved;
    gty_status status;
    if (app->lifecycle.stopping || app->lifecycle.failure != GTY_OK || app->input.composing || app->palette_dialog != NULL ||
        app->links_dialog != NULL || app->rename_dialog != NULL) return GTY_INVALID_STATE;
    if (from >= app->tab_set.model.count || to >= app->tab_set.model.count) return GTY_INVALID_ARGUMENT;
    status = gty_app_cancel_tab_drag(app);
    if (status != GTY_OK) return status;
    if (from == to) return GTY_OK;
    gty_app_tab_set next = {0};
    status = gty_app_tabs_clone(app, app->tab_set.model.count, &next);
    if (status != GTY_OK) return status;
    status = gty_window_tabs_reorder(&next.model, from, to);
    if (status != GTY_OK) { gty_app_tabs_discard(&next); return status; }
    moved = next.items[from];
    if (from < to) memmove(next.items + from, next.items + from + 1u, (to - from) * sizeof(moved));
    else memmove(next.items + to + 1u, next.items + to, (from - to) * sizeof(moved));
    next.items[to] = moved;
    gty_app_publish_tabs(app, &next, NULL);
    /* Only GUI record order changes. Worker borrows name the same live sources;
     * native control failure after this commit terminates, without rolling back. */
    status = gty_app_tabs_rebuild(app);
    if (status != GTY_OK) gty_app_surface_failed(app, status);
    return status;
}

static gty_status gty_app_move_tab(void *context, bool left) {
    gty_app *app = context;
    size_t active = gty_app_active_tab(app);
    if (active == SIZE_MAX || (left ? active == 0u : active + 1u >= app->tab_set.model.count))
        return GTY_INVALID_STATE;
    return gty_app_reorder_tab(app, active, left ? active - 1u : active + 1u);
}

static gty_status gty_app_tab_hit(gty_app *app, LPARAM point, int *out) {
    TCHITTESTINFO hit = {{GET_X_LPARAM(point), GET_Y_LPARAM(point)}, 0u};
    RECT client;
    if (!GetClientRect(app->tab_control, &client)) return GTY_DEPENDENCY_ERROR;
    if (!PtInRect(&client, hit.pt)) { *out = -1; return GTY_OK; }
    LRESULT index = SendMessageW(app->tab_control, TCM_HITTEST, 0u, (LPARAM)&hit);
    if (index < -1 || index >= (LRESULT)app->tab_set.model.count) return GTY_INVALID_STATE;
    *out = (int)index;
    return GTY_OK;
}

static bool gty_app_tab_drag_ready(const gty_app *app) {
    return app->window != NULL && app->tab_control != NULL && app->render_thread != NULL &&
        gty_window_accept_work(&app->lifecycle) && !app->lifecycle.opening && !app->tab_transfer_active &&
        !gty_process_stopping(&app->process->control) && app->process->control.failure == GTY_OK &&
        !app->process->migrating && !app->process->restoring && !app->process->checkpoint_gate.active &&
        !app->process->quick_executing && !app->process->notification_activating && !app->process->notification_polling &&
        !app->config_reloading && !app->applying_appearance && !app->applying_dpi && !app->native_sizing &&
        !app->native_menu_loop && !app->drop_active && !app->vi_transition && !app->hint_loading && !app->divider_applying &&
        !app->input.composing && app->palette_dialog == NULL && app->links_dialog == NULL &&
        app->rename_dialog == NULL && app->profile_dialog == NULL && app->tab_set.model.count != 0u;
}

/* HWND is an observation, never a foreign owner pointer. Registered tokens are
 * resolved again at commit; no app/record borrow survives a native callback. */
static gty_status gty_app_tab_target_at(gty_app *source, POINT point, HWND observed, gty_tab_drop_target *out) {
    *out = (gty_tab_drop_target){0};
    if (!gty_app_tab_drag_ready(source)) return GTY_OK;
    HWND root = observed != NULL ? GetAncestor(observed,GA_ROOTOWNER) : NULL;
    for (size_t i = 0u; i < gty_app_surface_capacity(source->process); ++i) {
        gty_app *destination = gty_app_surface_at(source->process,i);
        if (destination == NULL || destination == source || destination->window == NULL ||
            (observed != destination->window && root != destination->window && !IsChild(destination->window,observed))) continue;
        if (!gty_app_tab_drag_ready(destination)) return GTY_OK;
        RECT strip;
        if (!GetWindowRect(destination->tab_control,&strip)) return GTY_DEPENDENCY_ERROR;
        if (!PtInRect(&strip,point)) return GTY_OK;
        POINT local = point;
        if (!ScreenToClient(destination->tab_control,&local)) return GTY_DEPENDENCY_ERROR;
        size_t before = destination->tab_set.model.count;
        for (size_t j = 0u; j < destination->tab_set.model.count; ++j) {
            RECT item;
            if (!SendMessageW(destination->tab_control,TCM_GETITEMRECT,j,(LPARAM)&item)) return GTY_DEPENDENCY_ERROR;
            if (local.x < item.left+(item.right-item.left)/2) { before = j; break; }
        }
        *out = (gty_tab_drop_target){GTY_TAB_DROP_MERGE,destination->registry_token,before}; return GTY_OK;
    }
    RECT strip, window;
    if (!GetWindowRect(source->tab_control,&strip) || !GetWindowRect(source->window,&window)) return GTY_DEPENDENCY_ERROR;
    if (PtInRect(&strip,point)) {
        POINT local = point;
        if (!ScreenToClient(source->tab_control,&local)) return GTY_DEPENDENCY_ERROR;
        int hit;
        gty_status status = gty_app_tab_hit(source,MAKELPARAM(local.x,local.y),&hit);
        if (status != GTY_OK) return status;
        if (hit >= 0) *out = (gty_tab_drop_target){GTY_TAB_DROP_REORDER,source->registry_token,(size_t)hit};
    } else if (!PtInRect(&window,point) && gty_app_has_surface_room(source->process) &&
        (source->tab_set.model.count == 1u || gty_count_budget_available(&source->process->threads) != 0u))
        out->kind = GTY_TAB_DROP_DETACH;
    return GTY_OK;
}

static gty_status gty_app_tab_preview(gty_app *app, const gty_tab_drop_target *target) {
    gty_status status = gty_app_tab_preview_clear(app);
    if (status != GTY_OK) return status;
    app->tab_drag_drop = target->kind;
    if (target->kind == GTY_TAB_DROP_MERGE) {
        gty_window_binding binding;
        if (gty_window_registry_lookup(app->process->windows,target->window,&binding) != GTY_OK || binding.owner == NULL) return GTY_OK;
        gty_app *destination = binding.owner;
        destination->tab_drop_before = target->position; destination->tab_drop_mark = true;
        app->tab_drag_target = target->window;
        if (!InvalidateRect(destination->tab_control,NULL,FALSE)) return GTY_DEPENDENCY_ERROR;
    }
    return GTY_OK;
}

static gty_status gty_app_tab_drag_cursor(gty_tab_drop_kind kind) {
    LPCSTR shape = kind == GTY_TAB_DROP_MERGE ? IDC_HAND : kind == GTY_TAB_DROP_DETACH ? IDC_SIZEALL :
        kind == GTY_TAB_DROP_REORDER ? IDC_SIZEWE : IDC_NO;
    HCURSOR cursor = LoadCursorA(NULL, shape);
    if (cursor == NULL) return GTY_DEPENDENCY_ERROR;
    (void)SetCursor(cursor); return GTY_OK;
}

/* Draw and hit-test the same native rectangle, including the selected tab's
 * extra border. The icon is smaller than its non-overlapping 24-DIP target. */
static gty_status gty_app_tab_close_rect(gty_app *app, size_t index, RECT *out) {
    RECT item;
    if (!SendMessageW(app->tab_control,TCM_GETITEMRECT,index,(LPARAM)&item)) return GTY_DEPENDENCY_ERROR;
    UINT dpi = GetDpiForWindow(app->tab_control);
    int side = MulDiv(GTY_APP_TAB_CLOSE_DIP,(int)dpi,96), gap = MulDiv(GTY_APP_TAB_PADDING_DIP,(int)dpi,96);
    if (dpi == 0u || side <= 0 || gap <= 0 || item.right-item.left < side+2*gap || item.bottom-item.top < side)
        return GTY_INVALID_DATA;
    LONG top = item.top+(item.bottom-item.top-side)/2;
    *out = (RECT){item.right-gap-side,top,item.right-gap,top+side};
    return GTY_OK;
}

static gty_status gty_app_tab_close_hit(gty_app *app, LPARAM point, int *out) {
    int index;
    gty_status status = gty_app_tab_hit(app,point,&index);
    if (status != GTY_OK) return status;
    if (index >= 0) {
        RECT button;
        status = gty_app_tab_close_rect(app,(size_t)index,&button);
        if (status != GTY_OK) return status;
        if (!PtInRect(&button,(POINT){GET_X_LPARAM(point),GET_Y_LPARAM(point)})) index = -1;
    }
    *out = index; return GTY_OK;
}

static gty_status gty_app_draw_tab(gty_app *app, const DRAWITEMSTRUCT *draw) {
    wchar_t label[GTY_VT_MAX_TITLE_BYTES+32];
    TCITEMW item = {.mask=TCIF_TEXT,.pszText=label,.cchTextMax=(int)(sizeof(label)/sizeof(*label))};
    RECT button, text = draw->rcItem;
    if (draw->itemID >= app->tab_set.model.count) return GTY_INVALID_STATE;
    gty_status status = gty_app_tab_close_rect(app,draw->itemID,&button);
    if (status != GTY_OK) return status;
    uint32_t tab_id = app->tab_set.items[draw->itemID].id;
    if (!SendMessageW(app->tab_control,TCM_GETITEMW,draw->itemID,(LPARAM)&item)) return GTY_DEPENDENCY_ERROR;
    int saved = SaveDC(draw->hDC);
    if (saved == 0) return GTY_DEPENDENCY_ERROR;
    int gap = MulDiv(GTY_APP_TAB_PADDING_DIP,(int)GetDpiForWindow(app->tab_control),96);
    text.left += 2*gap; text.right = button.left-gap;
    UINT flags = DFCS_CAPTIONCLOSE | DFCS_FLAT;
    if (tab_id == app->tab_close_hot) flags |= DFCS_HOT;
    if (tab_id == app->tab_close_id && tab_id == app->tab_close_hot) flags |= DFCS_PUSHED;
    RECT icon = button; (void)InflateRect(&icon,-gap,-gap);
    if (!FillRect(draw->hDC,&draw->rcItem,GetSysColorBrush((draw->itemState&ODS_SELECTED) ? COLOR_WINDOW : COLOR_BTNFACE)) ||
        SetBkMode(draw->hDC,TRANSPARENT) == 0 ||
        SetTextColor(draw->hDC,GetSysColor((draw->itemState&ODS_SELECTED) ? COLOR_WINDOWTEXT : COLOR_BTNTEXT)) == CLR_INVALID ||
        DrawTextW(draw->hDC,label,-1,&text,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX) == 0 ||
        !DrawFrameControl(draw->hDC,&icon,DFC_CAPTION,flags)) status = GTY_DEPENDENCY_ERROR;
    if (status == GTY_OK && (draw->itemState&ODS_FOCUS) && !DrawFocusRect(draw->hDC,&text)) status = GTY_DEPENDENCY_ERROR;
    if (status == GTY_OK && app->tab_drop_mark && (draw->itemID == app->tab_drop_before ||
        (app->tab_drop_before == app->tab_set.model.count && draw->itemID+1u == app->tab_drop_before))) {
        int width = MulDiv(2,(int)GetDpiForWindow(app->tab_control),96);
        RECT marker = draw->rcItem;
        if (app->tab_drop_before == app->tab_set.model.count) marker.left = marker.right-width;
        else marker.right = marker.left+width;
        if (!FillRect(draw->hDC,&marker,GetSysColorBrush(COLOR_HIGHLIGHT))) status = GTY_DEPENDENCY_ERROR;
    }
    if (!RestoreDC(draw->hDC,saved) && status == GTY_OK) status = GTY_DEPENDENCY_ERROR;
    return status;
}

static LRESULT CALLBACK gty_app_tab_proc(HWND window, UINT message, WPARAM wparam,
    LPARAM lparam, UINT_PTR id, DWORD_PTR context) {
    gty_app *app = (gty_app *)context;
    gty_status status = GTY_OK;
    if (message == WM_NCDESTROY) {
        status = gty_app_cancel_tab_drag(app);
        if (!RemoveWindowSubclass(window, gty_app_tab_proc, id) && status == GTY_OK)
            status = GTY_DEPENDENCY_ERROR;
        gty_app_input_result(app, status);
        return DefSubclassProc(window, message, wparam, lparam);
    }
    if (message == WM_CAPTURECHANGED) {
        gty_app_input_result(app,gty_app_cancel_tab_drag(app));
    } else if (message == WM_CANCELMODE) {
        gty_app_input_result(app, gty_app_cancel_tab_drag(app));
    }
    if (message == WM_KEYDOWN && wparam == VK_ESCAPE && (app->tab_drag_id != 0u || app->tab_close_id != 0u)) {
        gty_app_input_result(app, gty_app_cancel_tab_drag(app)); return 0;
    }
    if (app->lifecycle.stopping || app->lifecycle.failure != GTY_OK || app->rename_dialog != NULL || app->tab_transfer_active) {
        if ((message >= WM_MOUSEFIRST && message <= WM_MOUSELAST) || message == WM_KEYDOWN || message == WM_SYSKEYDOWN)
            return 0;
        return DefSubclassProc(window, message, wparam, lparam);
    }
    if (message == WM_LBUTTONDBLCLK) {
        int hit = -1, close = -1;
        status = gty_app_cancel_tab_drag(app);
        if (status == GTY_OK) status = gty_app_tab_hit(app,lparam,&hit);
        if (status == GTY_OK) status = gty_app_tab_close_hit(app,lparam,&close);
        if (status == GTY_OK && hit >= 0 && close < 0 && !app->input.composing && app->palette_dialog == NULL &&
            app->links_dialog == NULL && app->profile_dialog == NULL) {
            uint32_t tab_id = app->tab_set.items[hit].id;
            status = gty_app_select_tab(app,(size_t)hit);
            size_t selected = gty_app_active_tab(app);
            if (status == GTY_OK && (selected == SIZE_MAX || app->tab_set.items[selected].id != tab_id)) status = GTY_INVALID_STATE;
            if (status == GTY_OK) status = gty_app_rename_tab(app);
        }
        gty_app_input_result(app,status); return 0;
    }
    if (message == WM_LBUTTONDOWN) {
        int hit;
        status = gty_app_cancel_tab_drag(app);
        if (status != GTY_OK) { gty_app_input_result(app, status); return 0; }
        status = gty_app_tab_hit(app, lparam, &hit);
        if (status != GTY_OK) { gty_app_input_result(app, status); return 0; }
        int close = -1;
        status = gty_app_tab_close_hit(app,lparam,&close);
        if (status != GTY_OK) { gty_app_input_result(app,status); return 0; }
        if (close >= 0) {
            if (app->input.composing || app->palette_dialog != NULL || app->links_dialog != NULL || app->profile_dialog != NULL) return 0;
            app->tab_close_id = app->tab_close_hot = app->tab_set.items[close].id;
            (void)SetCapture(window);
            if (GetCapture() != window) { app->tab_close_id = app->tab_close_hot = 0u; status = GTY_DEPENDENCY_ERROR; }
            else if (!InvalidateRect(window,NULL,FALSE)) status = GTY_DEPENDENCY_ERROR;
            gty_app_input_result(app,status); return 0;
        }
        /* Preserve the native click/TCN_SELCHANGE path before arming a gesture. */
        LRESULT result = DefSubclassProc(window, message, wparam, lparam);
        if (hit < 0 || !gty_app_tab_drag_ready(app)) return result;
        UINT dpi = GetDpiForWindow(window);
        if (dpi == 0u) { gty_app_input_result(app, GTY_DEPENDENCY_ERROR); return result; }
        int cx = GetSystemMetricsForDpi(SM_CXDRAG, dpi), cy = GetSystemMetricsForDpi(SM_CYDRAG, dpi);
        if (cx <= 0 || cy <= 0) { gty_app_input_result(app, GTY_DEPENDENCY_ERROR); return result; }
        app->tab_drag_id = app->tab_set.items[hit].id;
        app->tab_drag_origin = (POINT){GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        app->tab_drag_threshold = (SIZE){cx, cy}; app->tab_dragging = false;
        (void)SetCapture(window);
        if (GetCapture() != window) {
            app->tab_drag_id = 0u;
            gty_app_input_result(app, GTY_DEPENDENCY_ERROR);
        }
        return result;
    }
    if (message == WM_MOUSELEAVE) {
        app->tab_close_hot = 0u;
        if (!InvalidateRect(window,NULL,FALSE)) gty_app_input_result(app,GTY_DEPENDENCY_ERROR);
    }
    if (message == WM_MOUSEMOVE && app->tab_drag_id == 0u) {
        int close = -1;
        status = gty_app_tab_close_hit(app,lparam,&close);
        uint32_t hot = status == GTY_OK && close >= 0 ? app->tab_set.items[close].id : 0u;
        if (hot != app->tab_close_hot) {
            app->tab_close_hot = hot;
            if (!InvalidateRect(window,NULL,FALSE) && status == GTY_OK) status = GTY_DEPENDENCY_ERROR;
            if (hot != 0u) {
                TRACKMOUSEEVENT track = {sizeof(track),TME_LEAVE,window,0u};
                if (!TrackMouseEvent(&track) && status == GTY_OK) status = GTY_DEPENDENCY_ERROR;
            }
        }
        if (app->tab_close_id != 0u && (wparam&MK_LBUTTON) == 0u) {
            gty_status canceled = gty_app_cancel_tab_drag(app);
            if (status == GTY_OK) status = canceled;
        }
        gty_app_input_result(app,status);
        if (app->tab_close_id != 0u || status != GTY_OK) return 0;
    }
    if (message == WM_LBUTTONUP && app->tab_close_id != 0u) {
        uint32_t pressed = app->tab_close_id;
        int close = -1;
        status = gty_app_tab_close_hit(app,lparam,&close);
        bool activate = status == GTY_OK && close >= 0 && app->tab_set.items[close].id == pressed;
        gty_status canceled = gty_app_cancel_tab_drag(app);
        if (status == GTY_OK) status = canceled;
        if (status == GTY_OK && activate) {
            size_t index = gty_app_tab_id(app,pressed);
            if (index != SIZE_MAX && !app->input.composing && app->palette_dialog == NULL && app->links_dialog == NULL &&
                app->profile_dialog == NULL && app->rename_dialog == NULL) status = gty_app_close_index(app,index);
        }
        gty_app_input_result(app,status); return 0;
    }
    if (message == WM_MOUSEMOVE && app->tab_drag_id != 0u) {
        if ((wparam & MK_LBUTTON) == 0u) status = gty_app_cancel_tab_drag(app);
        else {
            int dx = GET_X_LPARAM(lparam) - app->tab_drag_origin.x;
            int dy = GET_Y_LPARAM(lparam) - app->tab_drag_origin.y;
            if (abs(dx) >= app->tab_drag_threshold.cx || abs(dy) >= app->tab_drag_threshold.cy)
                app->tab_dragging = true;
            if (app->tab_dragging) {
                POINT point = {GET_X_LPARAM(lparam),GET_Y_LPARAM(lparam)};
                gty_tab_drop_target target;
                if (!ClientToScreen(window,&point)) status = GTY_DEPENDENCY_ERROR;
                else status = gty_app_tab_target_at(app,point,WindowFromPoint(point),&target);
                if (status == GTY_OK) status = gty_app_tab_preview(app,&target);
                if (status == GTY_OK) status = gty_app_tab_drag_cursor(app->tab_drag_drop);
            }
        }
        gty_app_input_result(app, status); return 0;
    }
    if (message == WM_SETCURSOR && app->tab_dragging) {
        gty_app_input_result(app, gty_app_tab_drag_cursor(app->tab_drag_drop)); return TRUE;
    }
    if (message == WM_LBUTTONUP && app->tab_drag_id != 0u) {
        uint32_t source_id = app->tab_drag_id;
        bool dragging = app->tab_dragging;
        POINT point = {GET_X_LPARAM(lparam),GET_Y_LPARAM(lparam)};
        if (dragging && !ClientToScreen(window,&point)) status = GTY_DEPENDENCY_ERROR;
        /* Native release may clear capture and our flags; retain only ID/point. */
        LRESULT result = DefSubclassProc(window, message, wparam, lparam);
        gty_status released = gty_app_cancel_tab_drag(app);
        if (status == GTY_OK) status = released;
        if (status == GTY_OK && dragging) {
            gty_tab_drop_target target;
            status = gty_app_tab_target_at(app,point,WindowFromPoint(point),&target);
            if (status == GTY_OK) status = gty_app_tab_drop(app,source_id,point,&target);
        }
        gty_app_input_result(app, status); return result;
    }
    if (message == WM_RBUTTONDOWN || message == WM_MBUTTONDOWN || message == WM_MOUSEWHEEL)
        gty_app_input_result(app, gty_app_cancel_tab_drag(app));
    return DefSubclassProc(window, message, wparam, lparam);
}

static gty_status gty_app_focus_pane(gty_app *app, gty_termio *termio) {
    size_t index = gty_app_active_tab(app);
    gty_app_tab candidate;
    bool committed;
    gty_status status;
    if (app->input.composing || app->palette_dialog != NULL || index == SIZE_MAX) return GTY_INVALID_STATE;
    if (termio == app->termio) return GTY_OK;
    candidate = app->tab_set.items[index];
    size_t slot = gty_app_pane_slot(&candidate, termio);
    if (slot == SIZE_MAX) return GTY_INVALID_ARGUMENT;
    status = gty_tab_topology_focus(&candidate.topology, (uint32_t)slot);
    if (status != GTY_OK) return status;
    candidate.title_valid = false;
    status = gty_app_activate_pane(app, &candidate, &committed);
    if (committed) {
        gty_status ui_status = gty_app_tab_titles(app);
        if (ui_status == GTY_OK) ui_status = gty_app_scrollbar(app);
        if (ui_status != GTY_OK) { gty_app_surface_failed(app, ui_status); return ui_status; }
    }
    return status;
}

static gty_status gty_app_split(void *context, bool vertical) {
    gty_app *app = context;
    if (app->tab_transfer_active) return GTY_INVALID_STATE;
    size_t index = gty_app_active_tab(app), slot;
    gty_app_tab candidate;
    gty_session *created = NULL;
    uint32_t cols, rows;
    bool committed;
    gty_status status;
    if (app->input.composing || app->lifecycle.stopping || index == SIZE_MAX) return GTY_INVALID_STATE;
    bool room;
    status = gty_app_session_room(app, &room);
    if (status != GTY_OK) return status;
    if (!room) return GTY_CAPACITY_EXCEEDED;
    candidate = app->tab_set.items[index];
    if (gty_app_tab_pane_count(&candidate) >= app->process->panes_per_tab_max) return GTY_CAPACITY_EXCEEDED;
    for (slot = 0u; slot < GTY_SPLIT_MAX_PANES; ++slot) if (candidate.owners[slot] == NULL) break;
    if (slot == GTY_SPLIT_MAX_PANES) return GTY_CAPACITY_EXCEEDED;
    status = gty_tab_topology_split(&candidate.topology, (uint32_t)slot, vertical);
    if (status != GTY_OK) return status;
    status = gty_split_minimum(&candidate.topology.split, &cols, &rows);
    if (status != GTY_OK) return status;
    if (cols > (app->render_layout.count ? app->render_layout.cols : app->cols) ||
        rows > (app->render_layout.count ? app->render_layout.rows : app->rows)) return GTY_CAPACITY_EXCEEDED;
    gty_app_launch launch = {0};
    status = gty_app_launch_copy(gty_app_retained_allocator(app->process),&candidate.launch,&launch);
    if (status == GTY_OK) status = gty_app_inherit_directory(app,&launch);
    if (status == GTY_OK) status = gty_app_spawn(app,&launch,&created);
    gty_app_launch_destroy(&launch);
    if (status != GTY_OK) return status;
    candidate.owners[slot] = created; candidate.title_valid = false;
    status = gty_app_activate_pane(app, &candidate, &committed);
    if (committed) {
        gty_status ui_status = gty_app_tab_titles(app);
        if (ui_status == GTY_OK) ui_status = gty_app_scrollbar(app);
        if (ui_status != GTY_OK) { gty_app_surface_failed(app, ui_status); return ui_status; }
    } else gty_session_destroy(created);
    return status;
}

static gty_status gty_app_close_pane_at(gty_app *app, size_t index, size_t pane) {
    gty_status drag_status = gty_app_cancel_tab_drag(app);
    if (drag_status != GTY_OK) return drag_status;
    gty_app_tab candidate = app->tab_set.items[index];
    gty_session *victim = candidate.owners[pane];
    bool committed = false;
    gty_status status = gty_tab_topology_remove(&candidate.topology, (uint32_t)pane);
    if (status == GTY_INVALID_STATE) return gty_app_close_index(app, index); /* Last pane. */
    if (status != GTY_OK) return status;
    candidate.owners[pane] = NULL;
    candidate.title_valid = false;
    if (index == gty_app_active_tab(app)) {
        status = gty_app_activate_pane(app, &candidate, &committed);
        if (!committed) return status;
    } else app->tab_set.items[index] = candidate;
    gty_session_destroy(victim);
    {
        gty_status ui_status = gty_app_tab_titles(app);
        if (ui_status == GTY_OK) ui_status = gty_app_scrollbar(app);
        if (ui_status != GTY_OK) { gty_app_surface_failed(app, ui_status); return ui_status; }
    }
    return status;
}

static gty_status gty_app_close_pane(void *context) {
    gty_app *app = context;
    size_t index = gty_app_active_tab(app);
    if (app->input.composing || app->lifecycle.stopping || index == SIZE_MAX) return GTY_INVALID_STATE;
    return gty_app_close_pane_at(app, index, gty_app_pane_slot(&app->tab_set.items[index], app->termio));
}

static gty_status gty_app_cycle_pane(void *context, bool backwards) {
    gty_app *app = context;
    size_t index = gty_app_active_tab(app); uint32_t slot;
    if (index == SIZE_MAX) return GTY_INVALID_STATE;
    gty_status status = gty_tab_topology_neighbor(&app->tab_set.items[index].topology, backwards, &slot);
    if (status != GTY_OK) return status;
    return gty_app_focus_pane(app, gty_session_io(app->tab_set.items[index].owners[slot]));
}

static gty_status gty_app_focus_direction(void *context, bool vertical, bool positive) {
    gty_app *app = context;
    size_t index = gty_app_active_tab(app); uint32_t slot;
    if (index == SIZE_MAX || app->input.composing || app->lifecycle.stopping) return GTY_INVALID_STATE;
    gty_status status = gty_tab_topology_direction(&app->tab_set.items[index].topology,
        app->render_layout.cols, app->render_layout.rows, vertical, positive, &slot);
    if (status != GTY_OK) return status;
    return gty_app_focus_pane(app, gty_session_io(app->tab_set.items[index].owners[slot]));
}

static gty_status gty_app_toggle_pane_zoom(void *context) {
    gty_app *app = context;
    size_t index = gty_app_active_tab(app);
    gty_app_tab candidate;
    bool committed;
    gty_status status;
    if (app->input.composing || app->lifecycle.stopping || index == SIZE_MAX) return GTY_INVALID_STATE;
    candidate = app->tab_set.items[index];
    status = gty_tab_topology_toggle_zoom(&candidate.topology);
    if (status != GTY_OK) return status;
    status = gty_app_activate_pane(app, &candidate, &committed);
    if (committed) {
        gty_status ui_status = gty_app_scrollbar(app);
        if (ui_status != GTY_OK) { gty_app_surface_failed(app, ui_status); return ui_status; }
    }
    return status;
}

static gty_status gty_app_reap_inspect(void *context, gty_window_session_inventory *out) {
    gty_app *app = context;
    if (out == NULL) return GTY_INVALID_ARGUMENT;
    if (app->tab_set.model.count > app->tab_set.capacity) return GTY_INVALID_DATA;
    *out = (gty_window_session_inventory){app->tab_set.model.count, GTY_SPLIT_MAX_PANES, gty_app_session_count(app)};
    return GTY_OK;
}
static bool gty_app_reap_slot(const gty_app *app, size_t tab, size_t slot) {
    return tab < app->tab_set.model.count && tab < app->tab_set.capacity && slot < GTY_SPLIT_MAX_PANES;
}
static gty_status gty_app_reap_poll(void *context, size_t tab, size_t slot, gty_window_session_observation *out) {
    gty_app *app = context;
    if (out == NULL || !gty_app_reap_slot(app, tab, slot)) return GTY_INVALID_ARGUMENT;
    gty_session *session = app->tab_set.items[tab].owners[slot];
    gty_window_session_observation value = {0};
    if (session != NULL) {
        uint32_t code;
        gty_status status = gty_session_poll_exit(session, &code);
        if (status == GTY_TIMEOUT) {
            gty_clipboard_port port = gty_clipboard_port_bind(app,&gty_native_clipboard_vtable);
            status = gty_session_service_clipboard(session,&port);
            if (status != GTY_OK) return status;
            value.phase = GTY_WINDOW_SESSION_RUNNING;
        }
        else if (status == GTY_OK) { value.phase = GTY_WINDOW_SESSION_EXITED; value.exit_code = code; }
        else return status;
    }
    *out = value;
    return GTY_OK;
}
static gty_status gty_app_reap_remove(void *context, size_t tab, size_t slot) {
    gty_app *app = context;
    if (!gty_app_reap_slot(app, tab, slot) || app->tab_set.items[tab].owners[slot] == NULL) return GTY_INVALID_ARGUMENT;
    return gty_app_close_pane_at(app, tab, slot);
}
static gty_status gty_app_reap_close(void *context, uint32_t code) {
    gty_app *app = context;
    if (app->window == NULL) return GTY_INVALID_STATE;
    gty_window_note_exit(&app->lifecycle, (int)code);
    return gty_app_window_request_close(app);
}
CMETA_IMPLEMENTS(gty_window_reap_backend, gty_app_reaper, 0u,
    .inspect = gty_app_reap_inspect, .poll = gty_app_reap_poll,
    .remove = gty_app_reap_remove, .close = gty_app_reap_close);
static gty_status gty_app_reap_tabs(gty_app *app) {
    return gty_window_reap_exits(&app->reaper, gty_window_reap_backend_bind(app, &gty_app_reaper_vtable));
}

static gty_status gty_app_apply_split(gty_app *app, const gty_split_layout *split, bool dragging) {
    size_t index = gty_app_active_tab(app);
    gty_app_tab candidate;
    bool committed;
    gty_status status;
    if (app->input.composing || app->lifecycle.stopping || index == SIZE_MAX) return GTY_INVALID_STATE;
    candidate = app->tab_set.items[index];
    status = gty_tab_topology_geometry(&candidate.topology, split);
    if (status != GTY_OK) return status;
    app->divider_applying = dragging;
    status = gty_app_activate_pane(app, &candidate, &committed);
    app->divider_applying = false;
    if (committed) {
        gty_status ui_status = gty_app_scrollbar(app);
        if (ui_status != GTY_OK) { gty_app_surface_failed(app, ui_status); return ui_status; }
    }
    return status;
}

static gty_status gty_app_resize_pane(void *context, bool vertical, bool positive) {
    gty_app *app = context;
    size_t index = gty_app_active_tab(app);
    bool changed;
    if (app->input.composing || index == SIZE_MAX || app->render_layout.count <= 1u) return GTY_INVALID_STATE;
    gty_tab_topology candidate = app->tab_set.items[index].topology;
    gty_status status = gty_tab_topology_resize(&candidate, app->render_layout.cols,
        app->render_layout.rows, vertical, positive, &changed);
    if (status != GTY_OK || !changed) return status;
    return gty_app_apply_split(app, &candidate.split, false);
}

static gty_status gty_app_equalize_panes(void *context) {
    gty_app *app = context;
    size_t index = gty_app_active_tab(app);
    if (app->input.composing || index == SIZE_MAX) return GTY_INVALID_STATE;
    gty_tab_topology candidate = app->tab_set.items[index].topology;
    gty_status status = gty_tab_topology_equalize(&candidate);
    if (status != GTY_OK) return status;
    return gty_app_apply_split(app, &candidate.split, false);
}

static gty_status gty_app_divider_at(gty_app *app, int x, int y, gty_split_divider *out, bool *hit) {
    size_t index = gty_app_active_tab(app);
    gty_split_divider dividers[GTY_SPLIT_MAX_PANES - 1];
    gty_font_metrics metrics;
    uint32_t count, i, col, row;
    gty_status status;
    *hit = false;
    if (x < 0 || y < 0 || index == SIZE_MAX || app->render_layout.count <= 1u) return GTY_OK;
    status = gty_font_get_metrics(app->font, &metrics);
    if (status != GTY_OK) return status;
    col = (uint32_t)x / metrics.cell_width; row = (uint32_t)y / metrics.cell_height;
    status = gty_split_dividers(&app->tab_set.items[index].topology.split, app->render_layout.cols, app->render_layout.rows, dividers, &count);
    if (status != GTY_OK) return status;
    for (i = 0u; i < count; ++i) {
        const gty_split_divider *d = &dividers[i];
        if ((d->vertical && col == d->position && row >= d->bounds.row && row - d->bounds.row < d->bounds.rows) ||
            (!d->vertical && row == d->position && col >= d->bounds.col && col - d->bounds.col < d->bounds.cols)) {
            *out = *d; *hit = true; break;
        }
    }
    return GTY_OK;
}

static gty_status gty_app_drag_position(gty_app *app, LPARAM point) {
    size_t index = gty_app_active_tab(app);
    gty_font_metrics metrics;
    gty_status metric_status = gty_font_get_metrics(app->font, &metrics);
    if (metric_status != GTY_OK) return metric_status;
    gty_split_layout candidate;
    int coordinate;
    int32_t cell;
    bool changed;
    gty_status status;
    if (index == SIZE_MAX || app->tab_set.items[index].id != app->divider_tab_id) return GTY_INVALID_STATE;
    candidate = app->tab_set.items[index].topology.split;
    if (!candidate.nodes[app->divider_node].used || !candidate.nodes[app->divider_node].branch) return GTY_INVALID_STATE;
    coordinate = candidate.nodes[app->divider_node].vertical ? GET_X_LPARAM(point) : GET_Y_LPARAM(point);
    cell = coordinate < 0 ? -1 : coordinate / (int)(candidate.nodes[app->divider_node].vertical ? metrics.cell_width : metrics.cell_height);
    status = gty_split_resize(&candidate, app->render_layout.cols, app->render_layout.rows,
        app->divider_node, cell, &changed);
    if (status != GTY_OK || !changed) return status;
    return gty_app_apply_split(app, &candidate, true);
}

static gty_status gty_app_divider_cursor(bool vertical) {
    HCURSOR cursor = LoadCursorA(NULL, vertical ? IDC_SIZEWE : IDC_SIZENS);
    if (cursor == NULL) return GTY_DEPENDENCY_ERROR;
    (void)SetCursor(cursor); return GTY_OK;
}

static gty_status gty_app_divider_mouse(gty_app *app, UINT message, WPARAM wparam, LPARAM lparam, bool *handled) {
    gty_split_divider divider;
    bool hit;
    gty_status status;
    *handled = false;
    if (app->divider_capture && message >= WM_MOUSEFIRST && message <= WM_MOUSELAST) {
        *handled = true;
        if (message == WM_MOUSEMOVE || message == WM_LBUTTONUP) {
            if (GetCapture() != app->window || (message == WM_MOUSEMOVE && (wparam & MK_LBUTTON) == 0u)) {
                gty_app_cancel_divider(app); return GTY_OK;
            }
            status = gty_app_drag_position(app, lparam);
            if (message == WM_LBUTTONUP || status != GTY_OK) gty_app_cancel_divider(app);
            return status;
        }
        return GTY_OK;
    }
    if (app->input.composing || app->selection_capture || app->mouse_capture || app->link_capture) return GTY_OK;
    if (message == WM_SETCURSOR && LOWORD(lparam) == HTCLIENT && (HWND)wparam == app->window) {
        POINT point;
        if (!GetCursorPos(&point) || !ScreenToClient(app->window, &point)) return GTY_DEPENDENCY_ERROR;
        status = gty_app_divider_at(app, point.x, point.y, &divider, &hit);
        if (status != GTY_OK || !hit) return status;
        status = gty_app_divider_cursor(divider.vertical);
        *handled = status == GTY_OK; return status;
    }
    if (message != WM_LBUTTONDOWN && message != WM_LBUTTONDBLCLK) return GTY_OK;
    status = gty_app_divider_at(app, GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), &divider, &hit);
    if (status != GTY_OK || !hit) return status;
    *handled = true;
    if (message == WM_LBUTTONDBLCLK) {
        gty_split_layout candidate = app->tab_set.items[gty_app_active_tab(app)].topology.split;
        status = gty_split_set_ratio(&candidate, divider.node, GTY_SPLIT_RATIO_HALF);
        return status == GTY_OK ? gty_app_apply_split(app, &candidate, false) : status;
    }
    gty_app_cancel_link(app);
    (void)SetFocus(app->window);
    (void)SetCapture(app->window);
    if (GetCapture() != app->window) return GTY_DEPENDENCY_ERROR;
    app->divider_node = divider.node;
    app->divider_tab_id = app->tab_set.items[gty_app_active_tab(app)].id;
    app->divider_capture = true; app->divider_gate.active = true;
    app->input.high_surrogate = 0u;
    status = gty_app_divider_cursor(divider.vertical);
    if (status != GTY_OK) gty_app_cancel_divider(app);
    return status;
}

static gty_status gty_app_can_split(gty_app *app, bool vertical, bool *out_available) {
    size_t index = gty_app_active_tab(app), slot;
    uint32_t cols, rows, mask;
    gty_tab_topology candidate;
    gty_status status;
    if (index == SIZE_MAX) return GTY_INVALID_STATE;
    status = gty_tab_topology_validate(&app->tab_set.items[index].topology, &mask);
    if (status != GTY_OK) return status;
    bool room;
    status = gty_app_session_room(app, &room);
    if (status != GTY_OK) return status;
    if (!room) { *out_available = false; return GTY_OK; }
    if (gty_app_tab_pane_count(&app->tab_set.items[index]) >= app->process->panes_per_tab_max) {
        *out_available = false; return GTY_OK;
    }
    for (slot = 0u; slot < GTY_SPLIT_MAX_PANES; ++slot) if (app->tab_set.items[index].owners[slot] == NULL) break;
    if (slot == GTY_SPLIT_MAX_PANES) { *out_available = false; return GTY_OK; }
    candidate = app->tab_set.items[index].topology;
    status = gty_tab_topology_split(&candidate, (uint32_t)slot, vertical);
    if (status != GTY_OK) return status;
    status = gty_split_minimum(&candidate.split, &cols, &rows);
    if (status != GTY_OK) return status;
    *out_available = cols <= (app->render_layout.count ? app->render_layout.cols : app->cols) &&
        rows <= (app->render_layout.count ? app->render_layout.rows : app->rows);
    return GTY_OK;
}

static gty_status gty_app_palette_available(gty_app *app, uint64_t *out_mask) {
    gty_history_info history;
    gty_status status = gty_session_history_info(gty_app_active_session(app), &history);
    uint64_t mask = gty_action_mask(GTY_ACTION_COPY) | gty_action_mask(GTY_ACTION_PASTE) |
        gty_action_mask(GTY_ACTION_SEARCH) | gty_action_mask(GTY_ACTION_LINKS) | gty_action_mask(GTY_ACTION_RENAME_TAB) |
        gty_action_mask(GTY_ACTION_PREVIOUS_PROMPT) | gty_action_mask(GTY_ACTION_NEXT_PROMPT) |
        gty_action_mask(GTY_ACTION_SELECT_PREVIOUS_OUTPUT) | gty_action_mask(GTY_ACTION_SELECT_NEXT_OUTPUT) |
        gty_action_mask(GTY_ACTION_TOGGLE_VI);
    if (status != GTY_OK) return status;
    if (!gty_process_stopping(&app->process->control) && !app->process->migrating && !app->process->restoring &&
        !app->process->checkpoint_gate.active)
        mask |= gty_action_mask(GTY_ACTION_SAVE_SESSION) | gty_action_mask(GTY_ACTION_SAVE_SESSION_AS);
    if (app->config_path.bytes.data != NULL && app->render_thread != NULL && !IsIconic(app->window))
        mask |= gty_action_mask(GTY_ACTION_RELOAD_CONFIG);
    if (history.view_offset < history.retained_rows) mask |= gty_action_mask(GTY_ACTION_SCROLL_LINE_UP);
    if (history.view_offset != 0u) mask |= gty_action_mask(GTY_ACTION_SCROLL_LINE_DOWN);
    bool session_room;
    status = gty_app_session_room(app, &session_room);
    if (status != GTY_OK) return status;
    if (gty_count_budget_available(&app->process->tabs) != 0u && session_room && app->tab_set.model.next_id != UINT32_MAX) {
        mask |= gty_action_mask(GTY_ACTION_NEW_TAB);
        if (gty_config_profile_count(app->config_source) != 0u) mask |= gty_action_mask(GTY_ACTION_NEW_TAB_PROFILE);
    }
    if (app->tab_set.model.count != 0u) mask |= gty_action_mask(GTY_ACTION_CLOSE_TAB);
    if (!app->process->migrating && !gty_process_stopping(&app->process->control) && gty_app_has_surface_room(app->process)) {
        bool render_room = gty_count_budget_available(&app->process->threads) != 0u;
        if (app->tab_set.model.count == 1u || render_room) mask |= gty_action_mask(GTY_ACTION_DETACH_TAB);
        size_t panes = 0u;
        const gty_app_tab *tab = &app->tab_set.items[gty_app_active_tab(app)];
        for (size_t i = 0u; i < GTY_SPLIT_MAX_PANES; ++i) if (tab->owners[i] != NULL) ++panes;
        if ((panes == 1u && (app->tab_set.model.count == 1u || render_room)) ||
            (panes > 1u && render_room && gty_count_budget_available(&app->process->tabs) != 0u))
            mask |= gty_action_mask(GTY_ACTION_DETACH_PANE);
    }
    if (app->tab_set.model.count > 1u) mask |= gty_action_mask(GTY_ACTION_NEXT_TAB) | gty_action_mask(GTY_ACTION_PREVIOUS_TAB);
    bool can_split;
    status = gty_app_can_split(app, false, &can_split);
    if (status != GTY_OK) return status;
    if (can_split) mask |= gty_action_mask(GTY_ACTION_SPLIT_HORIZONTAL);
    status = gty_app_can_split(app, true, &can_split);
    if (status != GTY_OK) return status;
    if (can_split) mask |= gty_action_mask(GTY_ACTION_SPLIT_VERTICAL);
    size_t active = gty_app_active_tab(app);
    if (active == SIZE_MAX) return GTY_INVALID_STATE;
    gty_render_layout full;
    if (active != 0u) mask |= gty_action_mask(GTY_ACTION_MOVE_TAB_LEFT);
    if (active + 1u < app->tab_set.model.count) mask |= gty_action_mask(GTY_ACTION_MOVE_TAB_RIGHT);
    status = gty_app_pane_order(&app->tab_set.items[active], &full);
    if (status != GTY_OK) return status;
    if (full.count > 1u) mask |= gty_action_mask(GTY_ACTION_CLOSE_PANE) |
        gty_action_mask(GTY_ACTION_NEXT_PANE) | gty_action_mask(GTY_ACTION_PREVIOUS_PANE) |
        gty_action_mask(GTY_ACTION_TOGGLE_PANE_ZOOM) |
        gty_action_mask(GTY_ACTION_FOCUS_PANE_LEFT) | gty_action_mask(GTY_ACTION_FOCUS_PANE_RIGHT) |
        gty_action_mask(GTY_ACTION_FOCUS_PANE_UP) | gty_action_mask(GTY_ACTION_FOCUS_PANE_DOWN);
    if (app->render_layout.count > 1u) {
        size_t index = gty_app_active_tab(app);
        size_t slot = gty_app_pane_slot(&app->tab_set.items[index], app->termio);
        uint8_t node;
        mask |= gty_action_mask(GTY_ACTION_EQUALIZE_PANES);
        if (gty_split_ancestor(&app->tab_set.items[index].topology.split, (uint8_t)slot, true, &node) == GTY_OK)
            mask |= gty_action_mask(GTY_ACTION_RESIZE_PANE_LEFT) | gty_action_mask(GTY_ACTION_RESIZE_PANE_RIGHT);
        if (gty_split_ancestor(&app->tab_set.items[index].topology.split, (uint8_t)slot, false, &node) == GTY_OK)
            mask |= gty_action_mask(GTY_ACTION_RESIZE_PANE_UP) | gty_action_mask(GTY_ACTION_RESIZE_PANE_DOWN);
    }
    *out_mask = mask;
    return GTY_OK;
}

static void gty_app_palette_error(gty_app *app, gty_status status) {
    app->palette_result = (gty_palette_result){0};
    (void)SendDlgItemMessageW(app->palette_dialog, GTY_IDC_PALETTE_COMMANDS, LB_RESETCONTENT, 0u, 0);
    (void)EnableWindow(GetDlgItem(app->palette_dialog, IDOK), FALSE);
    (void)SetDlgItemTextW(app->palette_dialog, GTY_IDC_PALETTE_STATUS,
        status == GTY_CAPACITY_EXCEEDED ? L"Filter is too long (128 characters maximum)." :
        (status == GTY_INVALID_DATA ? L"Invalid filter text." : L"Commands unavailable."));
    gty_app_input_result(app, status);
}

static gty_status gty_app_palette_refresh(gty_app *app, bool preserve) {
    wchar_t filter[GTY_PALETTE_MAX_QUERY_SCALARS * 2 + 1], label[96];
    HWND list = GetDlgItem(app->palette_dialog, GTY_IDC_PALETTE_COMMANDS);
    LRESULT selected = SendMessageW(list, LB_GETCURSEL, 0u, 0);
    gty_action keep = GTY_ACTION_NONE;
    gty_palette_result result = {0};
    uint64_t available = 0u;
    gty_owned_bytes query = {0};
    UINT units;
    size_t index, next = 0u;
    gty_status status;
    if (preserve && selected >= 0 && (size_t)selected < app->palette_result.count)
        keep = app->palette_result.commands[selected]->action;
    units = GetDlgItemTextW(app->palette_dialog, GTY_IDC_PALETTE_FILTER, filter,
        (int)(sizeof(filter) / sizeof(filter[0])));
    status = gty_input_text16((stl_allocator){app->process,gty_app_cpu_allocate,gty_app_cpu_deallocate},(const uint16_t *)filter, (size_t)units, false, &query);
    if (status == GTY_OK) status = gty_app_palette_available(app, &available);
    if (status == GTY_OK) status = gty_palette_filter(query.bytes, available, &result);
    gty_owned_bytes_destroy(&query);
    if (status != GTY_OK) { gty_app_palette_error(app, status); return status; }
    (void)SendMessageW(list, LB_RESETCONTENT, 0u, 0);
    for (index = 0u; index < result.count; ++index) {
        LRESULT added;
        if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, result.commands[index]->label, -1,
            label, (int)(sizeof(label) / sizeof(label[0]))) == 0) { status = GTY_INVALID_DATA; break; }
        added = SendMessageW(list, LB_ADDSTRING, 0u, (LPARAM)label);
        if (added == LB_ERR || added == LB_ERRSPACE) { status = GTY_OUT_OF_MEMORY; break; }
        if (result.commands[index]->action == keep) next = index;
    }
    if (status != GTY_OK) { gty_app_palette_error(app, status); return status; }
    app->palette_result = result;
    app->palette_available = available;
    if (result.count != 0u) (void)SendMessageW(list, LB_SETCURSEL, (WPARAM)next, 0);
    (void)EnableWindow(GetDlgItem(app->palette_dialog, IDOK), result.count != 0u);
    return SetDlgItemTextW(app->palette_dialog, GTY_IDC_PALETTE_STATUS,
        result.count != 0u ? L"Up/Down selects; Enter runs; Esc closes." : L"No matching commands.") ?
        GTY_OK : GTY_DEPENDENCY_ERROR;
}

static LRESULT CALLBACK gty_app_palette_edit(HWND edit, UINT message, WPARAM wparam, LPARAM lparam) {
    gty_app *app = (gty_app *)GetWindowLongPtrW(GetParent(edit), DWLP_USER);
    if (app->lifecycle.failure != GTY_OK)
        return CallWindowProcW(app->palette_edit_proc, edit, message, wparam, lparam);
    if (message == WM_IME_STARTCOMPOSITION) app->palette_composing = true;
    else if (message == WM_IME_ENDCOMPOSITION) app->palette_composing = false;
    if (message == WM_GETDLGCODE) {
        LRESULT code = CallWindowProcW(app->palette_edit_proc, edit, message, wparam, lparam);
        return code | (app->palette_composing ? DLGC_WANTALLKEYS : DLGC_WANTARROWS);
    }
    if (message == WM_KEYDOWN && !app->palette_composing && (wparam == VK_UP || wparam == VK_DOWN)) {
        HWND list = GetDlgItem(app->palette_dialog, GTY_IDC_PALETTE_COMMANDS);
        LRESULT selected = SendMessageW(list, LB_GETCURSEL, 0u, 0);
        if (app->palette_result.count != 0u) {
            if (selected < 0) selected = 0;
            else if (wparam == VK_UP && selected > 0) --selected;
            else if (wparam == VK_DOWN && (size_t)selected + 1u < app->palette_result.count) ++selected;
            (void)SendMessageW(list, LB_SETCURSEL, (WPARAM)selected, 0);
        }
        return 0;
    }
    return CallWindowProcW(app->palette_edit_proc, edit, message, wparam, lparam);
}

static void gty_app_palette_run(gty_app *app) {
    LRESULT index = SendDlgItemMessageW(app->palette_dialog, GTY_IDC_PALETTE_COMMANDS, LB_GETCURSEL, 0u, 0);
    gty_action action;
    gty_status status;
    uint64_t available;
    bool handled;
    if (app->palette_composing || index < 0 || (size_t)index >= app->palette_result.count) return;
    action = app->palette_result.commands[index]->action; /* Copy before destroying controls. */
    status = gty_app_palette_available(app, &available);
    if (status != GTY_OK) { gty_app_palette_error(app, status); return; }
    if ((available & gty_action_mask(action)) == 0u) {
        (void)gty_app_palette_refresh(app, true);
        (void)SetDlgItemTextW(app->palette_dialog, GTY_IDC_PALETTE_STATUS, L"Command no longer available.");
        return;
    }
    /* Closing removes the modal gate. Dispatch through the normal chain after
     * the original open action has returned, never recursively from that host. */
    (void)DestroyWindow(app->palette_dialog);
    status = gty_input_action(&app->input, action, vstr_from_buf(NULL, 0u), &handled);
    if (status == GTY_OK && !handled) status = GTY_INVALID_STATE;
    gty_app_input_result(app, status);
}

static INT_PTR CALLBACK gty_app_palette_proc(HWND dialog, UINT message, WPARAM wparam, LPARAM lparam) {
    gty_app *app = (gty_app *)GetWindowLongPtrW(dialog, DWLP_USER);
    if (message == WM_INITDIALOG) {
        HWND edit = GetDlgItem(dialog, GTY_IDC_PALETTE_FILTER);
        app = (gty_app *)lparam;
        (void)SetWindowLongPtrW(dialog, DWLP_USER, (LONG_PTR)app);
        app->palette_dialog = dialog;
        app->palette_composing = false;
        (void)SendMessageW(edit, EM_SETLIMITTEXT, GTY_PALETTE_MAX_QUERY_SCALARS * 2u, 0);
        app->palette_edit_proc = (WNDPROC)SetWindowLongPtrW(edit, GWLP_WNDPROC, (LONG_PTR)gty_app_palette_edit);
        app->palette_start_status = app->palette_edit_proc != NULL ?
            gty_app_palette_refresh(app, false) : GTY_DEPENDENCY_ERROR;
        return TRUE;
    }
    if (app == NULL) return FALSE;
    if ((!gty_window_accept_work(&app->lifecycle) || app->process->control.failure != GTY_OK) && message != WM_DESTROY && message != WM_NCDESTROY && message != WM_CLOSE)
        return FALSE;
    if (message == WM_COMMAND) {
        if (LOWORD(wparam) == IDCANCEL) { (void)DestroyWindow(dialog); return TRUE; }
        if (LOWORD(wparam) == IDOK || (LOWORD(wparam) == GTY_IDC_PALETTE_COMMANDS && HIWORD(wparam) == LBN_DBLCLK)) {
            gty_app_palette_run(app); return TRUE;
        }
        if (LOWORD(wparam) == GTY_IDC_PALETTE_FILTER && HIWORD(wparam) == EN_CHANGE) {
            (void)gty_app_palette_refresh(app, false); return TRUE;
        }
    } else if (message == WM_CLOSE) {
        (void)DestroyWindow(dialog); return TRUE;
    } else if (message == WM_DESTROY) {
        app->palette_dialog = NULL;
        app->palette_gate.active = false;
        app->palette_composing = false;
        app->palette_result = (gty_palette_result){0};
        if (!app->lifecycle.stopping) {
            (void)EnableWindow(app->window, TRUE);
            if (app->find_dialog != NULL) (void)EnableWindow(app->find_dialog, TRUE);
            (void)SetFocus(app->window);
        }
        return TRUE;
    }
    return FALSE;
}

static gty_status gty_app_command_palette(void *context) {
    gty_app *app = context;
    gty_app_cancel_divider(app);
    HWND dialog;
    if (app->input.composing || app->termio == NULL || app->lifecycle.stopping || app->rename_dialog != NULL || app->profile_dialog != NULL) return GTY_INVALID_STATE;
    gty_status drag_status = gty_app_cancel_tab_drag(app);
    if (drag_status != GTY_OK) return drag_status;
    app->input.high_surrogate = 0u;
    if (app->palette_dialog != NULL) {
        HWND edit = GetDlgItem(app->palette_dialog, GTY_IDC_PALETTE_FILTER);
        (void)SetForegroundWindow(app->palette_dialog);
        (void)SendMessageW(edit, EM_SETSEL, 0u, -1);
        (void)SetFocus(edit);
        return GTY_OK;
    }
    app->palette_gate.active = true;
    app->palette_start_status = GTY_OK;
    dialog = CreateDialogParamW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(GTY_IDD_PALETTE), app->window,
        gty_app_palette_proc, (LPARAM)app);
    if (dialog == NULL || app->palette_start_status != GTY_OK) {
        gty_status status = dialog == NULL ? GTY_DEPENDENCY_ERROR : app->palette_start_status;
        if (dialog != NULL) (void)DestroyWindow(dialog);
        app->palette_gate.active = false;
        return status;
    }
    (void)EnableWindow(app->window, FALSE);
    if (app->find_dialog != NULL) (void)EnableWindow(app->find_dialog, FALSE);
    (void)ShowWindow(dialog, SW_SHOWNORMAL);
    return GTY_OK;
}

static uint32_t gty_app_modifiers(UINT message, LPARAM lparam) {
    uint32_t mods = 0u;
    if (GetKeyState(VK_SHIFT) < 0) mods |= GTY_MOD_SHIFT;
    if (GetKeyState(VK_CONTROL) < 0) mods |= GTY_MOD_CONTROL;
    if (GetKeyState(VK_MENU) < 0) mods |= GTY_MOD_ALT;
    if (message == WM_SYSKEYDOWN && ((ULONG_PTR)lparam & ((ULONG_PTR)1u << 29u)) != 0u)
        mods |= GTY_MOD_ALT;
    if (GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0) mods |= GTY_MOD_SUPER;
    return mods;
}

static gty_status gty_app_focus(gty_app *app, bool focused) {
    if (app->termio == NULL) return GTY_OK;
    return gty_session_focus(gty_app_active_session(app), focused);
}

/* GUI owns capture, wheel remainder and motion suppression; the parser owns
 * negotiated modes. Every packet is copied into the existing bounded input
 * ring. A local selection gesture keeps priority until it releases capture. */
static gty_status gty_app_mouse(gty_app *app, UINT message, WPARAM wparam,
                                 LPARAM lparam, bool *handled) {
    gty_vt_input_modes modes;
    gty_mouse_event event = {0};
    gty_mouse_sequence packet;
    gty_font_metrics metrics;
    gty_status status;
    POINT point = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
    int notches = 1;
    bool wheel = message == WM_MOUSEWHEEL || message == WM_MOUSEHWHEEL;
    *handled = false;
    switch (message) {
    case WM_LBUTTONDOWN: event.kind = GTY_MOUSE_PRESS; event.button = 0u; break;
    case WM_MBUTTONDOWN: event.kind = GTY_MOUSE_PRESS; event.button = 1u; break;
    case WM_RBUTTONDOWN: event.kind = GTY_MOUSE_PRESS; event.button = 2u; break;
    case WM_LBUTTONUP: event.kind = GTY_MOUSE_RELEASE; event.button = 0u; break;
    case WM_MBUTTONUP: event.kind = GTY_MOUSE_RELEASE; event.button = 1u; break;
    case WM_RBUTTONUP: event.kind = GTY_MOUSE_RELEASE; event.button = 2u; break;
    case WM_MOUSEMOVE:
        event.kind = GTY_MOUSE_MOVE;
        event.button = (wparam & MK_LBUTTON) != 0u ? 0u :
            ((wparam & MK_MBUTTON) != 0u ? 1u : ((wparam & MK_RBUTTON) != 0u ? 2u : 3u));
        break;
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL: event.kind = GTY_MOUSE_WHEEL; break;
    default: return GTY_OK;
    }
    if (app->termio == NULL || app->input.composing || app->selection_capture) return GTY_OK;
    gty_browse_state browse;
    status = gty_app_vi_state(app,&browse);
    if (status != GTY_OK) { *handled = true; return status; }
    if (browse.cursor.active) return GTY_OK;
    if ((wparam & MK_SHIFT) != 0u && !app->mouse_capture) return GTY_OK;
    status = gty_session_input_modes(gty_app_active_session(app), &modes);
    if (status != GTY_OK) { *handled = true; return status; }
    if (modes.mouse_tracking == GTY_MOUSE_OFF) {
        app->mouse_motion_valid = false;
        app->mouse_wheel_remainder[0] = app->mouse_wheel_remainder[1] = 0;
        if (app->mouse_capture && GetCapture() == app->window) (void)ReleaseCapture();
        app->mouse_capture = false;
        return GTY_OK;
    }
    *handled = true; /* Filtered motion/releases must not start local selection. */
    if (wheel && !ScreenToClient(app->window, &point)) return GTY_DEPENDENCY_ERROR;
    status = gty_font_get_metrics(app->font, &metrics);
    if (status != GTY_OK) return status;
    {
        gty_render_pane pane = gty_app_focused_rect(app);
        point.x -= (LONG)(pane.col * metrics.cell_width);
        point.y -= (LONG)(pane.row * metrics.cell_height);
    }
    if (!app->mouse_capture && (point.x < 0 || point.y < 0 ||
        (uint32_t)point.x / metrics.cell_width >= app->cols ||
        (uint32_t)point.y / metrics.cell_height >= app->rows)) return GTY_OK;
    event.col = point.x <= 0 ? 0u : (uint32_t)point.x / metrics.cell_width;
    event.row = point.y <= 0 ? 0u : (uint32_t)point.y / metrics.cell_height;
    if (event.col >= app->cols) event.col = app->cols - 1u;
    if (event.row >= app->rows) event.row = app->rows - 1u;
    if ((wparam & MK_SHIFT) != 0u) event.mods |= GTY_MOD_SHIFT;
    if ((wparam & MK_CONTROL) != 0u) event.mods |= GTY_MOD_CONTROL;
    if (GetKeyState(VK_MENU) < 0) event.mods |= GTY_MOD_ALT;
    if (wheel) {
        unsigned axis = message == WM_MOUSEHWHEEL ? 1u : 0u;
        app->mouse_wheel_remainder[axis] += GET_WHEEL_DELTA_WPARAM(wparam);
        notches = app->mouse_wheel_remainder[axis] / WHEEL_DELTA;
        app->mouse_wheel_remainder[axis] %= WHEEL_DELTA;
        event.button = message == WM_MOUSEHWHEEL ? (notches > 0 ? 3u : 2u) :
            (notches > 0 ? 0u : 1u);
        if (notches < 0) notches = -notches;
    }
    if (event.kind == GTY_MOUSE_RELEASE &&
        (wparam & (MK_LBUTTON | MK_MBUTTON | MK_RBUTTON)) == 0u) {
        if (app->mouse_capture && GetCapture() == app->window) (void)ReleaseCapture();
        app->mouse_capture = false;
    }
    if (notches == 0 || !gty_input_mouse(&modes, &event, &packet)) return GTY_OK;
    if (event.kind == GTY_MOUSE_MOVE && app->mouse_motion_valid &&
        event.row == app->mouse_row && event.col == app->mouse_col) return GTY_OK;
    if (event.kind == GTY_MOUSE_PRESS) {
        bool cleared;
        status = gty_session_selection_clear(gty_app_active_session(app), &cleared);
        if (status != GTY_OK) return status;
        (void)SetFocus(app->window);
        (void)SetCapture(app->window);
        if (GetCapture() != app->window) return GTY_DEPENDENCY_ERROR;
        app->mouse_capture = true;
    }
    for (; notches > 0; --notches) {
        status = gty_session_enqueue_input(gty_app_active_session(app), vstr_from_buf(packet.bytes, packet.length));
        if (status != GTY_OK) {
            if (event.kind == GTY_MOUSE_PRESS && app->mouse_capture && GetCapture() == app->window)
                (void)ReleaseCapture();
            return status;
        }
    }
    app->mouse_row = event.row; app->mouse_col = event.col;
    app->mouse_motion_valid = true;
    return GTY_OK;
}

static gty_status gty_app_keyboard_key(gty_app *app, UINT message, WPARAM key,
    LPARAM detail, bool *handled) {
    *handled = false;
    if (app->termio == NULL) return GTY_OK;
    bool released = message == WM_KEYUP || message == WM_SYSKEYUP;
    bool repeated = ((ULONG_PTR)detail & ((ULONG_PTR)1u << 30u)) != 0u;
    if (key < 256u) {
        uint32_t bit = UINT32_C(1) << (key%32u);
        bool owned = (app->vi_held_keys[key/32u]&bit) != 0u;
        if (released && owned) { app->vi_held_keys[key/32u] &= ~bit; *handled = true; return GTY_OK; }
        if (!released && !repeated) app->vi_held_keys[key/32u] &= ~bit;
    }
    gty_browse_state browse;
    gty_status mode = gty_app_vi_state(app,&browse);
    if (mode != GTY_OK) return mode;
    if (browse.cursor.active || app->vi_transition) {
        if (released || app->vi_transition) { *handled = true; return GTY_OK; }
        if (key < 256u) app->vi_held_keys[key/32u] |= UINT32_C(1) << (key%32u);
        uint32_t mods = gty_app_modifiers(message,detail);
        if (key == VK_SHIFT || key == VK_CONTROL || key == VK_MENU || key == VK_LWIN || key == VK_RWIN ||
            key == VK_PROCESSKEY || key == VK_PACKET) { *handled = true; return GTY_OK; }
        if (key >= VK_NUMPAD0 && key <= VK_NUMPAD9 && (mods&GTY_MOD_ALT) != 0u) {
            *handled = true; return GTY_OK; /* No Alt-numeric text transaction in browse mode. */
        }
        UINT repeats = (UINT)((ULONG_PTR)detail&65535u); if (repeats == 0u) repeats = 1u;
        for (UINT i = 0u; i < repeats; ++i) {
            gty_vi_command command;
            if (!gty_vi_key(&app->vi,(uint32_t)key,mods,&command)) break;
            *handled = true;
            gty_status status = gty_app_vi_execute(app,&command);
            if (status != GTY_OK) return status;
            status = gty_app_vi_state(app,&browse);
            if (status != GTY_OK) return status;
            if (!browse.cursor.active) break;
        }
        return GTY_OK; /* Text uses TranslateMessage exactly once; never Kitty. */
    }
    if (key < 256u && repeated && (app->vi_held_keys[key/32u] & (UINT32_C(1) << (key%32u))) != 0u) {
        *handled = true; return GTY_OK;
    }
    if (app->input.composing) return GTY_OK;
    gty_session *session = gty_app_active_session(app);
    gty_session_token token = gty_session_identity(session);
    if (app->keyboard_session.id != token.id || app->keyboard_session.registry != token.registry) {
        gty_status cancelled = gty_win32_keyboard_cancel(&app->keyboard,gty_win32_keyboard_native());
        if (cancelled != GTY_OK) return cancelled;
        app->keyboard_session = token;
    }
    gty_vt_input_modes modes;
    gty_status status = gty_session_input_modes(session,&modes);
    if (status != GTY_OK) return status;
    gty_owned_bytes packet = {0};
    status = gty_win32_keyboard_process((stl_allocator){app->process,gty_app_cpu_allocate,gty_app_cpu_deallocate},&app->keyboard,gty_win32_keyboard_native(),&modes,
        message,key,detail,&packet,handled);
    if (status == GTY_OK && packet.bytes.data != NULL) {
        bool action_handled;
        status = gty_input_action(&app->input,GTY_ACTION_TEXT,packet.bytes,&action_handled);
    }
    gty_owned_bytes_destroy(&packet);
    if (status != GTY_OK) app->keyboard.failed = true;
    return status;
}
#include "app_quick.h"
#include "app_notification.h"
#include "app_drop.h"
static LRESULT CALLBACK gty_app_window_proc(HWND window, UINT message,
                                            WPARAM wparam, LPARAM lparam) {
    gty_app *app = (gty_app *)GetWindowLongPtrW(window, GWLP_USERDATA);
    bool double_click = message == WM_LBUTTONDBLCLK;
    if (message == WM_NCCREATE) {
        const CREATESTRUCTW *create = (const CREATESTRUCTW *)lparam;
        app = (gty_app *)create->lpCreateParams;
        app->window = window;
        app->native_decorations = app->config.window.decorations;
        (void)SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)app);
    }
    /* HDROP ownership must retire even during startup/close/failure fences. */
    if (message==WM_DROPFILES) {
        HDROP drop=(HDROP)wparam;
        if (app!=NULL) gty_app_drop(app,drop);
        else if (drop!=NULL) DragFinish(drop);
        return 0;
    }
    if (app == NULL) return DefWindowProcW(window, message, wparam, lparam);
    if (app->tab_transfer_active && message != WM_DESTROY && message != WM_NCDESTROY) {
        if (message == WM_CLOSE) { gty_window_fence(&app->lifecycle); return 0; }
        if (message == WM_DPICHANGED && HIWORD(wparam) != 0u && lparam != 0) {
            app->appearance_dpi = HIWORD(wparam); app->appearance_dpi_rect = *(const RECT *)lparam; return 0;
        }
        return DefWindowProcW(window,message,wparam,lparam);
    }
    if (app->taskbar_progress.message != 0u && message == app->taskbar_progress.message) {
        gty_app_input_result(app,gty_win32_progress_ready(&app->taskbar_progress,window));
        return 0;
    }
    if ((!gty_window_accept_work(&app->lifecycle) || app->process->control.failure != GTY_OK) && message != WM_CLOSE && message != WM_DESTROY && message != WM_NCDESTROY)
        return DefWindowProcW(window, message, wparam, lparam);
    if ((app->tab_drag_id != 0u || app->tab_close_id != 0u) && (message == WM_KEYDOWN || message == WM_SYSKEYDOWN ||
        message == WM_CHAR || message == WM_IME_CHAR || message == WM_IME_STARTCOMPOSITION ||
        message == WM_KILLFOCUS || message == WM_CANCELMODE || (message == WM_ACTIVATEAPP && wparam == 0u))) {
        gty_app_input_result(app, gty_app_cancel_tab_drag(app));
        if (app->lifecycle.failure != GTY_OK || ((message == WM_KEYDOWN || message == WM_SYSKEYDOWN) && wparam == VK_ESCAPE))
            return 0;
    }
    if (gty_app_frame_menu_key(app,message,wparam,lparam)) {
        (void)SendMessageW(window,WM_SYSCOMMAND,SC_KEYMENU,VK_SPACE); return 0;
    }
    if (message == WM_MBUTTONDOWN || message == WM_RBUTTONDOWN || message == WM_MOUSEWHEEL ||
        message == WM_MOUSEHWHEEL || message == WM_VSCROLL || message == WM_CHAR || message == WM_IME_CHAR ||
        message == WM_KEYDOWN || message == WM_SYSKEYDOWN || message == WM_MOUSELEAVE ||
        (message == WM_MOUSEMOVE && app->selection_line_armed && !gty_app_selection_near(app, lparam)))
        app->selection_line_armed = false;
    if (app->find_message != 0u && message == app->find_message) {
        /* The OS borrows exactly this owner-held structure for the dialog's
         * lifetime. Do not dereference a foreign registered-message payload. */
        if (lparam != (LPARAM)&app->find) return 0;
        if ((app->find.Flags & FR_DIALOGTERM) != 0u) {
            bool restore_focus = app->find_dialog != NULL;
            app->find_dialog = NULL;
            if (restore_focus) (void)SetFocus(window);
        } else if ((app->find.Flags & FR_FINDNEXT) != 0u && app->find_dialog != NULL &&
            app->palette_dialog == NULL && app->rename_dialog == NULL && app->profile_dialog == NULL) {
            gty_app_input_result(app, gty_app_find_next(app));
        }
        return 0;
    }
    if ((app->palette_dialog != NULL || app->rename_dialog != NULL || app->profile_dialog != NULL) &&
        ((message >= WM_MOUSEFIRST && message <= WM_MOUSELAST) || message == WM_VSCROLL))
        return 0;
    if ((app->divider_capture || app->link_capture) &&
        (message == WM_CHAR || message == WM_IME_CHAR || message == WM_VSCROLL)) return 0;
    if (app->link_capture && (message == WM_COPY || message == WM_PASTE)) return 0;
    if ((app->palette_dialog != NULL || app->rename_dialog != NULL || app->profile_dialog != NULL) && (message == WM_CHAR || message == WM_IME_CHAR ||
        (message >= WM_IME_STARTCOMPOSITION && message <= WM_IME_COMPOSITION)))
        return 0; /* Do not retain even an incomplete terminal surrogate while modal. */
    if (app->vi_transition && (message == WM_CHAR || message == WM_SYSCHAR || message == WM_UNICHAR || message == WM_IME_CHAR ||
        (message >= WM_IME_STARTCOMPOSITION && message <= WM_IME_COMPOSITION))) return 0;
    if (message == WM_IME_CHAR || message == WM_SYSCHAR || message == WM_UNICHAR || message == WM_DEADCHAR || message == WM_SYSDEADCHAR ||
        (message >= WM_IME_STARTCOMPOSITION && message <= WM_IME_COMPOSITION)) {
        gty_browse_state browse;
        gty_status status = gty_app_vi_state(app,&browse);
        if (status != GTY_OK) { gty_app_input_result(app,status); return 0; }
        if (browse.cursor.active) {
            if (message == WM_DEADCHAR || message == WM_SYSDEADCHAR) gty_app_input_result(app,gty_app_observe_dead(app));
            return message == WM_UNICHAR && wparam == UNICODE_NOCHAR ? TRUE : 0;
        }
    }
    {
        bool handled;
        gty_status status = gty_app_divider_mouse(app, message, wparam, lparam, &handled);
        if (status != GTY_OK || handled) {
            if (double_click || message == WM_LBUTTONDOWN) app->selection_line_armed = false;
            gty_app_input_result(app, status);
            return message == WM_SETCURSOR && handled ? TRUE : 0;
        }
    }
    if (double_click) message = WM_LBUTTONDOWN; /* Link/remote routes see a normal second press. */
    if ((message == WM_LBUTTONDOWN || message == WM_MBUTTONDOWN || message == WM_RBUTTONDOWN) &&
        !app->input.composing && !app->selection_capture && !app->mouse_capture && !app->link_capture && app->render_layout.count > 1u) {
        gty_font_metrics metrics;
        gty_status metric_status = gty_font_get_metrics(app->font, &metrics);
        if (metric_status != GTY_OK) { gty_app_input_result(app, metric_status); return 0; }
        int x = GET_X_LPARAM(lparam), y = GET_Y_LPARAM(lparam);
        uint32_t i;
        bool hit = false;
        for (i = 0u; x >= 0 && y >= 0 && i < app->render_layout.count; ++i) {
            const gty_render_pane *p = &app->render_layout.panes[i];
            uint32_t col = (uint32_t)x / metrics.cell_width, row = (uint32_t)y / metrics.cell_height;
            if (col >= p->col && col - p->col < p->cols && row >= p->row && row - p->row < p->rows) {
                gty_status status = gty_app_focus_pane(app, p->termio);
                if (status != GTY_OK) { gty_app_input_result(app, status); return 0; }
                hit = true; break;
            }
        }
        if (!hit) return 0; /* Separator/padding clicks must not alter a terminal selection. */
    }
    {
        bool handled;
        gty_status status = gty_app_link_mouse(app, message, wparam, lparam, &handled);
        if (handled || status != GTY_OK) {
            if (message == WM_LBUTTONDOWN) app->selection_line_armed = false;
            gty_app_input_result(app, status);
            return message == WM_SETCURSOR && handled ? TRUE : 0;
        }
        status = gty_app_mouse(app, message, wparam, lparam, &handled);
        if (handled) {
            if (message == WM_LBUTTONDOWN) app->selection_line_armed = false;
            gty_app_input_result(app, status); return 0;
        }
    }
    switch (message) {
    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT *draw = (const DRAWITEMSTRUCT *)lparam;
        if (draw != NULL && draw->CtlType == ODT_TAB && draw->hwndItem == app->tab_control) {
            gty_app_input_result(app,gty_app_draw_tab(app,draw)); return TRUE;
        }
        break;
    }
    case WM_NOTIFY: {
        const NMHDR *notification = (const NMHDR *)lparam;
        if (notification != NULL && notification->hwndFrom == app->tab_control && notification->code == TCN_SELCHANGE) {
            int index = (int)SendMessageW(app->tab_control, TCM_GETCURSEL, 0u, 0);
            gty_status status = index >= 0 ? gty_app_select_tab(app, (size_t)index) : GTY_INVALID_ARGUMENT;
            if (status != GTY_OK) (void)SendMessageW(app->tab_control, TCM_SETCURSEL, gty_app_active_tab(app), 0);
            gty_app_input_result(app, status);
            return 0;
        }
        break;
    }
    case WM_NCCALCSIZE:
        if (!app->native_decorations) {
            gty_app_input_result(app,gty_app_frame_nccalc(app,wparam,lparam)); return 0;
        }
        break;
    case WM_NCHITTEST:
        if (!app->native_decorations) {
            LRESULT hit;
            gty_status status = gty_app_frame_hit(app,lparam,&hit);
            if (status != GTY_OK) { gty_app_input_result(app,status); return HTNOWHERE; }
            if (hit != HTNOWHERE) return hit;
        }
        break;
    case WM_GETMINMAXINFO:
        if (!app->native_decorations) {
            gty_app_input_result(app,gty_app_frame_maximum(app,(MINMAXINFO *)lparam)); return 0;
        }
        break;
    case WM_EXITSIZEMOVE: app->native_sizing = false; return 0;
    case WM_SIZE:
        if (app->render_thread != NULL && wparam != SIZE_MINIMIZED && !app->applying_dpi && !app->applying_appearance) {
            gty_status status = gty_app_resize(app, LOWORD(lparam), HIWORD(lparam), NULL, &app->config);
            if (status == GTY_OK) status = gty_app_scrollbar(app);
            gty_app_input_result(app, status);
        }
        return 0;
    case WM_DPICHANGED:
        if (app->applying_appearance) {
            if (HIWORD(wparam) == 0u || lparam == 0) gty_app_input_result(app,GTY_INVALID_ARGUMENT);
            else { app->appearance_dpi = HIWORD(wparam); app->appearance_dpi_rect = *(const RECT *)lparam; }
            return 0;
        }
        if (app->render_thread != NULL) {
            gty_status status = gty_app_dpi_changed(app, HIWORD(wparam), (const RECT *)lparam);
            if (status == GTY_OK) status = gty_app_scrollbar(app);
            gty_app_input_result(app, status);
        }
        return 0;
    case WM_LBUTTONDOWN:
        if (app->termio != NULL && !app->input.composing) {
            gty_app_input_result(app, gty_app_selection_press(app, wparam, lparam, double_click));
            return 0;
        }
        break;
    case WM_MOUSEWHEEL:
        if (app->termio != NULL && !app->input.composing) {
            UINT lines = 0u;
            int notches;
            uint32_t page = app->rows > 1u ? app->rows - 1u : 1u;
            if (!SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0u, &lines, 0u)) {
                gty_app_input_result(app, GTY_DEPENDENCY_ERROR); return 0;
            }
            app->wheel_remainder += GET_WHEEL_DELTA_WPARAM(wparam);
            notches = app->wheel_remainder / WHEEL_DELTA;
            app->wheel_remainder %= WHEEL_DELTA;
            if (lines == WHEEL_PAGESCROLL || lines > page) lines = page;
            if (notches != 0 && lines != 0u)
                gty_app_input_result(app, gty_app_scroll(app, (int64_t)notches * lines));
            return 0;
        }
        break;
    case WM_VSCROLL:
        if (app->termio != NULL && !app->input.composing) {
            int64_t rows = 0;
            int64_t page = app->rows > 1u ? (int64_t)app->rows - 1 : 1;
            switch (LOWORD(wparam)) {
            case SB_LINEUP: rows = 1; break;
            case SB_LINEDOWN: rows = -1; break;
            case SB_PAGEUP: rows = page; break;
            case SB_PAGEDOWN: rows = -page; break;
            case SB_TOP: rows = INT64_MAX; break;
            case SB_BOTTOM: rows = INT64_MIN; break;
            case SB_THUMBPOSITION:
            case SB_THUMBTRACK: {
                SCROLLINFO scroll = {0};
                gty_history_info history;
                gty_status status = gty_session_history_info(gty_app_active_session(app), &history);
                scroll.cbSize = sizeof(scroll);
                scroll.fMask = SIF_TRACKPOS;
                if (status != GTY_OK || !GetScrollInfo(window, SB_VERT, &scroll)) {
                    gty_app_input_result(app, status != GTY_OK ? status : GTY_DEPENDENCY_ERROR);
                    return 0;
                }
                rows = (int64_t)history.retained_rows - history.view_offset - scroll.nTrackPos;
                break;
            }
            default: return 0;
            }
            gty_app_input_result(app, gty_app_scroll(app, rows));
        }
        return 0;
    case WM_MOUSEMOVE:
    case WM_LBUTTONUP:
        if (app->termio != NULL && app->selection_capture && GetCapture() == window) {
            gty_status status = gty_app_selection_motion(app, lparam,
                message == WM_LBUTTONUP || (wparam & MK_LBUTTON) == 0u, 0);
            gty_app_input_result(app, status);
            return 0;
        }
        break;
    case WM_CAPTURECHANGED:
        gty_app_cancel_link(app);
        app->divider_capture = false; app->divider_gate.active = false;
        app->selection_capture = false;
        app->mouse_capture = false;
        app->mouse_motion_valid = false;
        if (app->termio != NULL) gty_app_input_result(app, gty_session_selection_end(gty_app_active_session(app)));
        return 0;
    case WM_CANCELMODE:
        gty_app_input_result(app,gty_app_keyboard_cancel(app,true));
        gty_app_cancel_divider(app);
        if ((app->selection_capture || app->mouse_capture) && GetCapture() == window) (void)ReleaseCapture();
        break; /* Preserve native scrollbar and nonclient tracking cancellation. */
    case WM_CHAR:
    case WM_IME_CHAR: {
        gty_browse_state browse; gty_status status = gty_app_vi_state(app,&browse);
        if (status != GTY_OK) { gty_app_input_result(app,status); return 0; }
        if (browse.cursor.active) {
            UINT repeats = (UINT)((ULONG_PTR)lparam&65535u); if (repeats == 0u) repeats = 1u;
            for (UINT i = 0u; i < repeats; ++i) {
                status = gty_app_character(app,(uint16_t)wparam);
                if (status == GTY_OK) status = gty_app_vi_state(app,&browse);
                if (status != GTY_OK || !browse.cursor.active) break;
            }
            gty_app_input_result(app,status); return 0;
        }
        gty_app_input_result(app, gty_session_preedit(gty_app_active_session(app), vstr_from_buf(NULL, 0u), NULL, 0u, 0u));
        if (app->lifecycle.failure != GTY_OK) return 0;
        gty_app_input_result(app, gty_app_character(app,(uint16_t)wparam));
        return 0;
    }
    case WM_COPY:
    case WM_PASTE: {
        bool handled;
        gty_app_input_result(app, gty_input_action(&app->input,
            message == WM_COPY ? GTY_ACTION_COPY : GTY_ACTION_PASTE,
            vstr_from_buf(NULL, 0u), &handled));
        return 0;
    }
    case WM_SETFOCUS:
        if (!app->process->quick_executing) app->process->quick_target = app->registry_token;
        if (!CreateCaret(window, NULL, 1, 1)) {
            gty_app_input_result(app, GTY_DEPENDENCY_ERROR); return 0;
        }
        gty_app_input_result(app, gty_app_ime_position(app));
        if (app->lifecycle.failure != GTY_OK) return 0;
        gty_app_input_result(app, gty_app_focus(app, true));
        break;
    case WM_KILLFOCUS:
        /* One system caret belongs to this GUI queue. Release before cleanup
         * calls PeekMessage/capture APIs, which can dispatch a new focus owner. */
        { gty_status caret = gty_app_release_caret(window);
          if (caret != GTY_OK) { gty_app_input_result(app,caret); return 0; } }
        memset(app->prefix_held_keys, 0, sizeof(app->prefix_held_keys));
        if (app->termio != NULL) {
            gty_app_input_result(app, gty_session_preedit(gty_app_active_session(app), vstr_from_buf(NULL, 0u), NULL, 0u, 0u));
            if (app->lifecycle.failure != GTY_OK) return 0;
        }
        gty_app_cancel_divider(app);
        if ((app->selection_capture || app->mouse_capture) && GetCapture() == window) (void)ReleaseCapture();
        app->mouse_motion_valid = false;
        gty_app_input_result(app, gty_app_focus(app, false));
        gty_app_input_result(app,gty_app_keyboard_cancel(app,true));
        break;
    case WM_IME_SETCONTEXT:
        return DefWindowProcW(window, message, wparam, lparam & ~((LPARAM)ISC_SHOWUICOMPOSITIONWINDOW));
    case WM_IME_STARTCOMPOSITION:
        memset(app->prefix_held_keys, 0, sizeof(app->prefix_held_keys));
        /* This begins the next input transaction. Its queued commits and END
         * belong to this composition; only previous key correlations expire. */
        gty_app_input_result(app,gty_app_keyboard_cancel(app,false));
        gty_app_cancel_divider(app);
        if (app->termio != NULL) gty_app_input_result(app, gty_app_scroll(app, INT64_MIN));
        if (app->lifecycle.failure != GTY_OK) return 0;
        app->input.composing = true;
        app->input.high_surrogate = 0u;
        gty_app_input_result(app, gty_session_preedit(gty_app_active_session(app), vstr_from_buf(NULL, 0u), NULL, 0u, 0u));
        if (app->lifecycle.failure != GTY_OK) return 0;
        gty_app_input_result(app, gty_app_ime_position(app));
        if (app->lifecycle.failure != GTY_OK) return 0;
        return 0; /* Renderer owns preedit; the system still owns candidates. */
    case WM_IME_ENDCOMPOSITION:
        app->input.composing = false;
        gty_app_input_result(app, gty_session_preedit(gty_app_active_session(app), vstr_from_buf(NULL, 0u), NULL, 0u, 0u));
        return 0;
    case WM_IME_COMPOSITION:
        gty_app_input_result(app, gty_app_ime_position(app));
        if (app->lifecycle.failure != GTY_OK) return 0;
        if ((lparam & GCS_RESULTSTR) != 0) {
            gty_app_input_result(app, gty_app_ime_result(app));
            if (app->lifecycle.failure != GTY_OK) return 0;
            /* Do not let DefWindowProc generate the committed text again. */
            lparam &= ~(GCS_RESULTSTR | GCS_RESULTCLAUSE | GCS_RESULTREADSTR | GCS_RESULTREADCLAUSE);
            if (lparam == 0) return 0;
        }
        if (lparam == 0) gty_app_input_result(app,
            gty_session_preedit(gty_app_active_session(app), vstr_from_buf(NULL, 0u), NULL, 0u, 0u));
        else gty_app_input_result(app, gty_app_ime_preedit(app, wparam, lparam));
        if (app->lifecycle.failure == GTY_OK) gty_app_input_result(app, gty_app_ime_position(app));
        return 0;
    case WM_MOUSELEAVE:
        if (!app->link_capture) gty_app_cancel_link(app);
        break;
    case WM_ENTERSIZEMOVE:
        app->native_sizing = true;
        gty_app_input_result(app,gty_app_keyboard_cancel(app,true));
        break;
    case WM_ENTERMENULOOP:
        app->native_menu_loop = true;
        gty_app_input_result(app,gty_app_keyboard_cancel(app,true));
        break;
    case WM_EXITMENULOOP: app->native_menu_loop = false; break;
    case WM_INPUTLANGCHANGE:
        gty_app_input_result(app,gty_app_keyboard_cancel(app,true));
        break;
    case WM_ACTIVATE:
        if (LOWORD(wparam) != WA_INACTIVE && !app->process->quick_executing) app->process->quick_target = app->registry_token;
        break;
    case WM_ACTIVATEAPP:
        if (wparam == 0u) gty_app_input_result(app,gty_app_keyboard_cancel(app,true));
        break;
    case WM_KEYUP:
    case WM_SYSKEYUP: {
        if (gty_app_link_modifier_key(wparam)) gty_app_input_result(app, gty_app_link_modifier(app, wparam, false));
        bool handled;
        gty_status status = gty_app_keyboard_key(app,message,wparam,lparam,&handled);
        gty_app_input_result(app,status);
        if (status != GTY_OK || handled) return 0;
        break;
    }
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        if (gty_app_link_modifier_key(wparam)) {
            gty_app_input_result(app, gty_app_link_modifier(app, wparam, true));
            if (app->lifecycle.failure != GTY_OK) return 0;
        }
        if (app->link_capture) {
            if (wparam == VK_ESCAPE) gty_app_cancel_link(app);
            return 0;
        }
        if (app->divider_capture && wparam == VK_ESCAPE) { gty_app_cancel_divider(app); return 0; }
        bool handled;
        gty_status status = gty_app_keyboard_key(app,message,wparam,lparam,&handled);
        gty_app_input_result(app, status);
        if (status != GTY_OK || handled) return 0;
        break;
    }
    case WM_PAINT: {
        PAINTSTRUCT paint;
        uint64_t after_frame;
        (void)BeginPaint(window, &paint);
        (void)EndPaint(window, &paint);
        if (app->render_thread != NULL)
            gty_app_input_result(app, gty_render_thread_request_frame(app->render_thread, &after_frame));
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_SETTINGCHANGE:
        if (app->config.app.theme_light.len != 0u) app->system_theme_pending = true;
        return 0;
    case WM_DWMCOMPOSITIONCHANGED:
    case WM_DWMCOLORIZATIONCOLORCHANGED:
        if (app->applying_appearance || app->native_backdrop != GTY_WIN32_BACKDROP_OPAQUE) app->backdrop_pending = true;
        return 0;
    case WM_TIMER: {
        gty_status watch_status = gty_app_quick_tick(app->process);
        if (watch_status==GTY_OK) watch_status=gty_app_notification_tick(app->process);
        if (watch_status == GTY_OK) watch_status = gty_app_backdrop_tick(app);
        if (watch_status == GTY_OK) watch_status = gty_app_watch_tick(app);
        if (watch_status == GTY_OK) watch_status = gty_app_system_theme_tick(app);
        if (watch_status != GTY_OK) { gty_app_input_result(app,watch_status); return 0; }
        gty_status selection_status = gty_app_selection_tick(app);
        if (selection_status != GTY_OK) { gty_app_input_result(app, selection_status); return 0; }
        if (app->link_source.id != 0u && !app->link_capture) {
            char uri[GTY_LINK_MAX_BYTES + 1];
            size_t length;
            uint64_t generation;
            gty_session *source = NULL;
            gty_status status = gty_session_registry_lookup(app->process->session_registry, app->link_source, &source);
            if (status != GTY_OK) { gty_app_input_result(app, status); return 0; }
            status = gty_session_copy_hyperlink(source, app->link_row, app->link_col,
                uri, sizeof(uri), &length, &generation);
            if (status != GTY_OK) { gty_app_input_result(app, status); return 0; }
            if (generation != app->link_generation) gty_app_cancel_link(app);
        }
        if (app->termio != NULL) {
            gty_status status = gty_app_scrollbar(app);
            if (status == GTY_OK) status = gty_app_title(app, false);
            if (status == GTY_OK) status = gty_app_tab_titles(app);
            if (status == GTY_OK) status = gty_app_reap_tabs(app);
            if (status == GTY_OK && app->window != NULL) {
                status = gty_app_progress_tick(app);
                if (status == GTY_CLOSED && app->window == NULL) return 0;
            }
            if (status != GTY_OK) { gty_app_input_result(app, status); return 0; }
        }
        if (app->input.composing) {
            gty_app_input_result(app, gty_app_ime_position(app));
            if (app->lifecycle.failure != GTY_OK) return 0;
        }
        if (app->palette_dialog != NULL) {
            uint64_t available;
            gty_status palette_status = gty_app_palette_available(app, &available);
            if (palette_status != GTY_OK) { gty_app_input_result(app, palette_status); return 0; }
            if (available != app->palette_available)
                (void)gty_app_palette_refresh(app, true);
        }
        gty_app_input_result(app, gty_render_thread_last_status(app->render_thread));
        return 0;
    }
    case WM_CLOSE:
        if (app->lifecycle.close_phase == GTY_WINDOW_CLOSE_ACTIVE) return 0;
        if (app->lifecycle.opening) { gty_window_fence(&app->lifecycle); return 0; }
        gty_app_close_surface(app);
        return 0;
    case WM_DESTROY:
        gty_app_input_result(app,gty_win32_progress_close(&app->taskbar_progress));
        gty_app_input_result(app,gty_app_keyboard_cancel(app,true));
        app->window = NULL;
        gty_app_quick_forget(app);
        if (!gty_app_any_surface(app->process)) {
            int code = gty_window_exit_status(&app->lifecycle);
            gty_process_note_exit(&app->process->control, code); PostQuitMessage(code);
        }
        return 0;
    default: break;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

static gty_status gty_app_parse_options(gty_app *app, int argc, wchar_t *const *argv) {
    int index;
    gty_status status = GTY_OK;
    if (app == NULL || app->process == NULL || argc < 1 || argv == NULL) return GTY_INVALID_ARGUMENT;
    for (index = 1; index < argc; ++index) {
        gty_owned_bytes *destination = NULL;
        size_t maximum=GTY_CONFIG_MAX_PATH_BYTES;
        if (wcscmp(argv[index], L"--command") == 0) { destination = &app->command; maximum=INT_MAX; app->command_explicit = true; }
        else if (wcscmp(argv[index], L"--config") == 0) destination = &app->config_path;
        else if (wcscmp(argv[index], L"--keybinds") == 0) { destination = &app->keybind_path; app->keybinds_explicit = true; }
        else if (wcscmp(argv[index], L"--profile") == 0) destination = &app->startup_profile;
        else if (wcscmp(argv[index], L"--restore-session") == 0) destination = &app->process->restore_path;
        else { status = GTY_INVALID_ARGUMENT; break; }
        if (++index >= argc) { status = GTY_INVALID_ARGUMENT; break; }
        gty_owned_bytes selected={0};
        status=gty_win32_text_utf8(gty_app_retained_allocator(app->process),argv[index],maximum,&selected);
        if (status!=GTY_OK) break;
        if (selected.bytes.len==0u) { gty_owned_bytes_destroy(&selected); status=GTY_INVALID_ARGUMENT; break; }
        gty_owned_bytes_destroy(destination); *destination=selected;
    }
    if (app->command_explicit && app->startup_profile.bytes.data != NULL) return GTY_INVALID_ARGUMENT;
    if (app->process->restore_path.bytes.data != NULL && (app->command_explicit || app->config_path.bytes.data != NULL ||
        app->keybind_path.bytes.data != NULL || app->startup_profile.bytes.data != NULL)) return GTY_INVALID_ARGUMENT;
    return status;
}
static gty_status gty_app_options(gty_app *app) {
    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv == NULL) return GTY_DEPENDENCY_ERROR;
    gty_status status = gty_app_parse_options(app, argc, argv);
    (void)LocalFree(argv); return status;
}

static gty_status gty_app_read_keys(stl_allocator allocator, const char *path, gty_keybind_table *out_keys) {
    gty_win32_file source = {0};
    gty_status status = gty_win32_read_file(allocator, path, GTY_INPUT_MAX_KEY_SOURCE_BYTES, &source);
    if (status == GTY_OK) status = gty_input_parse_keys(source.bytes, out_keys);
    gty_win32_file_destroy(&source);
    return status;
}

static gty_status gty_app_setup_input(gty_app *app,const gty_keybind_table *keys) {
    gty_status status;
    app->hint_port=gty_hint_port_bind(app,&gty_native_hints_vtable);
    {
        status = gty_input_init(&app->input,
            (gty_input_host){app, gty_app_text, gty_app_copy, gty_app_paste, gty_app_scroll,
                gty_app_reload_config, gty_app_search, gty_app_command_palette,
                gty_app_new_tab, gty_app_close_tab, gty_app_cycle_tab,
                gty_app_split, gty_app_close_pane, gty_app_cycle_pane, gty_app_resize_pane, gty_app_equalize_panes,
                gty_app_links, gty_app_toggle_pane_zoom, gty_app_move_tab, gty_app_rename_tab, gty_app_detach, gty_app_profiles,
                gty_app_save_session, gty_app_focus_direction, gty_app_shell_action, gty_app_toggle_vi, gty_app_paste_text},
            keys != NULL ? keys->entries : gty_app_default_bindings, keys != NULL ? keys->count : sizeof(gty_app_default_bindings) / sizeof(gty_app_default_bindings[0]));
        if (status != GTY_OK) return status;
        status = gty_action_chain_add(&app->input.actions,
            (gty_action_interceptor_hook){&app->process->checkpoint_gate, gty_action_modal_before, NULL, NULL});
        if (status != GTY_OK) return status;
        app->palette_gate.allowed_actions = gty_action_mask(GTY_ACTION_COMMAND_PALETTE);
        app->links_gate.allowed_actions = gty_action_mask(GTY_ACTION_LINKS);
        app->rename_gate.allowed_actions = gty_action_mask(GTY_ACTION_RENAME_TAB);
        app->profile_gate.allowed_actions = gty_action_mask(GTY_ACTION_NEW_TAB_PROFILE);
        status = gty_action_chain_add(&app->input.actions,
            (gty_action_interceptor_hook){&app->profile_gate, gty_action_modal_before, NULL, NULL});
        if (status != GTY_OK) return status;
        status = gty_action_chain_add(&app->input.actions,
            (gty_action_interceptor_hook){&app->rename_gate, gty_action_modal_before, NULL, NULL});
        if (status != GTY_OK) return status;
        status = gty_action_chain_add(&app->input.actions,
            (gty_action_interceptor_hook){&app->links_gate, gty_action_modal_before, NULL, NULL});
        if (status != GTY_OK) return status;
        status = gty_action_chain_add(&app->input.actions,
            (gty_action_interceptor_hook){&app->palette_gate, gty_action_modal_before, NULL, NULL});
        if (status != GTY_OK) return status;
        app->divider_gate.allowed_actions = gty_action_mask(GTY_ACTION_COMMAND_PALETTE) |
            gty_action_mask(GTY_ACTION_RESIZE_PANE_LEFT) | gty_action_mask(GTY_ACTION_RESIZE_PANE_RIGHT) |
            gty_action_mask(GTY_ACTION_RESIZE_PANE_UP) | gty_action_mask(GTY_ACTION_RESIZE_PANE_DOWN) |
            gty_action_mask(GTY_ACTION_EQUALIZE_PANES);
        status = gty_action_chain_add(&app->input.actions,
            (gty_action_interceptor_hook){&app->divider_gate, gty_action_modal_before, NULL, NULL});
        if (status != GTY_OK) return status;
        if (keys == NULL && app->keybind_path.bytes.data != NULL) {
            status = gty_app_read_keys(gty_app_retained_allocator(app->process), app->keybind_path.bytes.data, &app->input.keys);
            if (status != GTY_OK) return status;
        }
    }
    return GTY_OK;
}

/* Storage allocator/code outlive resulting config/restore owners. Independent
 * consumers choose their own longer-lived domain; production bootstrap chooses
 * retained application storage explicitly. Partial app cleanup stays with host. */
static gty_status gty_app_configure_selected(gty_app *app,stl_allocator allocator,gty_workspace **restore_owner) {
    gty_status status;
    if (restore_owner == NULL || !gty_allocator_valid(allocator)) return GTY_INVALID_ARGUMENT;
    if (*restore_owner != NULL) return GTY_INVALID_STATE;
    if (app->process->restore_path.bytes.data != NULL) {
        gty_win32_file bytes = {0};
        status = gty_win32_read_file(allocator, app->process->restore_path.bytes.data, GTY_WORKSPACE_MAX_BYTES, &bytes);
        if (status == GTY_OK) status = gty_workspace_decode(allocator, bytes.bytes, restore_owner);
        gty_win32_file_destroy(&bytes);
        if (status == GTY_OK) app->process->restore = *restore_owner;
        return status;
    }
    if (app->config_path.bytes.data == NULL) {
        wchar_t module_path[32768];
        DWORD length = GetModuleFileNameW(NULL, module_path, 32768u);
        if (length == 0u) return GTY_DEPENDENCY_ERROR;
        if (length >= 32768u) return GTY_CAPACITY_EXCEEDED;
        gty_owned_bytes module={0};
        stl_allocator retained=gty_app_retained_allocator(app->process);
        status=gty_win32_text_utf8(retained,module_path,GTY_CONFIG_MAX_PATH_BYTES,&module);
        if (status==GTY_OK) status=gty_app_owned_path(retained,vstr_from_cstr("cleartty.ini"),module.bytes,&app->config_path);
        gty_owned_bytes_destroy(&module);
        if (status != GTY_OK) return status;
    }
    {
        status = gty_config_load(allocator,gty_app_retained_allocator(app->process),app->config_path.bytes, 1, gty_app_config_reader,
            &allocator, &app->config, &app->config_source, &app->config_error);
        if (status == GTY_OK) status = gty_app_resolve_theme(&app->config,app->config_source,&app->system_dark);
        if (status != GTY_OK) return status;
    }

    status = gty_app_select_startup(app); if (status != GTY_OK) return status;
    gty_owned_bytes keys_path = {0};
    status = gty_app_key_path(app, &app->config, app->config_source, &keys_path);
    if (status != GTY_OK) return status;
    gty_owned_bytes_destroy(&app->keybind_path); app->keybind_path = keys_path;
    status = gty_app_setup_input(app, NULL); if (status != GTY_OK) return status;

    app->rows = (uint32_t)app->config.surface.rows;
    app->cols = (uint32_t)app->config.surface.cols;
    return GTY_OK;
}
static gty_status gty_app_configure(gty_app *app, gty_workspace **restore_owner) {
    gty_config_defaults(&app->config);
    gty_status status = gty_app_options(app);
    return status == GTY_OK ? gty_app_configure_selected(app,gty_app_retained_allocator(app->process),restore_owner) : status;
}

static gty_status gty_app_open_window(gty_app *app,UINT dpi,const RECT *placement,
    const gty_workspace_window *saved) {
    gty_font_metrics metrics;
    gty_status status;
    WNDCLASSW cls = {0};
    RECT rect;
    DWORD style = gty_app_frame_style(app->config.window.decorations);
    if (saved != NULL && saved->maximized) style |= WS_MAXIMIZE;
    status = gty_font_get_metrics(app->font, &metrics);
    if (status != GTY_OK) return status;
    status = gty_win32_progress_prepare(&app->taskbar_progress);
    if (status != GTY_OK) return status;
    cls.style = CS_OWNDC | CS_DBLCLKS;
    cls.lpfnWndProc = gty_app_window_proc;
    cls.hInstance = app->instance;
    cls.hCursor = LoadCursorA(NULL, IDC_IBEAM);
    cls.lpszClassName = L"ClearTTY_Surface";
    if (app->process->window_class == 0u) {
        app->process->window_class = RegisterClassW(&cls);
        if (app->process->window_class == 0u) return GTY_DEPENDENCY_ERROR;
    }
    /* Every new surface starts with a tab. Reserve the strip before creating
     * the HWND, including detach, so activation cannot consume terminal rows. */
    int strip = MulDiv(GTY_APP_TAB_STRIP_DIP,(int)dpi,96);
    if (dpi == 0u || strip <= 0) return GTY_DEPENDENCY_ERROR;
    uint64_t width = (uint64_t)metrics.cell_width*app->cols,
        height = (uint64_t)metrics.cell_height*app->rows+(uint32_t)strip;
    if (width > LONG_MAX || height > LONG_MAX) return GTY_CAPACITY_EXCEEDED;
    status = gty_app_frame_extents(app->config.window.decorations,(LONG)width,(LONG)height,dpi,&rect);
    if (status != GTY_OK) return status;
    app->native_decorations = app->config.window.decorations;
    app->native_backdrop = GTY_WIN32_BACKDROP_OPAQUE;
    app->backdrop_pending = false; app->appearance_dpi = 0u;
    gty_drop_mode drop_mode;
    status=gty_drop_mode_parse(app->config.window.drop_quoting,&drop_mode);
    if (status!=GTY_OK) return status;
    app->window = CreateWindowExW(drop_mode==GTY_DROP_NONE?0u:WS_EX_ACCEPTFILES, cls.lpszClassName, L"ClearTTY", style,
        placement != NULL ? placement->left : CW_USEDEFAULT, placement != NULL ? placement->top : CW_USEDEFAULT,
        saved != NULL ? (int)saved->width : rect.right - rect.left,
        saved != NULL ? (int)saved->height : rect.bottom - rect.top,
        NULL, NULL, app->instance, app);
    if (app->window == NULL) return GTY_DEPENDENCY_ERROR;
    if (app->lifecycle.failure != GTY_OK) return app->lifecycle.failure;
    status = gty_win32_backdrop_check(app->window,gty_app_backdrop_mode(&app->config.window));
    if (status != GTY_OK) return status;
    {
        INITCOMMONCONTROLSEX controls = {sizeof(controls), ICC_TAB_CLASSES};
        if (!InitCommonControlsEx(&controls)) return GTY_DEPENDENCY_ERROR;
        app->tab_control = CreateWindowExW(0, WC_TABCONTROLW, L"Terminal tabs (double-click to rename)",
            WS_CHILD | TCS_BOTTOM | TCS_FOCUSNEVER | TCS_FIXEDWIDTH | TCS_OWNERDRAWFIXED,
            0, 0, 1, 1, app->window, (HMENU)(INT_PTR)GTY_IDC_TABS, app->instance, NULL);
        if (app->tab_control == NULL) return GTY_DEPENDENCY_ERROR;
        if (!SetWindowSubclass(app->tab_control, gty_app_tab_proc, 1u, (DWORD_PTR)app)) return GTY_DEPENDENCY_ERROR;
        (void)SendMessageW(app->tab_control, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), FALSE);
    }
    return GTY_OK;
}

static gty_status gty_app_prepare_surface_saved(gty_app *app,UINT dpi,const RECT *placement,
    const gty_workspace_window *saved) {
    gty_gl_renderer_config config = {0};
    gty_status status;
    status = gty_app_activate_watch(app);
    if (status == GTY_OK) app->system_theme_pending = app->config.app.theme_light.len != 0u;
    if (status != GTY_OK) return status;
    status = gty_app_open_window(app,dpi,placement,saved);
    if (status != GTY_OK) return status;
    if (saved != NULL) {
        UINT actual = GetDpiForWindow(app->window);
        if (actual == 0u) return GTY_DEPENDENCY_ERROR;
        if (actual != dpi) {
            gty_font *font = NULL;
            status = gty_app_load_font(app, &app->config, app->config_source, actual, &font);
            if (status != GTY_OK) return status;
            gty_font_destroy(app->font); app->font = font;
        }
        WINDOWPLACEMENT position = {0}; position.length = sizeof(position);
        position.showCmd = SW_HIDE;
        position.rcNormalPosition = *placement;
        if (!SetWindowPlacement(app->window, &position)) return GTY_DEPENDENCY_ERROR;
        status = gty_app_tab_layout(app); if (status != GTY_OK) return status;
        RECT client; gty_font_metrics metrics;
        if (!GetClientRect(app->window, &client)) return GTY_DEPENDENCY_ERROR;
        status = gty_font_get_metrics(app->font, &metrics); if (status != GTY_OK) return status;
        uint32_t strip = gty_app_tab_height(app, app->tab_set.model.count);
        if (client.right <= 0 || client.bottom <= (LONG)strip) return GTY_CAPACITY_EXCEEDED;
        app->cols = (uint32_t)client.right/metrics.cell_width;
        app->rows = ((uint32_t)client.bottom-strip)/metrics.cell_height;
        if (app->cols == 0u || app->rows == 0u || app->cols > GTY_MAX_SCREEN_COLS || app->rows > GTY_MAX_SCREEN_ROWS ||
            (uint64_t)app->cols*app->rows > GTY_GL_MAX_GRID_CELLS) return GTY_CAPACITY_EXCEEDED;
    }
    config.native_window = app->window;
    config.gpu_budget = &app->process->gpu_budget;
    config.allocator=(stl_allocator){app->process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
    config.rows = app->rows;
    config.cols = app->cols;
    config.font = app->font;
    config.show_cursor = true;
    config.min_contrast = app->config.renderer.min_contrast;
    config.linear_correction = app->config.renderer.linear_correction;
    config.background_transparency = 1.f-app->config.window.opacity;
    config.continuous_frames = !app->config.renderer.damage_driven;
    config.cursor_blink_interval_ms = (uint32_t)app->config.cursor.blink_interval_ms;
    config.cursor_color = app->config.colors.cursor;
    config.cursor_text_color = app->config.colors.cursor_text;
    status = gty_app_render_factory_create(&app->services.renderers, &config, &app->renderer);
    if (status != GTY_OK) return status;
    return GTY_OK;
}
static gty_status gty_app_prepare_surface(gty_app *app,UINT dpi,const RECT *placement) {
    return gty_app_prepare_surface_saved(app, dpi, placement, NULL);
}

static gty_status gty_app_open_surface(gty_app *app,const gty_app_services *services) {
    app->services = *services; UINT dpi = GetDpiForSystem();
    stl_allocator allocator={app->process,gty_app_cpu_allocate,gty_app_cpu_deallocate};vstr rule_id={0};
    gty_status status=gty_app_hint_rules_admit(allocator,app->config_source,&rule_id);
    if(status==GTY_OK) status = gty_count_reservation_take(&app->process->startup_threads, &app->render_charge);
    if (status == GTY_OK) status = gty_app_load_font(app,&app->config,app->config_source,dpi,&app->font);
    if (status != GTY_OK) return status;
    status = gty_app_prepare_surface(app,dpi,NULL); if (status != GTY_OK) return status;
    gty_app_launch launch = {0};
    status = gty_app_initial_launch(gty_app_retained_allocator(app->process),app,&launch);
    if (status != GTY_OK) return status;
    gty_app_tab_set initial = {0}; gty_session *session = NULL; gty_tab_registration *identity = NULL;
    status = gty_app_tabs_clone(app, 1u, &initial);
    if (status == GTY_OK) status = gty_window_tabs_init(&initial.model, 1u, 0u, 2u);
    if (status == GTY_OK) status = gty_tab_registration_create(app->process->tab_registry, &app->process->restore_tabs, &identity);
    if (status == GTY_OK) status = gty_app_spawn_archive(app, &launch, launch.directory.bytes,app->cols, app->rows, (vstr){0},
        &app->process->restore_sessions, &app->process->startup_threads, &session);
    if (status == GTY_OK) status = gty_app_tab_init(&initial.items[0], session, 1u);
    if (status == GTY_OK) initial.items[0].identity = identity;
    if (status != GTY_OK) {
        gty_session_destroy(session); gty_tab_registration_destroy(identity);
        gty_app_tabs_discard(&initial); gty_app_launch_destroy(&launch); return status;
    }
    initial.items[0].launch = launch;
    gty_app_adopt_tabs(app, &initial);
    if (launch.title.bytes.data != NULL) {
        status=gty_owned_bytes_copy((stl_allocator){app->process,gty_app_cpu_allocate,gty_app_cpu_deallocate},launch.title.bytes,GTY_APP_MAX_TAB_NAME_BYTES,&app->tab_set.items[0].name);
        if (status!=GTY_OK) return status;
    }
    gty_render_layout layout;
    status = gty_app_make_layout(&app->tab_set.items[0], app->cols, app->rows, &layout);
    if (status != GTY_OK) return status;
    status = gty_app_start_render(app, &layout);
    if (status != GTY_OK) return status;
    gty_app_bind_tabs(app);
    gty_app_geometry(app, &layout);
    status = gty_app_appearance_flush_dpi(app); if (status != GTY_OK) return status;
    status = gty_app_tabs_rebuild(app);
    if (status != GTY_OK) return status;
    status = gty_app_title(app, true); if (status != GTY_OK) return status;
    (void)ShowWindow(app->window, app->show);
    status = gty_app_scrollbar(app);
    if (status != GTY_OK) return status;
    (void)UpdateWindow(app->window);
    if (SetTimer(app->window, 1u, 100u, NULL) == 0u) {
        status = GTY_DEPENDENCY_ERROR; return status;
    }
    return GTY_OK;
}

/* Empty means the inherited parent directory, captured now without chdir. */
/* GUI synchronous borrow: input and canonical UTF16 buffers overlap until the
 * native query completes. Both use the copied allocator and original extents;
 * the exact UTF8 result selects the same allocator and publishes on success. */
static gty_status gty_app_snapshot_path(stl_allocator allocator,vstr value,gty_owned_bytes *out) {
    if (!gty_allocator_valid(allocator) || !vstr_is_valid(value) || out==NULL) return GTY_INVALID_ARGUMENT;
    if (!gty_owned_bytes_empty(out)) return GTY_INVALID_STATE;
    if (value.len > GTY_CONFIG_MAX_PATH_BYTES) return GTY_CAPACITY_EXCEEDED;
    wchar_t *wide = NULL, *full = NULL;
    void *wide_owner=NULL,*full_owner=NULL; size_t wide_bytes=0u,full_bytes=0u;
    gty_status status = GTY_OK;
    if (value.len != 0u) {
        if (memchr(value.data, 0, value.len) != NULL) return GTY_INVALID_DATA;
        int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data, (int)value.len, NULL, 0);
        if (units <= 0) return GTY_INVALID_DATA;
        if (units >= 32767) return GTY_CAPACITY_EXCEEDED;
        status=gty_array_allocate(allocator,(size_t)units+1u,sizeof(wchar_t),&wide_owner,&wide_bytes);
        if (status!=GTY_OK) return status;
        wide=wide_owner;
        if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data, (int)value.len, wide, units) != units) { status = GTY_INVALID_DATA; goto cleanup; }
        wide[units] = L'\0';
    }
    DWORD count = wide != NULL ? GetFullPathNameW(wide, 0u, NULL, NULL) : GetCurrentDirectoryW(0u, NULL);
    if (count == 0u) { status = GTY_IO_ERROR; goto cleanup; }
    if (count > 32767u) { status = GTY_CAPACITY_EXCEEDED; goto cleanup; }
    status=gty_array_allocate(allocator,count,sizeof(wchar_t),&full_owner,&full_bytes);
    if (status!=GTY_OK) goto cleanup;
    full=full_owner;
    DWORD length = wide != NULL ? GetFullPathNameW(wide, count, full, NULL) : GetCurrentDirectoryW(count, full);
    if (length == 0u || length >= count) { status = GTY_IO_ERROR; goto cleanup; }
    int byte_count=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,full,(int)length,NULL,0,NULL,NULL);
    if (byte_count<=0) { status=GTY_INVALID_DATA; goto cleanup; }
    gty_owned_bytes copy={0};
    status=gty_owned_bytes_allocate(allocator,(size_t)byte_count,GTY_CONFIG_MAX_PATH_BYTES,&copy);
    if (status!=GTY_OK) goto cleanup;
    if (WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,full,(int)length,(char *)copy.bytes.data,byte_count,NULL,NULL)!=byte_count) {
        gty_owned_bytes_destroy(&copy); status=GTY_INVALID_DATA; goto cleanup;
    }
    *out = copy;
cleanup:
    if (wide_owner!=NULL) allocator.deallocate(allocator.context,wide_owner,wide_bytes);
    if (full_owner!=NULL) allocator.deallocate(allocator.context,full_owner,full_bytes);
    return status;
}

/* Capture-local borrowed enumeration. Native surfaces are reaped only after
 * the outer GUI invocation; the controller retains no entries after return. */
typedef struct gty_app_capture {
    gty_app *requester;
    vec_alloc_t *storage;
    gty_app_inventory_memory memory;
    gty_window_token *windows;
    uint32_t count;
} gty_app_capture;
static gty_status gty_app_capture_process(gty_app_capture *capture) {
    gty_app_process *process = capture->requester->process;
    if (process->control.failure != GTY_OK) return process->control.failure;
    if (gty_process_stopping(&process->control) || process->migrating || process->restoring) return GTY_INVALID_STATE;
    return GTY_OK;
}
static gty_status gty_app_capture_window(gty_app_capture *capture, uint32_t index, gty_app **out) {
    gty_status status = gty_app_capture_process(capture);
    if (status != GTY_OK) return status;
    if (index >= capture->count) return GTY_INVALID_ARGUMENT;
    gty_window_binding binding;
    status = gty_window_registry_lookup(capture->requester->process->windows, capture->windows[index], &binding);
    if (status != GTY_OK) return status;
    gty_app *app = binding.owner;
    if (app == NULL) return GTY_INVALID_STATE;
    if (app->lifecycle.stopping || app->lifecycle.opening || app->window == NULL || app->render_thread == NULL) return GTY_INVALID_STATE;
    status = gty_render_thread_last_status(app->render_thread);
    if (status == GTY_OK) *out = app;
    return status;
}
static gty_status gty_app_capture_describe(void *self, gty_workspace_capture_info *out) {
    gty_app_capture *capture = self;
    gty_status status = gty_app_capture_process(capture);
    if (status != GTY_OK) return status;
    if (capture->storage != NULL || capture->count != 0u) return GTY_INVALID_STATE;
    uint32_t active = UINT32_MAX;
    for (size_t i = 0u; i < gty_app_surface_capacity(capture->requester->process); ++i) {
        gty_app *app = gty_app_surface_at(capture->requester->process, i);
        if (app == NULL || app->window == NULL) continue;
        if (capture->count == UINT32_MAX) return GTY_CAPACITY_EXCEEDED;
        if (app == capture->requester) active = capture->count;
        ++capture->count;
    }
    if (active == UINT32_MAX) return GTY_INVALID_STATE;
    capture->memory.process = capture->requester->process;
    status = gty_app_inventory_create(&capture->memory, capture->count, &capture->storage);
    if (status != GTY_OK) return status;
    capture->windows = vec_alloc_at(capture->storage, 0u);
    uint32_t index = 0u;
    for (size_t i = 0u; i < gty_app_surface_capacity(capture->requester->process); ++i) {
        gty_app *app = gty_app_surface_at(capture->requester->process, i);
        if (app != NULL && app->window != NULL) capture->windows[index++] = app->registry_token;
    }
    *out = (gty_workspace_capture_info){capture->count, active};
    return GTY_OK;
}
static gty_status gty_app_capture_read_window(void *self, uint32_t index, gty_workspace_window_view *out) {
    gty_app *app = NULL;
    gty_status status = gty_app_capture_window(self, index, &app);
    if (status != GTY_OK) return status;
    WINDOWPLACEMENT placement = {0}; placement.length = sizeof(placement);
    if (!GetWindowPlacement(app->window, &placement)) return GTY_DEPENDENCY_ERROR;
    status = gty_app_capture_window(self, index, &app);
    if (status != GTY_OK) return status;
    int64_t width = (int64_t)placement.rcNormalPosition.right - placement.rcNormalPosition.left;
    int64_t height = (int64_t)placement.rcNormalPosition.bottom - placement.rcNormalPosition.top;
    if (width <= 0 || width > INT32_MAX || height <= 0 || height > INT32_MAX) return GTY_INVALID_DATA;
    if (app->tab_set.model.count > UINT32_MAX) return GTY_CAPACITY_EXCEEDED;
    *out = (gty_workspace_window_view){
        .rows = app->render_layout.rows, .cols = app->render_layout.cols,
        .tab_count = (uint32_t)app->tab_set.model.count, .active_tab = (uint32_t)gty_app_active_tab(app),
        .x = placement.rcNormalPosition.left, .y = placement.rcNormalPosition.top,
        .width = (uint32_t)width, .height = (uint32_t)height,
        .maximized = placement.showCmd == SW_SHOWMAXIMIZED ||
            ((placement.showCmd == SW_SHOWMINIMIZED || placement.showCmd == SW_MINIMIZE) &&
                (placement.flags & WPF_RESTORETOMAXIMIZED) != 0u),
        .keybinds_explicit = app->keybinds_explicit, .generation = app->config.generation,
        .source = app->config_source, .command = app->command.bytes,
        .keybind_path = app->keybind_path.bytes, .keys = app->input.keys};
    return GTY_OK;
}
static gty_status gty_app_capture_read_tab(void *self, const gty_workspace_tab_ref *ref, gty_workspace_tab_view *out) {
    gty_app *app = NULL;
    gty_status status = gty_app_capture_window(self, ref->window, &app);
    if (status != GTY_OK) return status;
    if (ref->tab >= app->tab_set.model.count || ref->tab >= app->tab_set.capacity) return GTY_INVALID_STATE;
    const gty_app_tab *tab = &app->tab_set.items[ref->tab];
    *out = (gty_workspace_tab_view){.split = tab->topology.split, .focused_pane = tab->topology.focused_pane,
        .zoomed = tab->topology.zoomed, .name = tab->name.bytes, .profile = tab->launch.id.bytes,
        .command = tab->launch.command.bytes, .directory = tab->launch.directory.bytes, .title = tab->launch.title.bytes};
    return GTY_OK;
}
static gty_status gty_app_capture_read_pane(void *self, const gty_workspace_pane_ref *ref, gty_workspace_pane *out) {
    gty_app *app = NULL;
    gty_status status = gty_app_capture_window(self, ref->window, &app);
    if (status != GTY_OK) return status;
    if (ref->tab >= app->tab_set.model.count || ref->tab >= app->tab_set.capacity || ref->pane >= GTY_SPLIT_MAX_PANES)
        return GTY_INVALID_STATE;
    gty_session *session = app->tab_set.items[ref->tab].owners[ref->pane];
    if (session == NULL) return GTY_OK;
    out->present = true;
    vstr directory;
    status = gty_session_launch_directory(session,&directory);
    if (status == GTY_OK) {
        if (directory.len == 0u) return GTY_INVALID_STATE;
        status = gty_owned_bytes_copy(ref->allocator,directory,GTY_WORKSPACE_MAX_BYTES,&out->directory);
    }
    if (status == GTY_OK) status = gty_session_dimensions(session, &out->rows, &out->cols);
    size_t maximum = ref->max_transcript_bytes < GTY_TRANSCRIPT_MAX_BYTES ? ref->max_transcript_bytes : GTY_TRANSCRIPT_MAX_BYTES;
    if (status == GTY_OK) status = gty_session_copy_transcript(ref->allocator,session,maximum,&out->transcript);
    return status;
}
static gty_status gty_app_capture_resolve(void *self, stl_allocator allocator,const vstr *path,gty_owned_bytes *out) {
    gty_status status = gty_app_capture_process(self);
    return status==GTY_OK ? gty_app_snapshot_path(allocator,*path,out) : status;
}
CMETA_IMPLEMENTS(gty_workspace_source, gty_app_workspace_source, 0u,
    .describe = gty_app_capture_describe, .window = gty_app_capture_read_window,
    .tab = gty_app_capture_read_tab, .pane = gty_app_capture_read_pane, .resolve_path = gty_app_capture_resolve);



typedef struct gty_app_checkpoint_writer {
    gty_app_process *process;
    gty_win32_checkpoint *checkpoint;
} gty_app_checkpoint_writer;

static gty_status gty_app_checkpoint_prepare(void *self, const gty_workspace_write *request) {
    gty_app_checkpoint_writer *writer = self;
    stl_allocator allocator = {writer->process, gty_app_cpu_allocate, gty_app_cpu_deallocate};
    return gty_win32_checkpoint_prepare(allocator, request->path, request->contents, request->max_bytes,
        request->validate_previous, request->validation_context, &writer->checkpoint, &writer->process->checkpoint_result);
}
static gty_status gty_app_checkpoint_commit(void *self, fs_replace_state_t *out_state) {
    gty_app_checkpoint_writer *writer = self;
    gty_status status = gty_win32_checkpoint_commit(writer->checkpoint, &writer->process->checkpoint_result);
    *out_state = writer->process->checkpoint_result.state;
    return status;
}
static void gty_app_checkpoint_release(void *self) {
    gty_app_checkpoint_writer *writer = self;
    gty_win32_checkpoint_destroy(writer->checkpoint); writer->checkpoint = NULL;
}
CMETA_IMPLEMENTS(gty_workspace_writer, win32_checkpoint_writer, 0u,
    .prepare = gty_app_checkpoint_prepare, .commit = gty_app_checkpoint_commit, .release = gty_app_checkpoint_release);

/* Native gates/providers and last successful path adoption. Control owns the
 * save schedule; the invocation-local writer alone owns its native checkpoint. */
static gty_status gty_app_workspace_save(gty_app *app, vstr path) {
    if (app == NULL || app->process == NULL || !vstr_is_valid(path) || path.len == 0u)
        return GTY_INVALID_ARGUMENT;
    gty_app_process *process = app->process;
    if (process->checkpoint_gate.active) return GTY_INVALID_STATE;
    process->checkpoint_result = (gty_win32_checkpoint_result){SALTS_FS_REPLACE_NOT_PUBLISHED, 0u};
    gty_app_capture capture = {.requester = app};
    gty_app_checkpoint_writer writer = {.process = process};
    gty_owned_bytes target={0};
    stl_allocator allocator = gty_app_retained_allocator(process);
    gty_status status = gty_workspace_save(allocator,
        gty_workspace_source_bind(&capture, &gty_app_workspace_source_vtable),
        gty_workspace_writer_bind(&writer, &win32_checkpoint_writer_vtable), path, GTY_WORKSPACE_MAX_BYTES, &target);
    vec_alloc_destroy(capture.storage); if (capture.memory.bytes != 0u) abort();
    if (status == GTY_OK) {
        gty_owned_bytes_destroy(&process->checkpoint_path); process->checkpoint_path = target;
    }
    return status;
}

static gty_status gty_app_save_reason(stl_allocator allocator,const gty_app_process *process,
    gty_status failure,const char *path,gty_owned_bytes *out) {
    if (!gty_allocator_valid(allocator) || process==NULL || out==NULL) return GTY_INVALID_ARGUMENT;
    if (!gty_owned_bytes_empty(out)) return GTY_INVALID_STATE;
    char native[32]; int written=fmt(native,sizeof(native),"{}",process->checkpoint_result.native_error);
    if (written<=0 || (size_t)written>=sizeof(native)) return GTY_INVALID_STATE;
    const vstr fields[]={vstr_from_cstr(gty_status_string(failure)),vstr_from_cstr(path!=NULL?path:"(file dialog)"),
        vstr_from_buf(native,(size_t)written),vstr_from_cstr(process->checkpoint_result.state==SALTS_FS_REPLACE_NOT_PUBLISHED?
            "No checkpoint was committed.":"The commit outcome could not be confirmed.")};
    static const char pattern[]="{}\nSession: {}\nWindows error: {}\n{}\nClearTTY will close.";
    gty_status status=gty_win32_text_allocate(allocator,sizeof(pattern)-1u-8u,fields,4u,INT_MAX,out);
    if (status!=GTY_OK) return status;
    return gty_win32_text_complete(out,fmt((char *)out->bytes.data,out->bytes.len+1u,pattern,
        fields[0],fields[1],fields[2],fields[3]));
}

static gty_status gty_app_save_session(void *context, bool choose_path) {
    gty_app *app = context;
    gty_app_process *process = app->process;
    if (process->control.failure != GTY_OK) return process->control.failure;
    if (gty_process_stopping(&process->control) || process->migrating || process->restoring || process->checkpoint_gate.active)
        return GTY_INVALID_STATE;
    const char *known = process->checkpoint_path.bytes.data != NULL ? process->checkpoint_path.bytes.data : process->restore_path.bytes.data;
    gty_owned_bytes selected = {0};
    gty_status status = GTY_OK;
    if (choose_path || known == NULL) {
        enum { GTY_SAVE_PATH_UNITS = 32768 };
        stl_allocator allocator={process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
        void *storage=NULL; size_t bytes=0u;
        status=gty_array_allocate(allocator,GTY_SAVE_PATH_UNITS,sizeof(wchar_t),&storage,&bytes);
        if (status!=GTY_OK) return status;
        wchar_t *wide=storage;
        if (known != NULL) {
            int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, known, -1, NULL, 0);
            if (units <= 0 || units > GTY_SAVE_PATH_UNITS) { allocator.deallocate(allocator.context,storage,bytes); return GTY_INVALID_DATA; }
            if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, known, -1, wide, units) != units) {
                allocator.deallocate(allocator.context,storage,bytes); return GTY_INVALID_DATA;
            }
            /* The native file picker rejects '/' in lpstrFile even though
             * Win32 file IO accepts it as a directory separator. */
            for (int i = 0; i < units; ++i) if (wide[i] == L'/') wide[i] = L'\\';
        } else wcscpy_s(wide, GTY_SAVE_PATH_UNITS, L"workspace.ctty");
        OPENFILENAMEW dialog = {0}; dialog.lStructSize = sizeof(dialog);
        dialog.hwndOwner = app->window; dialog.lpstrFile = wide; dialog.nMaxFile = GTY_SAVE_PATH_UNITS;
        dialog.lpstrFilter = L"ClearTTY session (*.ctty)\0*.ctty\0\0";
        dialog.lpstrTitle = L"Save ClearTTY session"; dialog.lpstrDefExt = L"ctty";
        dialog.Flags = OFN_EXPLORER | OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        process->checkpoint_gate.active = true;
        BOOL accepted = GetSaveFileNameW(&dialog);
        DWORD error = accepted ? 0u : CommDlgExtendedError();
        process->checkpoint_gate.active = false;
        if (process->control.failure != GTY_OK) { allocator.deallocate(allocator.context,storage,bytes); return process->control.failure; }
        if (!accepted) {
            allocator.deallocate(allocator.context,storage,bytes);
            if (error == 0u) return GTY_OK;
            process->checkpoint_result = (gty_win32_checkpoint_result){SALTS_FS_REPLACE_NOT_PUBLISHED, error};
            status = GTY_IO_ERROR;
        } else {
            status=gty_win32_text_utf8(allocator,wide,GTY_CONFIG_MAX_PATH_BYTES,&selected);
            allocator.deallocate(allocator.context,storage,bytes);
            if (status!=GTY_OK) return status;
            known = selected.bytes.data;
        }
    }
    if (status == GTY_OK) status = gty_app_workspace_save(app, vstr_from_cstr(known));
    if (status != GTY_OK) {
        gty_app_input_result(app, status);
        stl_allocator allocator=gty_app_retained_allocator(process);
        gty_owned_bytes message={0};
        gty_status reported=gty_app_save_reason(allocator,process,status,known,&message);
        if (reported==GTY_OK) reported=gty_win32_message_text(allocator,app->window,message.bytes,
            L"ClearTTY could not save the session",MB_OK | MB_ICONERROR,MessageBoxW);
        gty_app_input_result(app,reported); gty_owned_bytes_destroy(&message);

    }
    gty_owned_bytes_destroy(&selected); return status;
}

typedef struct gty_app_restore_context {
    gty_app_process *process;
    UINT dpi;
    vec_alloc_t *storage;
    gty_app_inventory_memory memory;
    gty_window_token *tokens;
} gty_app_restore_context;

static gty_status gty_app_restore_status(const gty_app_restore_context *context) {
    if (context->process->control.failure != GTY_OK) return context->process->control.failure;
    return gty_process_stopping(&context->process->control) ? GTY_CLOSED : GTY_OK;
}

static gty_status gty_app_restore_initialize(void *self, const gty_restore_window *request) {
    gty_app_restore_context *context = self;
    gty_status admission = gty_app_restore_status(context); if (admission != GTY_OK) return admission;
    gty_app_process *process = context->process;
    const gty_workspace_window *w = request->saved;
    gty_app *app = process->initial;
    if (request->index != 0u) {
        gty_status allocated=gty_app_window_adopt(process,context->tokens[request->index],&app);
        if (allocated!=GTY_OK) return allocated;
    }
    if (request->index == 0u) gty_app_release_storage(app);
    /* Adopt before any fallible preparation: the component host closes every
     * partial owner if this or a later restore operation fails. */
    app->process = process; app->instance = process->initial->instance;
    app->config_from_snapshot = true;
    app->lifecycle.opening = true; app->services = process->services;
    app->rows = w->rows; app->cols = w->cols; app->show = w->maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
    gty_app_tab_set initial = {0};
    gty_status status = gty_count_reservation_take(&process->startup_threads, &app->render_charge);
    if (status == GTY_OK) status = gty_app_tabs_clone(app, w->tab_count, &initial);
    if (status == GTY_OK) {
        app->tab_set = initial; /* Partial records belong to process cleanup. */
        status = gty_window_tabs_init(&app->tab_set.model, w->tab_count, w->active_tab, w->tab_count+1u);
    }
    stl_allocator config_allocator = {process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
    if (status == GTY_OK) status = gty_config_source_clone(config_allocator,w->source, w->config.generation, &app->config, &app->config_source);
    if (status == GTY_OK) status = gty_app_resolve_theme(&app->config,app->config_source,&app->system_dark);
    if(status==GTY_OK) {
        stl_allocator allocator={process,gty_app_cpu_allocate,gty_app_cpu_deallocate};vstr rule_id={0};
        status=gty_app_hint_rules_admit(allocator,app->config_source,&rule_id);
    }
    stl_allocator retained=gty_app_retained_allocator(process);
    if (status == GTY_OK && w->command.bytes.len!=0u) status = gty_owned_bytes_copy(retained,w->command.bytes,INT_MAX,&app->command);
    if (status == GTY_OK && w->config_path.bytes.len!=0u) status = gty_owned_bytes_copy(retained,w->config_path.bytes,GTY_CONFIG_MAX_PATH_BYTES,&app->config_path);
    if (status == GTY_OK && w->keybind_path.bytes.len!=0u) status = gty_owned_bytes_copy(retained,w->keybind_path.bytes,GTY_CONFIG_MAX_PATH_BYTES,&app->keybind_path);
    app->keybinds_explicit = w->keybinds_explicit;
    if (status == GTY_OK) status = gty_app_setup_input(app, &w->keys);
    if (status == GTY_OK) status = gty_app_load_font(app, &app->config, app->config_source, context->dpi, &app->font);
    return status == GTY_OK ? gty_app_restore_status(context) : status;
}

static gty_status gty_app_restore_surface(void *self, const gty_restore_window *request, gty_restore_grid *out) {
    gty_app_restore_context *context = self;
    gty_status admission = gty_app_restore_status(context); if (admission != GTY_OK) return admission;
    gty_app *app = gty_app_surface_at(context->process, request->index);
    const gty_workspace_window *w = request->saved;
    RECT placement = {w->x, w->y, w->x+(LONG)w->width, w->y+(LONG)w->height};
    gty_status status = gty_app_prepare_surface_saved(app, context->dpi, &placement, w);
    if (status == GTY_OK) *out = (gty_restore_grid){app->cols, app->rows, (uint32_t)app->config.surface.scrollback_lines};
    return status;
}

static gty_status gty_app_restore_tab(void *self, const gty_restore_tab *request) {
    gty_app_restore_context *context = self;
    gty_status admission = gty_app_restore_status(context); if (admission != GTY_OK) return admission;
    const gty_workspace_tab *t = request->saved;
    gty_app *owner=gty_app_surface_at(context->process,request->window);
    gty_app_tab *tab = &owner->tab_set.items[request->index];
    gty_status status = gty_tab_topology_restore(&t->split, t->focused_pane, t->zoomed, &tab->topology);
    if (status == GTY_OK) status = gty_tab_registration_create(context->process->tab_registry,
        &context->process->restore_tabs, &tab->identity);
    if (status != GTY_OK) return status;
    tab->id = request->index+1u;
    stl_allocator allocator=gty_app_retained_allocator(owner->process);
    if (t->profile.bytes.len!=0u) status=gty_owned_bytes_copy(allocator,t->profile.bytes,GTY_PROFILE_MAX_ID_BYTES,&tab->launch.id);
    if (status==GTY_OK) status=gty_owned_bytes_copy(allocator,t->command.bytes,INT_MAX,&tab->launch.command);
    if (status==GTY_OK && t->directory.bytes.len!=0u) status=gty_owned_bytes_copy(allocator,t->directory.bytes,GTY_CONFIG_MAX_PATH_BYTES,&tab->launch.directory);
    if (status==GTY_OK && t->title.bytes.len!=0u) status=gty_owned_bytes_copy(allocator,t->title.bytes,GTY_PROFILE_MAX_TITLE_BYTES,&tab->launch.title);
    if (status == GTY_OK && t->name.bytes.len!=0u)
        status=gty_owned_bytes_copy((stl_allocator){owner->process,gty_app_cpu_allocate,gty_app_cpu_deallocate},t->name.bytes,GTY_APP_MAX_TAB_NAME_BYTES,&tab->name);
    return status;
}

static gty_status gty_app_restore_pane(void *self, const gty_restore_pane *request) {
    gty_app_restore_context *context = self;
    gty_status admission = gty_app_restore_status(context); if (admission != GTY_OK) return admission;
    gty_app *app = gty_app_surface_at(context->process, request->window);
    gty_app_tab *tab = &app->tab_set.items[request->tab];
    /* Synchronous borrowed launch; the Session copies its selected directory.
     * This must not mutate/free the tab template or the immutable saved graph. */
    gty_status status = gty_app_spawn_archive(app, &tab->launch,request->saved->directory.bytes,request->rect.cols, request->rect.rows,
        request->saved->transcript.bytes, &context->process->restore_sessions,
        &context->process->startup_threads, &tab->owners[request->rect.pane]);
    return status == GTY_OK ? gty_app_restore_status(context) : status;
}

static gty_status gty_app_restore_activate(void *self, const gty_restore_window *request) {
    gty_app_restore_context *context = self;
    gty_status admission = gty_app_restore_status(context); if (admission != GTY_OK) return admission;
    gty_app *app = gty_app_surface_at(context->process, request->index);
    app->termio = gty_app_tab_termio(&app->tab_set.items[app->tab_set.model.selected]);
    gty_render_layout layout;
    gty_status status = gty_app_make_layout(&app->tab_set.items[app->tab_set.model.selected], app->cols, app->rows, &layout);
    if (status != GTY_OK) return status;
    status = gty_app_start_render(app, &layout);
    if (status != GTY_OK) return status;
    gty_app_bind_tabs(app);
    gty_app_geometry(app, &layout);
    status = gty_app_appearance_flush_dpi(app); if (status != GTY_OK) return status;
    status = gty_app_tabs_rebuild(app);
    if (status == GTY_OK) status = gty_app_title(app, true);
    if (status == GTY_OK) status = gty_app_scrollbar(app);
    return status;
}

static gty_status gty_app_restore_publish(void *self, uint32_t index) {
    gty_app_restore_context *context = self;
    gty_status admission = gty_app_restore_status(context); if (admission != GTY_OK) return admission;
    gty_app *app = gty_app_surface_at(context->process, index);
    (void)ShowWindow(app->window, app->show); (void)UpdateWindow(app->window);
    gty_status status = app->lifecycle.failure != GTY_OK ? app->lifecycle.failure : context->process->control.failure;
    if (status == GTY_OK && !SetTimer(app->window, 1u, 100u, NULL)) status = GTY_DEPENDENCY_ERROR;
    app->lifecycle.opening = false;
    if (app->lifecycle.stopping && !gty_process_stopping(&context->process->control)) gty_app_close_surface(app);
    return status;
}

static gty_status gty_app_restore_focus(void *self, uint32_t index) {
    gty_app_restore_context *context = self;
    gty_status admission = gty_app_restore_status(context); if (admission != GTY_OK) return admission;
    gty_app *app = gty_app_surface_at(context->process, index);
    if (app->lifecycle.close_phase == GTY_WINDOW_CLOSE_DONE)
        return app->lifecycle.failure != GTY_OK ? app->lifecycle.failure : context->process->control.failure;
    context->process->quick_target = app->registry_token;
    /* Windows can deny foreground activation. Preserve the existing focus
     * request policy while propagating failures from synchronous callbacks. */
    (void)SetForegroundWindow(app->window); (void)SetFocus(app->window);
    if (app->lifecycle.failure != GTY_OK) return app->lifecycle.failure;
    return context->process->control.failure;
}

CMETA_IMPLEMENTS(gty_workspace_restore_target, win32_restore_target, 0u,
    .initialize = gty_app_restore_initialize, .surface = gty_app_restore_surface,
    .tab = gty_app_restore_tab, .pane = gty_app_restore_pane, .activate = gty_app_restore_activate,
    .publish = gty_app_restore_publish, .focus = gty_app_restore_focus);

static gty_status gty_app_restore_workspace(gty_app_process *process) {
    if (gty_process_stopping(&process->control) || process->migrating || process->restoring || process->initial->window != NULL)
        return GTY_INVALID_STATE;
    for (size_t i = 1u; i < gty_app_surface_capacity(process); ++i) if (gty_app_surface_at(process, i) != NULL) return GTY_INVALID_STATE;
    gty_status valid = gty_workspace_validate(process->restore); if (valid != GTY_OK) return valid;
    if (gty_window_registry_used(process->windows) != 1u || process->initial->registry_token.slot != 0u)
        return GTY_INVALID_STATE;
    uint64_t session_count = 0u, tab_count = 0u;
    for (uint32_t w = 0u; w < process->restore->window_count; ++w) {
        if (process->restore->windows[w].tab_count > UINT64_MAX-tab_count) return GTY_CAPACITY_EXCEEDED;
        tab_count += process->restore->windows[w].tab_count;
        for (uint32_t t = 0u; t < process->restore->windows[w].tab_count; ++t)
            for (uint32_t p = 0u; p < GTY_SPLIT_MAX_PANES; ++p)
                if (process->restore->windows[w].tabs[t].panes[p].present) {
                    if (session_count == UINT64_MAX) return GTY_CAPACITY_EXCEEDED;
                    ++session_count;
                }
    }
    gty_status reserved = gty_count_budget_reserve(&process->tabs, tab_count, &process->restore_tabs);
    if (reserved != GTY_OK) return reserved;
    reserved = gty_count_budget_reserve(&process->sessions, session_count, &process->restore_sessions);
    if (reserved != GTY_OK) return reserved;
    uint64_t thread_count;
    reserved = gty_app_thread_plan(process, session_count, process->restore->window_count, &thread_count);
    if (reserved == GTY_OK) reserved = gty_count_budget_reserve(&process->threads, thread_count, &process->startup_threads);
    if (reserved != GTY_OK) return reserved;
    gty_app_restore_context context = {.process = process, .dpi = GetDpiForSystem()};
    context.memory.process = process;
    gty_status status = gty_app_inventory_create(&context.memory, process->restore->window_count, &context.storage);
    if (status != GTY_OK) return status;
    context.tokens = vec_alloc_at(context.storage, 0u);
    context.tokens[0] = process->initial->registry_token;
    if (process->restore->window_count > 1u) {
        reserved = gty_window_registry_reserve(process->windows,
            process->restore->window_count - 1u, &context.tokens[1]);
        if (reserved != GTY_OK) {
            vec_alloc_destroy(context.storage); if (context.memory.bytes != 0u) abort();
            return reserved;
        }
    }
    process->restoring = true;
    status = gty_workspace_restore(process->restore,
        gty_workspace_restore_target_bind(&context, &win32_restore_target_vtable));
    if (status == GTY_OK && (process->restore_sessions.remaining != 0u || process->restore_tabs.remaining != 0u ||
        process->startup_threads.remaining != 0u)) status = GTY_INVALID_DATA;
    process->restoring = false;
    vec_alloc_destroy(context.storage); if (context.memory.bytes != 0u) abort();
    return status; /* Component host owns all partial cleanup. */
}

static gty_app *gty_app_message_owner(gty_app_process *process,HWND window) {
    for (size_t i = 0u; i < gty_app_surface_capacity(process); ++i) {
        gty_app *app = gty_app_surface_at(process, i); if (app == NULL || app->window == NULL) continue;
        if (window == app->window || IsChild(app->window,window)) return app;
        HWND dialogs[] = {app->find_dialog,app->palette_dialog,app->rename_dialog,app->links_dialog,app->profile_dialog};
        for (size_t j = 0u; j < sizeof(dialogs)/sizeof(*dialogs); ++j) if (dialogs[j] != NULL && (window == dialogs[j] || IsChild(dialogs[j],window))) return app;
    }
    return NULL;
}
static gty_status gty_app_process_native_open(void *context) {
    gty_app_process *process = context; process->initial->lifecycle.opening = true;
    if (process->restore != NULL) {
        gty_status restored = gty_app_restore_workspace(process);
        return restored == GTY_OK ? gty_app_quick_start(process) : restored;
    }
    uint64_t thread_count;
    gty_status status = gty_app_thread_plan(process, 1u, 1u, &thread_count);
    if (status == GTY_OK) status = gty_count_budget_reserve(&process->threads, thread_count, &process->startup_threads);
    if (status == GTY_OK) status = gty_count_budget_reserve(&process->tabs, 1u, &process->restore_tabs);
    if (status == GTY_OK) status = gty_count_budget_reserve(&process->sessions, 1u, &process->restore_sessions);
    if (status == GTY_OK) status = gty_app_open_surface(process->initial, &process->services);
    process->initial->lifecycle.opening = false;
    if (process->initial->lifecycle.stopping && !gty_process_stopping(&process->control))
        gty_app_close_surface(process->initial);
    if (status == GTY_OK && !process->initial->lifecycle.stopping)
        status = gty_app_quick_start(process);
    return status;
}
static gty_status gty_app_process_open(void *context,const gty_app_services *services) {
    gty_app_process *process = context;
    gty_status status = gty_app_process_prepare(process); if (status != GTY_OK) return status;
    process->services = *services;
    return gty_process_open(&process->control, gty_app_process_bind(process), process->window_capacity);
}
static gty_process_window_state gty_app_process_inspect(void *context, size_t index) {
    gty_app *app = gty_app_surface_at((gty_app_process *)context, index);
    if (app == NULL) return GTY_PROCESS_WINDOW_ABSENT;
    if (app->lifecycle.opening) return GTY_PROCESS_WINDOW_OPENING;
    return app->window != NULL ? GTY_PROCESS_WINDOW_LIVE : GTY_PROCESS_WINDOW_RETIRED;
}
static void gty_app_process_fence(void *context, size_t index) {
    gty_window_fence(&gty_app_surface_at((gty_app_process *)context, index)->lifecycle);
}
static void gty_app_process_close_window(void *context, size_t index) {
    gty_app *app = gty_app_surface_at((gty_app_process *)context, index);
    app->lifecycle.opening = false; gty_app_close_surface(app);
}
/* Only Control outside dispatched/sent callbacks may retire the binding. */
static void gty_app_process_release(void *context, size_t index) {
    gty_app_process *process = context; gty_app *app = gty_app_surface_at(process, index);
    if (gty_window_registry_retire(process->windows, app->registry_token, app) != GTY_OK) abort();
    if (app != process->initial) {
        gty_app_release_storage(app);
        gty_app_cpu_deallocate(process,app,sizeof(*app));
    }
}
static gty_status gty_app_process_finish(void *context) {
    gty_app_process *process = context; gty_status status = GTY_OK;
    status=gty_win32_notification_close(&process->notification); if (status!=GTY_OK) return status;
    process->notification_source=process->notification_activation=(gty_session_token){0};
    status = gty_win32_hotkeys_close(&process->hotkeys); if (status != GTY_OK) return status;
    process->quick_pending = false; process->quick_target = process->quick_pending_target = (gty_window_token){0};
    if (process->window_class != 0u) {
        if (!UnregisterClassW(L"ClearTTY_Surface", process->initial->instance)) status = GTY_DEPENDENCY_ERROR;
        process->window_class = 0u;
    }
    process->services = (gty_app_services){0};
    gty_config_source_destroy(process->initial->config_source); process->initial->config_source = NULL;
    gty_tab_registry_destroy(process->tab_registry); process->tab_registry = NULL;
    gty_session_registry_destroy(process->session_registry); process->session_registry = NULL;
    if (process->windows != NULL) {
        if (gty_window_registry_cancel_pending(process->windows) != GTY_OK) abort();
        gty_window_registry_destroy(process->windows); process->windows = NULL;
    }
    if (!gty_app_runtime_drained(process)) abort();
    process->cpu_active = false;
    if (gty_gpu_budget_destroy(&process->gpu_budget) != GTY_OK) abort();
    gty_count_reservation_cancel(&process->restore_sessions);
    gty_count_budget_destroy(&process->sessions);
    gty_count_reservation_cancel(&process->restore_tabs);
    gty_count_budget_destroy(&process->tabs);
    gty_count_reservation_cancel(&process->startup_threads);
    gty_count_lease_release(&process->gui_charge);
    gty_count_budget_destroy(&process->threads);
    return status;
}
static void gty_app_process_close(void *context) {
    gty_app_process *process = context;
    if (process->window_capacity == 0u) {
        if (process->windows != NULL || process->control.phase != GTY_PROCESS_NEW) abort();
        return; /* No process resource admission/initialization occurred. */
    }
    (void)gty_process_shutdown(&process->control, gty_app_process_bind(process), process->window_capacity);
    /* A sent callback can run INSIDE a blocking GetMessage, which may resume
     * waiting after the callback. Wake it so Control can drain outside that
     * borrow. The running GUI thread already owns this message queue. */
    if (process->control.phase == GTY_PROCESS_FENCED && process->control.in_backend &&
        process->control.running && !PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0u, 0)) abort();
    if (process->control.phase != GTY_PROCESS_CLOSED &&
        !(process->control.phase == GTY_PROCESS_FENCED && process->control.in_backend)) abort();
}
/* Both live workers must end their Session borrows before either owner set can
 * change. Their leases stay charged throughout; merge never needs spare quota. */
static gty_status gty_app_merge_layout(gty_app *app, const gty_app_tab_set *tabs, gty_render_layout *out) {
    if (tabs->model.count == 0u) { *out = (gty_render_layout){0}; return GTY_OK; }
    RECT client; gty_font_metrics metrics;
    gty_status status = gty_font_get_metrics(app->font,&metrics);
    if (status != GTY_OK) return status;
    if (!GetClientRect(app->window,&client)) return GTY_DEPENDENCY_ERROR;
    uint32_t strip = gty_app_tab_height(app,tabs->model.count);
    uint32_t cols = (uint32_t)client.right/metrics.cell_width;
    uint32_t rows = (client.bottom > (LONG)strip ? (uint32_t)client.bottom-strip : 0u)/metrics.cell_height;
    if (cols == 0u) cols = 1u;
    if (rows == 0u) rows = 1u;
    if (cols > 4096u || rows > 4096u || (size_t)cols*rows > GTY_GL_MAX_GRID_CELLS) return GTY_CAPACITY_EXCEEDED;
    return gty_app_make_layout(&tabs->items[tabs->model.selected],cols,rows,out);
}

static gty_status gty_app_merge_quiesce(gty_app *app) {
    gty_status status = gty_app_cancel_tab_drag(app);
    if (status != GTY_OK) return status;
    gty_app_cancel_link(app); gty_app_cancel_divider(app);
    if ((app->selection_capture || app->mouse_capture) && GetCapture() == app->window && !ReleaseCapture()) return GTY_DEPENDENCY_ERROR;
    app->selection_capture = app->mouse_capture = false; app->mouse_motion_valid = false;
    status = gty_session_selection_end(gty_app_active_session(app));
    if (status != GTY_OK) return status;
    status = gty_app_quiesce_text(app);
    memset(app->prefix_held_keys,0,sizeof(app->prefix_held_keys));
    if (status == GTY_OK) status = gty_app_release_caret(app->window);
    if (status == GTY_OK && GetFocus() == app->window) status = gty_app_focus(app,false);
    if (status == GTY_OK && app->find_dialog != NULL && !DestroyWindow(app->find_dialog)) status = GTY_DEPENDENCY_ERROR;
    gty_session_find_reset(&app->search);
    return status;
}

static gty_status gty_app_merge_refresh(gty_app *app) {
    if (app->window == NULL) return GTY_OK;
    gty_status status = gty_app_appearance_flush_dpi(app);
    gty_render_layout layout = {0};
    if (status == GTY_OK) status = gty_app_merge_layout(app,&app->tab_set,&layout);
    if (status == GTY_OK && (layout.cols != app->render_layout.cols || layout.rows != app->render_layout.rows)) {
        RECT client;
        if (!GetClientRect(app->window,&client)) return GTY_DEPENDENCY_ERROR;
        status = gty_app_resize(app,(uint32_t)client.right,(uint32_t)client.bottom,NULL,&app->config);
        if (status == GTY_OK) status = gty_app_scrollbar(app);
    }
    return status;
}

static gty_status gty_app_merge_focus(gty_app *app) {
    if (!CreateCaret(app->window,NULL,1,1)) return GTY_DEPENDENCY_ERROR;
    gty_status status = gty_app_ime_position(app);
    return status == GTY_OK ? gty_app_focus(app,true) : status;
}

static gty_status gty_app_merge_tab(gty_app *source,uint32_t local_id,gty_app *destination,size_t before) {
    if (source == NULL || destination == NULL || source == destination || source->process != destination->process) return GTY_INVALID_ARGUMENT;
    if (!gty_app_tab_drag_ready(source) || !gty_app_tab_drag_ready(destination)) return GTY_INVALID_STATE;
    size_t index = gty_app_tab_id(source,local_id), count = destination->tab_set.model.count;
    if (index == SIZE_MAX || before > count) return GTY_INVALID_ARGUMENT;
    if (count == SIZE_MAX) return GTY_CAPACITY_EXCEEDED;
    gty_app_process *process = source->process;
    gty_app_tab_set next = {0}, adopted = {0};
    gty_render_layout source_layout, destination_layout;
    gty_status status = gty_app_tabs_clone(source,source->tab_set.model.count,&next);
    if (status == GTY_OK) status = gty_app_tabs_clone(destination,count+1u,&adopted);
    if (status != GTY_OK) goto done;
    gty_app_tab moved = next.items[index];
    uint32_t id;
    status = gty_window_tabs_append(&adopted.model,adopted.capacity,&id);
    if (status == GTY_OK) status = gty_window_tabs_reorder(&adopted.model,count,before);
    if (status == GTY_OK) status = gty_window_tabs_remove(&next.model,index);
    if (status != GTY_OK) goto done;
    memmove(next.items+index,next.items+index+1u,(source->tab_set.model.count-index-1u)*sizeof(moved));
    next.items[next.model.count] = (gty_app_tab){0};
    memmove(adopted.items+before+1u,adopted.items+before,(count-before)*sizeof(moved));
    moved.id = id; moved.title_valid = false; adopted.items[before] = moved;
    status = next.model.count == 0u ? gty_window_tabs_validate(&next.model) : gty_app_tabs_validate(source,&next);
    if (status == GTY_OK) status = gty_app_tabs_validate(destination,&adopted);
    if (status == GTY_OK) status = gty_app_merge_layout(source,&next,&source_layout);
    if (status == GTY_OK) status = gty_app_merge_layout(destination,&adopted,&destination_layout);
    if (status == GTY_OK) status = gty_render_thread_last_status(source->render_thread);
    if (status == GTY_OK) status = gty_render_thread_last_status(destination->render_thread);
    if (status != GTY_OK) goto done;
    process->migrating = true; source->tab_transfer_active = destination->tab_transfer_active = true;
    status = gty_app_merge_quiesce(source);
    if (status == GTY_OK) status = gty_app_merge_quiesce(destination);
    if (status == GTY_OK && (source->lifecycle.stopping || destination->lifecycle.stopping || gty_process_stopping(&process->control))) status = GTY_CLOSED;
    if (status == GTY_OK) status = source->lifecycle.failure != GTY_OK ? source->lifecycle.failure : destination->lifecycle.failure;
    if (status == GTY_OK) status = process->control.failure;
    bool stopping_workers = status == GTY_OK;
    if (status == GTY_OK) status = gty_render_thread_stop(source->render_thread);
    if (status == GTY_OK) status = gty_render_thread_last_status(source->render_thread);
    if (status == GTY_OK) status = gty_render_thread_stop(destination->render_thread);
    if (status == GTY_OK) status = gty_render_thread_last_status(destination->render_thread);
    if (status == GTY_OK) {
        gty_render_thread_destroy(source->render_thread); source->render_thread = NULL;
        gty_render_thread_destroy(destination->render_thread); destination->render_thread = NULL;
        const gty_app_tab_adoption adoption = {destination,&adopted};
        gty_app_publish_tabs(source,&next,&adoption);
        if (source->tab_set.model.count != 0u) gty_app_geometry(source,&source_layout);
        else source->render_layout = (gty_render_layout){0};
        gty_app_geometry(destination,&destination_layout);
        /* All owner/identity/layout facts are committed before worker startup
         * (which can dispatch native callbacks during GL context admission). */
        if (source->tab_set.model.count != 0u) status = gty_app_start_render(source,&source_layout);
        if (status == GTY_OK) status = gty_app_start_render(destination,&destination_layout);
    }
    if (status == GTY_OK && (source->lifecycle.stopping || destination->lifecycle.stopping || gty_process_stopping(&process->control))) status = GTY_CLOSED;
    if (status == GTY_OK) status = source->lifecycle.failure != GTY_OK ? source->lifecycle.failure : destination->lifecycle.failure;
    if (status == GTY_OK) status = process->control.failure;
    /* Workers are now complete (or the process is fenced). Native publication
     * remains guarded so a sent WM_CLOSE cannot free these two borrowed owners. */
    if (status == GTY_OK && source->tab_set.model.count != 0u) status = gty_app_tabs_rebuild(source);
    if (status == GTY_OK) status = gty_app_tabs_rebuild(destination);
    if (status == GTY_OK && source->tab_set.model.count != 0u) status = gty_app_set_title(source,true,source->tab_set.items[source->tab_set.model.selected].name.bytes);
    if (status == GTY_OK) status = gty_app_set_title(destination,true,destination->tab_set.items[before].name.bytes);
    if (status == GTY_OK && source->tab_set.model.count != 0u) status = gty_app_scrollbar(source);
    if (status == GTY_OK) status = gty_app_scrollbar(destination);
    for (unsigned i = 0u; i < 2u; ++i) {
        gty_app *app = i == 0u ? source : destination;
        app->wheel_remainder = 0; app->mouse_wheel_remainder[0] = app->mouse_wheel_remainder[1] = 0;
        app->mouse_motion_valid = false;
    }
    /* CLOSED is the deferred-close sentinel. A real first error reported by
     * the same native callback must still propagate through that close. */
    if (status == GTY_OK || status == GTY_CLOSED) {
        gty_status failure = source->lifecycle.failure != GTY_OK ? source->lifecycle.failure : destination->lifecycle.failure;
        if (failure == GTY_OK) failure = process->control.failure;
        if (failure != GTY_OK) status = failure;
    }
    if (status == GTY_OK && (source->lifecycle.stopping || destination->lifecycle.stopping || gty_process_stopping(&process->control))) status = GTY_CLOSED;
    bool deferred_close = status == GTY_CLOSED && (source->lifecycle.stopping || destination->lifecycle.stopping || gty_process_stopping(&process->control));
    if (status != GTY_OK && !deferred_close && stopping_workers) gty_app_input_result(source,status);
    source->tab_transfer_active = destination->tab_transfer_active = false; process->migrating = false;
    if (!gty_process_stopping(&process->control)) {
        if (source->lifecycle.stopping || ((status == GTY_OK || deferred_close) && source->tab_set.model.count == 0u)) gty_app_close_surface(source);
        if (destination->lifecycle.stopping) gty_app_close_surface(destination);
    }
    if (deferred_close) status = GTY_OK;
    if (status == GTY_OK && !gty_process_stopping(&process->control)) {
        status = gty_app_merge_refresh(destination);
        if (status == GTY_OK) status = gty_app_merge_refresh(source);
        if (status == GTY_OK && source->window != NULL && GetFocus() == source->window) status = gty_app_merge_focus(source);
        if (status == GTY_OK && destination->window != NULL) {
            (void)SetForegroundWindow(destination->window);
            if (GetFocus() == destination->window) status = gty_app_merge_focus(destination);
            else (void)SetFocus(destination->window);
        }
    }
done:
    gty_app_tabs_discard(&next); gty_app_tabs_discard(&adopted); return status;
}

static gty_status gty_app_tab_drop(gty_app *source,uint32_t local_id,POINT point,const gty_tab_drop_target *target) {
    if (!gty_app_tab_drag_ready(source)) return GTY_OK;
    size_t index = gty_app_tab_id(source,local_id);
    if (index == SIZE_MAX) return GTY_OK; /* The captured tab was retired. */
    if (target->kind == GTY_TAB_DROP_REORDER) return gty_app_reorder_tab(source,index,target->position);
    if (target->kind == GTY_TAB_DROP_MERGE) {
        gty_window_binding binding;
        if (gty_window_registry_lookup(source->process->windows,target->window,&binding) != GTY_OK || binding.owner == NULL) return GTY_OK;
        gty_app *destination = binding.owner;
        if (!gty_app_tab_drag_ready(destination)) return GTY_OK;
        return gty_app_merge_tab(source,local_id,destination,target->position);
    }
    if (target->kind == GTY_TAB_DROP_DETACH) {
        gty_status status = gty_app_select_tab(source,index);
        return status == GTY_OK ? gty_app_detach_at(source,false,&point) : status;
    }
    return GTY_OK;
}

static gty_status gty_app_detach_position(gty_app *app,POINT point,UINT old_dpi) {
    MONITORINFO monitor = {.cbSize=sizeof(monitor)}; RECT rect;
    HMONITOR selected = MonitorFromPoint(point,MONITOR_DEFAULTTONEAREST);
    if (selected == NULL || !GetMonitorInfoW(selected,&monitor) || !GetWindowRect(app->window,&rect)) return GTY_DEPENDENCY_ERROR;
    int64_t width = (int64_t)rect.right-rect.left, height = (int64_t)rect.bottom-rect.top;
    int64_t x = (int64_t)point.x-width/2, y = (int64_t)point.y-height+gty_app_tab_height(app,1u)/2;
    int64_t right = (int64_t)monitor.rcWork.right-width, bottom = (int64_t)monitor.rcWork.bottom-height;
    if (x > right) x = right;
    if (y > bottom) y = bottom;
    if (x < monitor.rcWork.left) x = monitor.rcWork.left;
    if (y < monitor.rcWork.top) y = monitor.rcWork.top;
    if (x < LONG_MIN || x > LONG_MAX || y < LONG_MIN || y > LONG_MAX) return GTY_CAPACITY_EXCEEDED;
    if (!SetWindowPos(app->window,NULL,(int)x,(int)y,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE)) return GTY_DEPENDENCY_ERROR;
    UINT dpi = GetDpiForWindow(app->window);
    if (dpi == 0u || !GetWindowRect(app->window,&rect)) return GTY_DEPENDENCY_ERROR;
    if (dpi != old_dpi) { app->appearance_dpi = dpi; app->appearance_dpi_rect = rect; }
    return GTY_OK;
}

static gty_status gty_app_detach(void *context,bool pane) {
    return gty_app_detach_at(context,pane,NULL);
}

static gty_status gty_app_detach_at(gty_app *source,bool pane,const POINT *drop) {
    gty_app_process *process = source->process;
    gty_app_tab_set next = {0}, adopted = {0};
    gty_tab_registration *extra_tab = NULL;
    size_t index = gty_app_active_tab(source);
    if (source->tab_transfer_active || source->lifecycle.stopping || gty_process_stopping(&process->control) || process->migrating || source->input.composing || source->render_thread == NULL ||
        source->palette_dialog != NULL || source->rename_dialog != NULL || source->links_dialog != NULL || source->profile_dialog != NULL || index == SIZE_MAX) return GTY_INVALID_STATE;
    if (!gty_app_has_surface_room(process)) return GTY_CAPACITY_EXCEEDED;
    gty_status status = gty_render_thread_last_status(source->render_thread); if (status != GTY_OK) return status;
    gty_app_tab moved = source->tab_set.items[index],remaining = moved; uint32_t original_id = moved.id;
    gty_termio *focused = source->termio; size_t focused_slot = gty_app_pane_slot(&moved,focused);
    if (focused_slot == SIZE_MAX) return GTY_INVALID_STATE;
    size_t owners = 0u; for (size_t i = 0u; i < GTY_SPLIT_MAX_PANES; ++i) if (moved.owners[i] != NULL) ++owners;
    bool single_pane = pane && owners > 1u,name_owned = false,launch_owned = false;
    if (single_pane && gty_count_budget_available(&process->tabs) == 0u) return GTY_CAPACITY_EXCEEDED;
    bool extra_render = single_pane || source->tab_set.model.count > 1u;
    if (extra_render && gty_count_budget_available(&process->threads) == 0u) return GTY_CAPACITY_EXCEEDED;
    uint32_t cols = source->render_layout.count != 0u ? source->render_layout.cols : source->cols;
    uint32_t rows = source->render_layout.count != 0u ? source->render_layout.rows : source->rows;
    if (single_pane) {
        status = gty_tab_topology_remove(&remaining.topology,(uint32_t)focused_slot); if (status != GTY_OK) return status;
        remaining.owners[focused_slot] = NULL; remaining.title_valid = false;
        status = gty_app_tab_init(&moved,moved.owners[focused_slot],1u); if (status != GTY_OK) return status;
        status = gty_app_launch_copy(gty_app_retained_allocator(source->process),&remaining.launch,&moved.launch); if (status != GTY_OK) return status; launch_owned = true;
        if (remaining.name.bytes.data != NULL) {
            status=gty_owned_bytes_copy((stl_allocator){source->process,gty_app_cpu_allocate,gty_app_cpu_deallocate},remaining.name.bytes,GTY_APP_MAX_TAB_NAME_BYTES,&moved.name);
            if (status!=GTY_OK) { gty_app_launch_destroy(&moved.launch); return status; }
            name_owned=true;
        }
        gty_render_pane rect = gty_app_focused_rect(source); cols = rect.cols; rows = rect.rows;
    }
    gty_app *destination = NULL;
    status=gty_app_window_reserve(process,&destination);
    if (status != GTY_OK) {
        if (name_owned) gty_owned_bytes_destroy(&moved.name); if (launch_owned) gty_app_launch_destroy(&moved.launch); return status;
    }
    destination->instance = source->instance; destination->show = SW_SHOWNORMAL;
    destination->lifecycle.opening = true; destination->services = process->services; destination->cols = cols; destination->rows = rows;
    process->migrating = true;
    if (extra_render) {
        gty_count_reservation render = {0};
        status = gty_count_budget_reserve(&process->threads, 1u, &render);
        if (status == GTY_OK) status = gty_count_reservation_take(&render, &destination->render_charge);
        gty_count_reservation_cancel(&render);
        if (status != GTY_OK) goto failure;
    }
    if (single_pane) {
        gty_count_reservation reservation = {0};
        status = gty_count_budget_reserve(&process->tabs, 1u, &reservation);
        if (status == GTY_OK) status = gty_tab_registration_create(process->tab_registry, &reservation, &extra_tab);
        gty_count_reservation_cancel(&reservation);
        if (status != GTY_OK) goto failure;
        moved.identity = extra_tab; /* Borrowed candidate until two-window commit. */
    }
    stl_allocator config_allocator = {process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
    status = gty_config_source_clone(config_allocator,source->config_source,source->config.generation,&destination->config,&destination->config_source); if (status != GTY_OK) goto failure;
    destination->config.colors = source->config.colors; destination->config.palette = source->config.palette;
    destination->system_dark = source->system_dark;
    destination->config_from_snapshot = true;
    stl_allocator retained=gty_app_retained_allocator(process);
    status=gty_owned_bytes_copy(retained,source->command.bytes,INT_MAX,&destination->command);
    if (status==GTY_OK) status=gty_owned_bytes_copy(retained,source->config_path.bytes,GTY_CONFIG_MAX_PATH_BYTES,&destination->config_path);
    if (status==GTY_OK && source->keybind_path.bytes.data!=NULL)
        status=gty_owned_bytes_copy(retained,source->keybind_path.bytes,GTY_CONFIG_MAX_PATH_BYTES,&destination->keybind_path);
    if (status!=GTY_OK) goto failure;
    destination->keybinds_explicit = source->keybinds_explicit;
    status = gty_app_setup_input(destination,&source->input.keys); if (status != GTY_OK) goto failure;
    status = gty_font_clone((stl_allocator){process, gty_app_cpu_allocate, gty_app_cpu_deallocate}, source->font,&destination->font); if (status != GTY_OK) goto failure;
    RECT placement; UINT dpi = GetDpiForWindow(source->window);
    if (!dpi || !GetWindowRect(source->window,&placement)) { status = GTY_DEPENDENCY_ERROR; goto failure; }
    if (drop != NULL) { placement.left = drop->x; placement.top = drop->y; }
    status = gty_app_prepare_surface(destination,dpi,&placement); if (status != GTY_OK) goto failure;
    if (drop != NULL) { status = gty_app_detach_position(destination,*drop,dpi); if (status != GTY_OK) goto failure; }
    /* Native creation can dispatch sent callbacks. Revalidate the source before
     * dereferencing any of the borrowed tab/session candidate data. */
    if (process->control.failure != GTY_OK) { status = process->control.failure; goto failure; }
    if (source->lifecycle.stopping || !IsWindow(source->window) || !IsWindow(destination->window) || destination->lifecycle.stopping ||
        index >= source->tab_set.model.count || source->tab_set.items[index].id != original_id || source->termio != focused) { status = GTY_INVALID_STATE; goto failure; }
    status = gty_render_thread_last_status(source->render_thread); if (status != GTY_OK) goto failure;
    status = gty_app_tabs_clone(source, source->tab_set.model.count, &next); if (status != GTY_OK) goto failure;
    status = gty_app_tabs_clone(destination, 1u, &adopted); if (status != GTY_OK) goto failure;
    if (single_pane) next.items[index] = remaining;
    else {
        status = gty_window_tabs_remove(&next.model, index); if (status != GTY_OK) goto failure;
        memmove(next.items+index,next.items+index+1u,(source->tab_set.model.count-index-1u)*sizeof(next.items[0]));
        next.items[next.model.count] = (gty_app_tab){0};
    }
    adopted.items[0] = moved;
    status = gty_window_tabs_init(&adopted.model, 1u, 0u, single_pane ? 2u : source->tab_set.model.next_id);
    if (status != GTY_OK) goto failure;
    const gty_app_tab_adoption adoption = {destination, &adopted};
    if (next.model.count != 0u) {
        bool committed = false;
        status = gty_app_activate(source, &next, &adoption, &committed);
        if (committed) { name_owned = launch_owned = false; extra_tab = NULL; }
        if (status != GTY_OK) goto failure;
        if (!committed) { status = GTY_INVALID_STATE; goto failure; }
    } else {
        if (GetFocus() == source->window) { status = gty_app_focus(source,false); if (status != GTY_OK) goto failure; }
        status = gty_render_thread_stop(source->render_thread); if (status != GTY_OK) goto failure;
        status = gty_render_thread_last_status(source->render_thread); if (status != GTY_OK) goto failure;
        gty_render_thread_destroy(source->render_thread); source->render_thread = NULL;
        destination->render_charge = source->render_charge;
        source->render_charge = (gty_count_lease){0};
        gty_app_publish_tabs(source, &next, &adoption);
        source->render_layout = (gty_render_layout){0}; name_owned = launch_owned = false;
        extra_tab = NULL;
    }
    gty_render_layout layout; status = gty_app_make_layout(&destination->tab_set.items[0],cols,rows,&layout); if (status != GTY_OK) goto failure;
    status = gty_app_start_render(destination, &layout); if (status != GTY_OK) goto failure;
    gty_app_geometry(destination,&layout); destination->title_generation = 0u;
    status = gty_app_appearance_flush_dpi(destination); if (status != GTY_OK) goto failure;
    status = gty_app_tabs_rebuild(destination); if (status != GTY_OK) goto failure;
    status = gty_app_set_title(destination,true,moved.name.bytes); if (status != GTY_OK) goto failure;
    status = gty_app_scrollbar(destination); if (status != GTY_OK) goto failure;
    if (source->tab_set.model.count != 0u) { status = gty_app_tabs_rebuild(source); if (status == GTY_OK) status = gty_app_scrollbar(source); if (status != GTY_OK) goto failure; }
    else gty_app_close_surface(source);
    (void)ShowWindow(destination->window,destination->show); (void)UpdateWindow(destination->window);
    if (!SetTimer(destination->window,1u,100u,NULL)) { status = GTY_DEPENDENCY_ERROR; goto failure; }
    (void)SetForegroundWindow(destination->window); (void)SetFocus(destination->window);
    destination->lifecycle.opening = false;
    if (destination->lifecycle.stopping && !gty_process_stopping(&process->control)) gty_app_close_surface(destination);
    gty_app_tabs_discard(&next); gty_app_tabs_discard(&adopted);
    process->migrating = false; return GTY_OK;
failure:
    gty_app_tabs_discard(&next); gty_app_tabs_discard(&adopted);
    gty_tab_registration_destroy(extra_tab);
    if (name_owned) gty_owned_bytes_destroy(&moved.name);
    if (launch_owned) gty_app_launch_destroy(&moved.launch);
    destination->lifecycle.opening = false; gty_app_close_surface(destination);
    process->migrating = false; return status;
}

static gty_status gty_app_process_next(void *context, bool *out_continue) {
    gty_app_process *process = context;
    gty_status status;
    MSG message;
    BOOL result = GetMessageW(&message, NULL, 0u, 0u);
    /* GetMessage can dispatch sent callbacks before returning queued input.
     * Their window borrows must end before Control drains a close request. */
    if (process->control.failure != GTY_OK) return process->control.failure;
    *out_continue = result != 0;
    if (result < 0) return GTY_DEPENDENCY_ERROR;
    if (gty_process_stopping(&process->control)) return GTY_OK;
    if (result == 0) return GTY_OK;
    if (message.hwnd == process->hotkeys.window && process->hotkeys.window != NULL && message.message == WM_HOTKEY) {
        (void)DispatchMessageW(&message); return process->control.failure;
    }
    gty_app *app = gty_app_message_owner(process,message.hwnd);
    if (app == NULL) { (void)TranslateMessage(&message); (void)DispatchMessageW(&message); return GTY_OK; }
    if (app->profile_dialog != NULL && (message.hwnd == app->profile_dialog ||
        IsChild(app->profile_dialog, message.hwnd)) && IsDialogMessageW(app->profile_dialog, &message))
        return GTY_OK;
    if (app->links_dialog != NULL && (message.hwnd == app->links_dialog ||
        IsChild(app->links_dialog, message.hwnd)) && IsDialogMessageW(app->links_dialog, &message))
        return GTY_OK;
    if (app->rename_dialog != NULL && (message.hwnd == app->rename_dialog ||
        IsChild(app->rename_dialog, message.hwnd)) && IsDialogMessageW(app->rename_dialog, &message))
        return GTY_OK;
    if (app->palette_dialog != NULL && (message.hwnd == app->palette_dialog ||
        IsChild(app->palette_dialog, message.hwnd)) && IsDialogMessageW(app->palette_dialog, &message))
        return GTY_OK;
    if (app->find_dialog != NULL && (message.hwnd == app->find_dialog ||
        IsChild(app->find_dialog, message.hwnd)) && IsDialogMessageW(app->find_dialog, &message))
        return GTY_OK;
    /* Match before TranslateMessage, which would otherwise enqueue WM_CHAR
     * for a consumed chord (notably ETX for Ctrl+Shift+C). */
    if (message.hwnd == app->window && gty_app_frame_menu_key(app,message.message,message.wParam,message.lParam)) {
        (void)DispatchMessageW(&message); return GTY_OK;
    }
    if (message.hwnd == app->window &&
        (message.message == WM_KEYUP || message.message == WM_SYSKEYUP)) {
        if (message.wParam < 256u)
            app->prefix_held_keys[message.wParam / 32u] &= ~(UINT32_C(1) << (message.wParam % 32u));
        if (gty_app_link_modifier_key(message.wParam)) {
            status = gty_app_link_modifier(app,message.wParam,false);
            if (status != GTY_OK) { gty_app_input_result(app,status); return GTY_OK; }
        }
        bool handled;
        status = gty_app_keyboard_key(app,message.message,message.wParam,message.lParam,&handled);
        if (status != GTY_OK) { gty_app_input_result(app,status); return GTY_OK; }
        if (handled) return GTY_OK;
    }
    if ((app->tab_drag_id != 0u || app->tab_close_id != 0u) && (message.message == WM_KEYDOWN || message.message == WM_SYSKEYDOWN)) {
        status = gty_app_cancel_tab_drag(app);
        gty_app_input_result(app, status);
        if (status != GTY_OK || message.wParam == VK_ESCAPE) return GTY_OK;
    }
    if (message.hwnd == app->window &&
        (message.message == WM_KEYDOWN || message.message == WM_SYSKEYDOWN)) {
        uint32_t mods = gty_app_modifiers(message.message, message.lParam);
        bool handled = false;
        app->selection_line_armed = false;
        if (app->link_capture) {
            if (message.wParam == VK_ESCAPE) gty_app_cancel_link(app);
            else if (gty_app_link_modifier_key(message.wParam))
                gty_app_input_result(app, gty_app_link_modifier(app, message.wParam, true));
            return GTY_OK;
        }
        if (app->divider_capture && message.wParam == VK_ESCAPE) { gty_app_cancel_divider(app); return GTY_OK; }
        if ((message.lParam & ((LPARAM)1u << 30u)) != 0 && message.wParam < 256u &&
            (app->prefix_held_keys[message.wParam / 32u] & (UINT32_C(1) << (message.wParam % 32u))) != 0u)
            return GTY_OK;
        /* A held prefix is one stroke, not its explicit double-stroke escape. */
        gty_action repeated;
        if ((message.lParam & ((LPARAM)1u << 30u)) != 0 &&
            gty_keybind_table_lookup(&app->input.keys, (uint32_t)message.wParam, mods, &repeated) &&
            (repeated == GTY_ACTION_TOGGLE_VI || (repeated == GTY_ACTION_KEY_PREFIX && !app->input.composing))) return GTY_OK;
        const bool secondary = app->input.prefix_pending;
        gty_action binding;
        if (app->input.composing && gty_keybind_table_lookup(&app->input.keys,(uint32_t)message.wParam,mods,&binding) &&
            binding == GTY_ACTION_TOGGLE_VI)
            status = gty_input_action(&app->input,binding,(vstr){0},&handled);
        else status = gty_input_key(&app->input, (uint32_t)message.wParam, mods, &handled);
        if (status != GTY_OK) { gty_app_input_result(app, status); return GTY_OK; }
        if (handled && secondary && !app->input.prefix_pending && message.wParam < 256u)
            app->prefix_held_keys[message.wParam / 32u] |= UINT32_C(1) << (message.wParam % 32u);
        if (handled) return GTY_OK;
        if (app->divider_capture) return GTY_OK;
        if (app->palette_dialog != NULL || app->rename_dialog != NULL || app->profile_dialog != NULL) {
            HWND dialog = app->profile_dialog != NULL ? app->profile_dialog :
                app->rename_dialog != NULL ? app->rename_dialog : app->palette_dialog;
            if (message.wParam == VK_ESCAPE) (void)SendMessageW(dialog, WM_CLOSE, 0u, 0);
            return GTY_OK;
        }
        gty_browse_state browse;
        status = gty_app_vi_state(app,&browse);
        if (status != GTY_OK) { gty_app_input_result(app,status); return GTY_OK; }
        if (browse.cursor.active) {
            status = gty_app_keyboard_key(app,message.message,message.wParam,message.lParam,&handled);
            if (status != GTY_OK) { gty_app_input_result(app,status); return GTY_OK; }
            if (!handled) { (void)TranslateMessage(&message); (void)DispatchMessageW(&message); }
            return GTY_OK;
        }
        if (!app->input.composing &&
            ((mods == GTY_MOD_SHIFT && (message.wParam == VK_PRIOR || message.wParam == VK_NEXT)) ||
             (mods == (GTY_MOD_CONTROL | GTY_MOD_SHIFT) &&
              (message.wParam == VK_HOME || message.wParam == VK_END)))) {
            int64_t rows = app->rows > 1u ? (int64_t)app->rows - 1 : 1;
            if (message.wParam == VK_NEXT) rows = -rows;
            else if (message.wParam == VK_HOME) rows = INT64_MAX;
            else if (message.wParam == VK_END) rows = INT64_MIN;
            gty_app_input_result(app, gty_app_scroll(app, rows));
            return GTY_OK;
        }
        if (message.wParam == VK_ESCAPE && !app->input.composing) {
            bool cleared = false;
            status = gty_session_selection_clear(gty_app_active_session(app), &cleared);
            if (status != GTY_OK) { gty_app_input_result(app, status); return GTY_OK; }
            if (cleared) {
                if (app->selection_capture && GetCapture() == app->window) (void)ReleaseCapture();
                return GTY_OK;
            }
        }
        /* Consume before translation: Shift+Tab must not also queue TAB,
         * and Alt navigation/function keys arrive as WM_SYSKEYDOWN. */
        if (gty_app_link_modifier_key(message.wParam)) {
            status = gty_app_link_modifier(app,message.wParam,true);
            if (status != GTY_OK) { gty_app_input_result(app,status); return GTY_OK; }
        }
        status = gty_app_keyboard_key(app,message.message,message.wParam,message.lParam,&handled);
        if (status != GTY_OK) { gty_app_input_result(app, status); return GTY_OK; }
        if (handled) return GTY_OK;
    }
    (void)TranslateMessage(&message);
    (void)DispatchMessageW(&message);
    return GTY_OK;
}
CMETA_IMPLEMENTS(gty_process_backend, win32_process, 0u,
    .open = gty_app_process_native_open, .inspect = gty_app_process_inspect,
    .fence = gty_app_process_fence, .close = gty_app_process_close_window,
    .release = gty_app_process_release, .finish = gty_app_process_finish,
    .next = gty_app_process_next);
static gty_process_backend gty_app_process_bind(gty_app_process *process) {
    return gty_process_backend_bind(process, &win32_process_vtable);
}
static int gty_app_run(void *context) {
    gty_app_process *process = context;
    return gty_process_run(&process->control, gty_app_process_bind(process), process->window_capacity);
}

typedef struct gty_app_bootstrap_context {
    gty_app *app;
    gty_app_process *process;
    gty_app_component_host host;
    const gty_app_services *factories;
    gty_workspace *restore_owner;
} gty_app_bootstrap_context;

static gty_status gty_app_bootstrap_prepare(void *self) {
    gty_app_bootstrap_context *context = self;
    if (!SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
        return GTY_DEPENDENCY_ERROR;
    stl_allocator language={context->process,gty_app_language_allocate,gty_app_language_deallocate};
    gty_status status=gty_font_language_open(language,&context->process->language_owner);
    if(status!=GTY_OK)return status;
    return gty_app_configure(context->app, &context->restore_owner);
}
static gty_status gty_app_bootstrap_start(void *self) {
    gty_app_bootstrap_context *context = self;
    gty_status status = gty_app_process_prepare(context->process);
    if (status != GTY_OK) return status;
    return gty_app_components_start(gty_app_retained_allocator(context->process),&context->host, context->factories, &context->process->components);
}
static void gty_app_bootstrap_release_startup(void *self) {
    gty_app_bootstrap_context *context = self;
    context->process->restore = NULL;
    gty_workspace_destroy(context->restore_owner); context->restore_owner = NULL;
}
static gty_status gty_app_bootstrap_reason(stl_allocator allocator,
    const gty_app_bootstrap_context *context,gty_status status,gty_owned_bytes *out) {
    if (!gty_allocator_valid(allocator) || context==NULL || context->app==NULL || context->process==NULL || out==NULL)
        return GTY_INVALID_ARGUMENT;
    if (!gty_owned_bytes_empty(out)) return GTY_INVALID_STATE;
    const gty_app *app=context->app; const gty_app_process *process=context->process;
    vstr configuration=app->config_path.bytes.data!=NULL?app->config_path.bytes:vstr_from_cstr("(not activated)");
    vstr fields[13];
    for (size_t i=0u;i<13u;++i) fields[i]=vstr_from_cstr("");
    fields[0]=vstr_from_cstr(gty_status_string(status));
    if (process->quick_start_failed) {
        fields[1]=vstr_from_cstr("\nGlobal quick-terminal hotkey setup failed.\nConfiguration: ");
        fields[2]=configuration;
        fields[3]=vstr_from_cstr("\nReview [quick_terminal] toggle_key/show_key/hide_key and restart.");
    } else if (process->restore_path.bytes.data!=NULL) {
        fields[1]=vstr_from_cstr("\nSession: "); fields[2]=process->restore_path.bytes;
        fields[3]=vstr_from_cstr("\nSaved configuration: "); fields[4]=configuration;
    } else {
        fields[1]=vstr_from_cstr("\nConfiguration: "); fields[2]=configuration;
        fields[3]=vstr_from_cstr("\nSet exactly one [font] file or family in this file; no font is selected automatically."
            "\nSelect startup with [app] command/default_profile or explicit CLI options.");
    }
    char native[32],line[32];
    if (process->quick_start_failed && process->hotkeys.error!=0u) {
        int written=fmt(native,sizeof(native),"{}",process->hotkeys.error);
        if (written<=0 || (size_t)written>=sizeof(native)) return GTY_INVALID_STATE;
        fields[5]=vstr_from_cstr("\nWindows hotkey error: "); fields[6]=vstr_from_buf(native,(size_t)written);
    }
    if (app->config_error.path.data!=NULL) {
        int written=fmt(line,sizeof(line),"{}",app->config_error.line);
        if (written<=0 || (size_t)written>=sizeof(line)) return GTY_INVALID_STATE;
        fields[7]=vstr_from_cstr("\nSource: "); fields[8]=app->config_error.path;
        fields[9]=vstr_from_cstr("\nLine: "); fields[10]=vstr_from_buf(line,(size_t)written);
        fields[11]=vstr_from_cstr("\nToken: "); fields[12]=app->config_error.token;
    }
    gty_status prepared=gty_win32_text_allocate(allocator,0u,fields,13u,INT_MAX,out);
    if (prepared!=GTY_OK) return prepared;
    fmt_arg_t arguments[13];
    for (size_t i=0u;i<13u;++i) arguments[i]=fmt_arg_strv(fields[i]);
    return gty_win32_text_complete(out,fmt_print((char *)out->bytes.data,out->bytes.len+1u,
        "{}{}{}{}{}{}{}{}{}{}{}{}{}",arguments,13u));
}
static gty_status gty_app_bootstrap_report(void *self, gty_status status) {
    gty_app_bootstrap_context *context=self; gty_app *app=context->app;
    stl_allocator allocator=gty_app_retained_allocator(app->process);
    gty_owned_bytes reason={0};
    gty_status prepared=gty_app_bootstrap_reason(allocator,context,status,&reason);
    if (prepared!=GTY_OK) return prepared;
    /* Both UTF8 and native UTF16 remain charged across the modal borrow. */
    gty_status reported=gty_win32_message_text(allocator,app->window,reason.bytes,
        L"ClearTTY could not start",MB_OK | MB_ICONERROR,MessageBoxW);
    gty_owned_bytes_destroy(&reason); return reported;
}

static int gty_app_bootstrap_run(void *self) {
    return gty_app_components_run(((gty_app_bootstrap_context *)self)->process->components);
}
static void gty_app_bootstrap_stop(void *self) {
    gty_app_bootstrap_context *context = self;
    if (context->process->components != NULL) {
        if (gty_app_components_stop(context->process->components) != GTY_OK) abort();
    } else if (context->process->windows != NULL) gty_app_process_close(context->process);
}
static void gty_app_bootstrap_release(void *self) {
    gty_app_bootstrap_context *context = self;
    gty_app_components_destroy(context->process->components); context->process->components = NULL;
    gty_app_release_storage(context->app);
    gty_owned_bytes_destroy(&context->process->restore_path);
    gty_owned_bytes_destroy(&context->process->checkpoint_path);
    gty_process_record_error(&context->process->control,gty_font_language_close(&context->process->language_owner));
    /* Native cleanup can fail with a still-owned handle/lock/open obligation.
     * Preserve that owner and its charge until process exit, report ordinary
     * failure through Bootstrap, rather than turning it into an abort. */
    gty_process_record_error(&context->process->control,gty_app_memory_close(context->process));
}
CMETA_IMPLEMENTS(gty_bootstrap_backend, gty_app_bootstrap, 0u,
    .prepare = gty_app_bootstrap_prepare, .start = gty_app_bootstrap_start,
    .release_startup = gty_app_bootstrap_release_startup, .report_error = gty_app_bootstrap_report,
    .run = gty_app_bootstrap_run, .stop = gty_app_bootstrap_stop, .release = gty_app_bootstrap_release);

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR command_line, int show) {
    gty_app app = {0}; gty_app_process process = {0}; gty_bootstrap bootstrap = {0};
    (void)previous; (void)command_line;
    app.process = &process; process.initial = &app;
    if (gty_app_memory_open(&process,gty_heap_allocator())!=GTY_OK) return 1;
    app.instance = instance; app.show = show;
    gty_app_bootstrap_context context = {.app = &app, .process = &process,
        .host = {&process, gty_app_process_open, gty_app_process_close, gty_app_run}};
    int exit_code;
    gty_status status = gty_bootstrap_execute(&bootstrap, &process.control,
        gty_bootstrap_backend_bind(&context, &gty_app_bootstrap_vtable), &exit_code);
    return status == GTY_OK ? exit_code : 1;
}
