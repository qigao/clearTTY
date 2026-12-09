#ifndef CLEARTTY_GL_RENDERER_H
#define CLEARTTY_GL_RENDERER_H

#include <cleartty/render_thread.h>
#include <cleartty/font.h>
#include <cleartty/gpu_budget.h>

typedef struct cleartty_gl_renderer cleartty_gl_renderer;
enum { CLEARTTY_GL_MAX_GRID_CELLS = CLEARTTY_RENDER_MAX_GRID_CELLS };

typedef struct cleartty_gl_renderer_config {
    /* Required copied CPU allocator. Context/code outlive this renderer AND
     * buffers transferred from its CPU candidate. Metadata retains its original
     * allocator; successful update moves the candidate's buffer allocator.
     * Callbacks must permit GUI construction/destruction concurrently with
     * render-worker operations when active/candidate renderers share context.
     * Native/driver and logical GPU storage remain separate domains. */
    stl_allocator allocator;
    void *native_window; /* Borrowed HWND with CS_OWNDC; outlives renderer. */
    cleartty_gpu_budget *gpu_budget; /* Required active process owner; outlives renderer. */
    uint32_t rows, cols; /* At most 4096 each, 1,048,576 cells total. */
    uint32_t cell_width, cell_height;
    uint32_t atlas_width, atlas_height;
    const uint8_t *atlas_pixels; /* Tightly packed in atlas_format; copied by create. */
    size_t atlas_length;
    /* Optional borrow. Derives cell/atlas settings and enables row shaping. */
    cleartty_font *font;
    bool show_cursor;
    /* WCAG color-pair ratio, 1..21; zero preserves the default 1 (disabled).
     * Applies before atlas coverage; CLEARTTY_CELL_NO_MIN_CONTRAST bypasses it.
     * Unattainable ratios use the black/white endpoint with greater contrast. */
    float min_contrast;
    /* Default false. Remaps R8 coverage to preserve apparent text weight in
     * linear blending. Keeps authored opacity and zero/full coverage intact;
     * this does not select a different font face or implement font.weight. */
    bool linear_correction;
    /* Default0 opaque; finite0..1 removes that fraction of DEFAULT background
     * only. Explicit/inverse/selection backgrounds, cursor, glyph and image
     * coverage retain their authored alpha. Native translucent presentation
     * requires >=8 alpha bits; enter/update refuse an insufficient format.
     * The HWND owner admits/enables native framebuffer composition separately.
     * Example: background_transparency=.25f for75% default-background opacity.
     * CPU candidates own no context; normal update/ACK borrow rules apply. */
    float background_transparency;
    /* Default false (damage-driven). True requests an idle redraw after a
     * 16 ms wait; actual presentation cadence also includes rendering/vsync.
     * Uses the existing render worker; resize retains this policy. */
    bool continuous_frames;
    /* 0 disables requested blinking; otherwise finite half-period in ms.
     * UINT32_MAX is invalid. Native app supplies the configured half-period.
     * Steady/hidden cursors request no blink deadline. */
    uint32_t cursor_blink_interval_ms;
    /* Required opaque sRGB 0xRRGGBBAA, including when initially hidden. */
    uint32_t cursor_color, cursor_text_color;
    cleartty_atlas_format atlas_format; /* Default R8; RGBA8 is premultiplied, flags/tape select color interpretation. */
} cleartty_gl_renderer_config;

/* Allocates CPU state only using config.allocator. Missing allocator is
 * INVALID_ARGUMENT, selected allocation/capacity failures propagate with no
 * published owner. GL initialization happens in thread_enter. Example:
 * config.allocator=cleartty_heap_allocator(); create(&config,&renderer). */
cleartty_status cleartty_gl_renderer_create(const cleartty_gl_renderer_config *config,
                                  cleartty_gl_renderer **out_renderer);
/* The backend resize hook retains the WGL context/programs/atlas/object names,
 * replaces only grid buffer storage and clears uploaded cell count. Same limits
 * as create; exclusively render-thread-owned. Re-upload the complete snapshot
 * and cells before drawing. Invalid input/CPU allocation failure leave it intact;
 * a GL allocation failure poisons renderer health and requires owner shutdown.
 * update accepts a CPU-only candidate created by create for the same HWND and budget. It
 * uploads new atlas/paint-tape/grid storage on this context, preserving programs/VAO/object
 * identities where present. Success moves candidate CPU buffers/config/font borrow
 * into active, leaving candidate destroyable but otherwise unusable. Destroy the
 * old font only after successful acknowledgement. Failure retains candidate CPU
 * ownership; a GPU failure poisons active health and requires owner shutdown.
 * Paint cells require a valid immutable tape header index and plane bounds.
 * Paint work is bounded to256Mi units per cell upload and frame. Each nonempty
 * text step charges the uploaded program work, including partial-prefix draws.
 * Upload returns CAPACITY_EXCEEDED; frame status reports it for excess draws.
 * Rendering errors require owner shutdown. */
cleartty_render_thread_backend cleartty_gl_renderer_backend(cleartty_gl_renderer *renderer);

/* Render-thread-only. One packed 0xRRGGBBAA value per grid cell. */
cleartty_status cleartty_gl_renderer_upload_backgrounds(cleartty_gl_renderer *renderer,
                                              const uint32_t *rgba,
                                              size_t count);
/* Render-thread-only current read-framebuffer readback; normally the offscreen
 * render target remains bound here, including after present. Lower-left origin. */
cleartty_status cleartty_gl_renderer_read_pixels(cleartty_gl_renderer *renderer,
                                       uint32_t x, uint32_t y,
                                       uint32_t width, uint32_t height,
                                       uint8_t *rgba, size_t capacity);
cleartty_status cleartty_gl_renderer_last_status(cleartty_gl_renderer *renderer);
/* Call after render-thread stop has released its context. */
cleartty_status cleartty_gl_renderer_destroy(cleartty_gl_renderer *renderer);

#endif
