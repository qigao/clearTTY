#include <cleartty/gl_renderer.h>
#include "../../common/allocation_internal.h"

#include <windows.h>
#include <glad/glad.h>
#include <glad/glad_wgl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "colr_shader.h"

/* glad 1 has global dispatch. Only initialization accesses it, under this lock. */
static SRWLOCK gty_gl_loader_lock = SRWLOCK_INIT;
enum { GTY_GL_CONTINUOUS_WAIT_MS = 16 };

#define GTY_GL_FUNCTIONS(X) \
    X(PFNGLGETERRORPROC, GetError) \
    X(PFNGLGETINTEGERVPROC, GetIntegerv) \
    X(PFNGLVIEWPORTPROC, Viewport) \
    X(PFNGLENABLEPROC, Enable) \
    X(PFNGLDISABLEPROC, Disable) \
    X(PFNGLBLENDFUNCPROC, BlendFunc) \
    X(PFNGLCREATESHADERPROC, CreateShader) \
    X(PFNGLSHADERSOURCEPROC, ShaderSource) \
    X(PFNGLCOMPILESHADERPROC, CompileShader) \
    X(PFNGLGETSHADERIVPROC, GetShaderiv) \
    X(PFNGLDELETESHADERPROC, DeleteShader) \
    X(PFNGLCREATEPROGRAMPROC, CreateProgram) \
    X(PFNGLATTACHSHADERPROC, AttachShader) \
    X(PFNGLLINKPROGRAMPROC, LinkProgram) \
    X(PFNGLGETPROGRAMIVPROC, GetProgramiv) \
    X(PFNGLDELETEPROGRAMPROC, DeleteProgram) \
    X(PFNGLUSEPROGRAMPROC, UseProgram) \
    X(PFNGLGETUNIFORMLOCATIONPROC, GetUniformLocation) \
    X(PFNGLUNIFORM1FPROC, Uniform1f) \
    X(PFNGLUNIFORM1UIPROC, Uniform1ui) \
    X(PFNGLUNIFORM2FPROC, Uniform2f) \
    X(PFNGLUNIFORM4FPROC, Uniform4f) \
    X(PFNGLGENVERTEXARRAYSPROC, GenVertexArrays) \
    X(PFNGLBINDVERTEXARRAYPROC, BindVertexArray) \
    X(PFNGLDELETEVERTEXARRAYSPROC, DeleteVertexArrays) \
    X(PFNGLGENBUFFERSPROC, GenBuffers) \
    X(PFNGLBINDBUFFERPROC, BindBuffer) \
    X(PFNGLBINDBUFFERBASEPROC, BindBufferBase) \
    X(PFNGLBUFFERDATAPROC, BufferData) \
    X(PFNGLBUFFERSUBDATAPROC, BufferSubData) \
    X(PFNGLDELETEBUFFERSPROC, DeleteBuffers) \
    X(PFNGLGENTEXTURESPROC, GenTextures) \
    X(PFNGLACTIVETEXTUREPROC, ActiveTexture) \
    X(PFNGLBINDTEXTUREPROC, BindTexture) \
    X(PFNGLTEXIMAGE2DPROC, TexImage2D) \
    X(PFNGLTEXPARAMETERIPROC, TexParameteri) \
    X(PFNGLDELETETEXTURESPROC, DeleteTextures) \
    X(PFNGLGENFRAMEBUFFERSPROC, GenFramebuffers) \
    X(PFNGLBINDFRAMEBUFFERPROC, BindFramebuffer) \
    X(PFNGLFRAMEBUFFERTEXTURE2DPROC, FramebufferTexture2D) \
    X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, CheckFramebufferStatus) \
    X(PFNGLBLITFRAMEBUFFERPROC, BlitFramebuffer) \
    X(PFNGLDELETEFRAMEBUFFERSPROC, DeleteFramebuffers) \
    X(PFNGLPIXELSTOREIPROC, PixelStorei) \
    X(PFNGLDRAWARRAYSPROC, DrawArrays) \
    X(PFNGLDRAWARRAYSINSTANCEDPROC, DrawArraysInstanced) \
    X(PFNGLREADPIXELSPROC, ReadPixels)

typedef struct gty_gl_api {
#define GTY_GL_FIELD(type, name) type name;
    GTY_GL_FUNCTIONS(GTY_GL_FIELD)
#undef GTY_GL_FIELD
} gty_gl_api;

typedef struct gty_grid_color { uint32_t background, decoration, flags, foreground; } gty_grid_color;
typedef struct gty_gl_image { gty_image_pixels *pixels; GLuint texture; uint64_t bytes; } gty_gl_image;
_Static_assert(sizeof(gty_grid_color) == 16u, "std430 uvec4 grid colors");

struct gty_gl_renderer {
    gty_gl_renderer_config config;
    stl_allocator object_allocator;
    size_t cpu_atlas_bytes, cpu_background_bytes, cpu_paint_bytes;
    size_t cpu_extra_bytes[GTY_FONT_ATLAS_MAX-1];
    gty_gpu_budget *gpu_budget;
    uint64_t gpu_bytes, cells_bytes, backgrounds_bytes, paints_bytes, frame_bytes;
    uint64_t atlas_bytes[GTY_FONT_ATLAS_MAX];
    uint8_t *atlas;
    uint8_t *extra_atlases[(GTY_FONT_ATLAS_MAX-1)];
    gty_atlas_format extra_formats[(GTY_FONT_ATLAS_MAX-1)];
    size_t atlas_count;
    GLuint extra_textures[(GTY_FONT_ATLAS_MAX-1)];
    gty_paint_instruction *paints;
    uint32_t paint_count;
    gty_grid_color *background_colors;
    HDC dc;
    HGLRC context;
    DWORD owner;
    gty_gl_api gl;
    GLuint programs[3];
    GLuint image_program;
    GLuint present_program;
    gty_gl_image images[GTY_IMAGE_MAX_DRAWS];
    gty_image_draw_list image_draws;
    GLuint vao, cells, backgrounds, paint_buffer, texture, framebuffer, frame_texture;
    size_t cell_count;
    size_t uploaded_cells;
    uint64_t uploaded_paint_work;
    GLint viewport_width, viewport_height;
    uint32_t cursor_col, cursor_row;
    bool cursor_visible;
    bool cursor_drawn;
    gty_cursor_style cursor_style;
    uint32_t cursor_span;
    ULONGLONG cursor_epoch;
    uint64_t cursor_generation;
    uint32_t background_color, cursor_color;
    bool background_override, cursor_override;
    volatile LONG status;
};

static GLuint *gty_gl_atlas_texture(gty_gl_renderer *r, size_t index) {
    return index == 0u ? &r->texture : &r->extra_textures[index-1u];
}
/* CPU buffers move as one ownership group at update ACK. Metadata never
 * moves, so its allocator is independent of the current config/buffer owner. */
static void gty_gl_cpu_release(gty_gl_renderer *r) {
    stl_allocator allocator=r->config.allocator;
    if (r->atlas!=NULL) allocator.deallocate(allocator.context,r->atlas,r->cpu_atlas_bytes);
    if (r->background_colors!=NULL) allocator.deallocate(allocator.context,r->background_colors,r->cpu_background_bytes);
    if (r->paints!=NULL) allocator.deallocate(allocator.context,r->paints,r->cpu_paint_bytes);
    for (size_t i=0u;i<GTY_FONT_ATLAS_MAX-1u;++i) {
        if (r->extra_atlases[i]!=NULL) allocator.deallocate(allocator.context,r->extra_atlases[i],r->cpu_extra_bytes[i]);
        r->extra_atlases[i]=NULL; r->cpu_extra_bytes[i]=0u;
    }
    r->atlas=NULL; r->background_colors=NULL; r->paints=NULL;
    r->cpu_atlas_bytes=r->cpu_background_bytes=r->cpu_paint_bytes=0u;
}
static gty_atlas_format gty_gl_atlas_format(const gty_gl_renderer *r, size_t index) {
    return index == 0u ? r->config.atlas_format : r->extra_formats[index-1u];
}
static void gty_gl_fail(gty_gl_renderer *r, gty_status status);
static gty_status gty_gl_check(gty_gl_renderer *r);
static void gty_gl_uncharge(gty_gl_renderer *r, uint64_t bytes) {
    if (bytes > r->gpu_bytes || gty_gpu_budget_release(r->gpu_budget,bytes) != GTY_OK) abort();
    r->gpu_bytes -= bytes;
}
static gty_status gty_gl_charge(gty_gl_renderer *r, uint64_t bytes) {
    gty_status status = gty_gpu_budget_acquire(r->gpu_budget,bytes);
    if (status != GTY_OK) { gty_gl_fail(r,status); return status; }
    r->gpu_bytes += bytes; /* Bounded by the shared uint64 limit. */
    return GTY_OK;
}
/* On GL failure retain the new reservation AND old storage until teardown. */
static gty_status gty_gl_storage_commit(gty_gl_renderer *r, uint64_t *slot, uint64_t bytes) {
    gty_status status = gty_gl_check(r);
    if (status != GTY_OK) return status;
    gty_gl_uncharge(r,*slot); *slot = bytes;
    return GTY_OK;
}
static gty_status gty_gl_buffer_storage(gty_gl_renderer *r, uint64_t *slot,
    size_t bytes, const void *data, GLenum usage) {
    gty_status status = gty_gl_charge(r,(uint64_t)bytes);
    if (status != GTY_OK) return status;
    r->gl.BufferData(GL_SHADER_STORAGE_BUFFER,(GLsizeiptr)bytes,data,usage);
    return gty_gl_storage_commit(r,slot,(uint64_t)bytes);
}
static gty_status gty_gl_texture_storage(gty_gl_renderer *r, uint64_t *slot,
    GLint internal_format, GLsizei width, GLsizei height, GLenum format, const void *data) {
    uint64_t bytes = (uint64_t)width*(uint64_t)height*(format == GL_RED ? 1u : 4u);
    gty_status status = gty_gl_charge(r,bytes);
    if (status != GTY_OK) return status;
    r->gl.TexImage2D(GL_TEXTURE_2D,0,internal_format,width,height,0,format,GL_UNSIGNED_BYTE,data);
    return gty_gl_storage_commit(r,slot,bytes);
}
static gty_status gty_gl_atlases_upload(gty_gl_renderer *r, const gty_gl_renderer *source) {
    for (size_t i = 0u; i < source->atlas_count; ++i) {
        GLuint *texture = gty_gl_atlas_texture(r,i);
        if (*texture == 0u) r->gl.GenTextures(1,texture);
        r->gl.ActiveTexture(GL_TEXTURE0+(GLenum)i);
        r->gl.BindTexture(GL_TEXTURE_2D,*texture);
        bool rgba = gty_gl_atlas_format(source,i) == GTY_ATLAS_RGBA8;
        const uint8_t *pixels = i == 0u ? source->atlas : source->extra_atlases[i-1u];
        gty_status status = gty_gl_texture_storage(r,&r->atlas_bytes[i],rgba ? GL_RGBA8 : GL_R8,
            (GLsizei)source->config.atlas_width,(GLsizei)source->config.atlas_height,
            rgba ? GL_RGBA : GL_RED,pixels);
        if (status != GTY_OK) return status;
        r->gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        r->gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        r->gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        r->gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    }
    for (size_t i = source->atlas_count; i < GTY_FONT_ATLAS_MAX; ++i) {
        GLuint *texture = gty_gl_atlas_texture(r,i);
        if (*texture != 0u) {
            r->gl.DeleteTextures(1,texture);
            if (gty_gl_check(r) != GTY_OK) return gty_gl_renderer_last_status(r);
            *texture = 0u; gty_gl_uncharge(r,r->atlas_bytes[i]); r->atlas_bytes[i] = 0u;
        }
    }
    r->gl.ActiveTexture(GL_TEXTURE0); r->gl.BindTexture(GL_TEXTURE_2D,r->texture);
    return gty_gl_check(r);
}
static uint32_t gty_gl_atlases_bind(gty_gl_renderer *r) {
    uint32_t rgba = 0u;
    for (size_t i = 0u; i < r->atlas_count; ++i) {
        r->gl.ActiveTexture(GL_TEXTURE0+(GLenum)i);
        r->gl.BindTexture(GL_TEXTURE_2D,*gty_gl_atlas_texture(r,i));
        if (gty_gl_atlas_format(r,i) == GTY_ATLAS_RGBA8) rgba |= UINT32_C(1)<<i;
    }
    r->gl.ActiveTexture(GL_TEXTURE0); return rgba;
}

static const char gty_fullscreen_vertex[] =
    "#version 430 core\n"
    "void main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);"
    "gl_Position=vec4(p*2.-1.,0.,1.);}";
static const char *const gty_background_fragment[] = {
    "#version 430 core\n"
    "uniform vec4 clear_color;out vec4 result;"
    "vec3 linearize(vec3 c){return mix(c/12.92,pow((c+.055)/1.055,vec3(2.4)),step(vec3(.04045),c));}"
    "void main(){result=vec4(linearize(clear_color.rgb)*clear_color.a,clear_color.a);}"};
static const char *const gty_grid_fragment[] = {
    "#version 430 core\n"
    "layout(std430,binding=1) readonly buffer B{uvec4 colors[];};"
    "uniform vec2 viewport_size,cell_size,grid_size,cursor_cell,cursor_shape;"
    "uniform vec4 clear_color,cursor_color;uniform float image_below_bg,decoration_only,background_stage,background_opacity;out vec4 result;"
    "vec3 linearize(vec3 c){return mix(c/12.92,pow((c+.055)/1.055,vec3(2.4)),step(vec3(.04045),c));}"
    "void main(){ivec2 g=ivec2(vec2(gl_FragCoord.x,viewport_size.y-gl_FragCoord.y)/cell_size);"
    "if(any(greaterThanEqual(g,ivec2(grid_size))))discard;"
    "uvec4 pair=colors[g.y*int(grid_size.x)+g.x];uint c=pair.x;"
    "vec4 v=vec4((c>>24)&255u,(c>>16)&255u,(c>>8)&255u,c&255u)/255.;"
    "if(background_stage>.5){if((pair.z&10u)!=0u)discard;v.a*=background_opacity;"
    "result=vec4(linearize(v.rgb)*v.a,v.a);return;}"
    "result=vec4(linearize(v.rgb)*v.a,v.a);"
    "if((image_below_bg>.5||background_opacity<1.)&&(pair.z&10u)==0u)result=vec4(0.);"
    "float local_y=mod(viewport_size.y-gl_FragCoord.y,cell_size.y);"
    "bool hit=g.y==int(cursor_cell.y)&&float(g.x)>=cursor_cell.x&&float(g.x)<cursor_cell.x+cursor_shape.y;"
    "float local_x=gl_FragCoord.x-cursor_cell.x*cell_size.x;"
    "bool cursor=hit&&(cursor_shape.x<1.5||(cursor_shape.x<2.5?local_y>=cell_size.y-2.:local_x<2.));"
    "if(decoration_only<.5){if(cursor)result=vec4(linearize(cursor_color.rgb),1.);return;}"
    "if(cursor)discard;"
    "uint variant=(pair.z>>11)&7u;float phase=gl_FragCoord.x;"
    "bool under=local_y>=cell_size.y-2.;"
    "if(variant==1u)under=local_y>=cell_size.y-1.||"
    "(local_y>=cell_size.y-4.&&local_y<cell_size.y-3.);"
    "else if(variant==2u)under=abs(local_y-(cell_size.y-2.+sin(phase*1.57079632679)))<.75;"
    "else if(variant==3u)under=under&&mod(phase,4.)<2.;"
    "else if(variant==4u)under=under&&mod(phase,8.)<5.;"
    "bool strike=(pair.z&1024u)!=0u&&local_y>=floor(cell_size.y*.5)&&local_y<floor(cell_size.y*.5)+1.;"
    "if((under&&pair.y!=0u)||strike){uint d=strike?pair.w:pair.y;"
    "vec4 u=vec4((d>>24)&255u,(d>>16)&255u,(d>>8)&255u,d&255u)/255.;"
    "if((pair.z&512u)!=0u)u.a*=.5;"
    "result=vec4(linearize(u.rgb)*u.a,u.a); }else discard;}"};
static const char gty_image_vertex[] =
    "#version 430 core\n"
    "uniform vec2 viewport_size,cell_size;uniform vec4 destination,source;out vec2 uv;"
    "void main(){vec2 p=vec2((gl_VertexID==1||gl_VertexID==2||gl_VertexID==4)?1.:0.,"
    "(gl_VertexID==2||gl_VertexID==4||gl_VertexID==5)?1.:0.);"
    "vec2 pos=(destination.xy+p*destination.zw)*cell_size;"
    "gl_Position=vec4(pos.x/viewport_size.x*2.-1.,1.-pos.y/viewport_size.y*2.,0.,1.);"
    "uv=source.xy+p*source.zw;}";
/* The attachment samples as linear-premultiplied RGB. DWM consumes encoded
 * premultiplied bytes, so encode straight color before multiplying alpha. */
static const char *const gty_present_fragment[] = {
    "#version 430 core\n"
    "layout(binding=0) uniform sampler2D source_texture;out vec4 result;"
    "vec3 encode(vec3 c){return mix(c*12.92,1.055*pow(c,vec3(1./2.4))-.055,step(vec3(.0031308),c));}"
    "void main(){vec4 p=texelFetch(source_texture,ivec2(gl_FragCoord.xy),0);"
    "vec3 c=p.a>0.?clamp(p.rgb/p.a,0.,1.):vec3(0.);result=vec4(encode(c)*p.a,p.a);}"};
static const char *const gty_image_fragment[] = {
    "#version 430 core\n"
    "layout(binding=0) uniform sampler2D image_texture;in vec2 uv;out vec4 result;"
    "uniform vec2 viewport_size,cell_size;uniform vec4 clip;"
    "void main(){vec2 p=vec2(gl_FragCoord.x,viewport_size.y-gl_FragCoord.y)/cell_size;"
    "if(any(lessThan(p,clip.xy))||any(greaterThanEqual(p,clip.xy+clip.zw)))discard;"
    "vec4 c=texture(image_texture,uv);result=vec4(c.rgb*c.a,c.a);}"};
static const char gty_text_vertex[] =
    "#version 430 core\n"
    "layout(std430,binding=0) readonly buffer C{uint data[];};"
    "layout(std430,binding=1) readonly buffer B{uvec4 colors[];};"
    "uniform vec2 viewport_size,cell_size,atlas_size,grid_size;"
    "uniform vec4 clear_color;uniform float min_contrast,linear_correction;"
    "out vec2 uv;out vec4 color;flat out uint glyph_flags;flat out uint glyph_atlas;flat out vec2 blend_luma;flat out uint text_attributes;"
    "flat out uint foreground_layers;flat out float layer_stride;flat out vec3 layer_ink;"
    "vec3 linearize(vec3 c){return mix(c/12.92,pow((c+.055)/1.055,vec3(2.4)),step(vec3(.04045),c));}"
    "float contrast(float a,float b){return (max(a,b)+.05)/(min(a,b)+.05);}"
    /* Solve in linear luminance, preserving the current light/dark polarity
     * when attainable. Mix toward white/black rather than clipping channels.
     * Authored alpha participates; antialiasing coverage does not. */
    "vec3 correct_color(vec3 fg,vec3 bg,float alpha){"
    "float yf=dot(fg,vec3(.2126,.7152,.0722)),yb=dot(bg,vec3(.2126,.7152,.0722));"
    "if(alpha<=0.||contrast(mix(yb,yf,alpha),yb)>=min_contrast)return fg;"
    "float light=(min_contrast*(yb+.05)-.05-(1.-alpha)*yb)/alpha;"
    "float dark=((yb+.05)/min_contrast-.05-(1.-alpha)*yb)/alpha;"
    "bool can_light=light<=1.,can_dark=dark>=0.;"
    "if(can_light&&(yf>=yb||!can_dark))return mix(fg,vec3(1.),clamp((light-yf)/(1.-yf),0.,1.));"
    "if(can_dark)return fg*clamp(dark/yf,0.,1.);"
    "return contrast(mix(yb,1.,alpha),yb)>contrast(mix(yb,0.,alpha),yb)?vec3(1.):vec3(0.); }"
    "void main(){uint i=uint(gl_InstanceID)*8u;"
    "vec2 p=vec2((gl_VertexID==1||gl_VertexID==2||gl_VertexID==4)?1.:0.,"
    "(gl_VertexID==2||gl_VertexID==4||gl_VertexID==5)?1.:0.);"
    "uint b=data[i+4u],g=data[i+5u],c=data[i+6u];"
    "ivec2 bearing=ivec2(int(b<<16)>>16,int(b)>>16);"
    "vec2 origin=vec2(g&65535u,g>>16)*cell_size+vec2(bearing);"
    "vec2 size=vec2(data[i+2u],data[i+3u]);"
    "uint f=data[i+7u];glyph_atlas=f&255u;glyph_flags=(f>>8)&255u;"
    "foreground_layers=f>>16;layer_stride=size.y/atlas_size.y;"
    "vec2 dest=(glyph_flags&144u)==128u?vec2((f>>16)&255u,f>>24):size;"
    "vec2 pos=origin+p*dest;"
    "gl_Position=vec4(pos.x/viewport_size.x*2.-1.,1.-pos.y/viewport_size.y*2.,0.,1.);"
    "uv=(vec2(data[i],data[i+1u])+p*size)/atlas_size;"
    "color=vec4(c&255u,(c>>8)&255u,(c>>16)&255u,c>>24)/255.;"
    "layer_ink=color.rgb;"
    "color.rgb=linearize(color.rgb);"
    "blend_luma=vec2(0.);uvec4 pair=colors[(g>>16)*uint(grid_size.x)+(g&65535u)];text_attributes=pair.z>>8;"
    "if((glyph_flags&32u)==0u&&((min_contrast>1.&&((f>>8)&64u)==0u)||linear_correction>.5)){"
    "uint packed_bg=pair.x;"
    "vec4 bg=vec4((packed_bg>>24)&255u,(packed_bg>>16)&255u,(packed_bg>>8)&255u,packed_bg&255u)/255.;"
    "vec3 effective_bg=linearize(bg.rgb)*bg.a+linearize(clear_color.rgb)*clear_color.a*(1.-bg.a);"
    "if(min_contrast>1.&&((f>>8)&64u)==0u)color.rgb=correct_color(color.rgb,effective_bg,color.a);"
    "float bg_y=dot(effective_bg,vec3(.2126,.7152,.0722));"
    "blend_luma=vec2(bg_y,mix(bg_y,dot(color.rgb,vec3(.2126,.7152,.0722)),color.a));}}";
static const char *const gty_text_fragment[] = {
    "#version 430 core\n"
    "layout(binding=0) uniform sampler2D atlas;"
    "layout(binding=1) uniform sampler2D atlas1;"
    "layout(binding=2) uniform sampler2D atlas2;"
    "layout(binding=3) uniform sampler2D atlas3;"
    "layout(binding=4) uniform sampler2D atlas4;"
    "layout(binding=5) uniform sampler2D atlas5;"
    "layout(binding=6) uniform sampler2D atlas6;"
    "layout(binding=7) uniform sampler2D atlas7;"
    "layout(binding=8) uniform sampler2D atlas8;"
    "layout(binding=9) uniform sampler2D atlas9;"
    "layout(binding=10) uniform sampler2D atlas10;"
    "uniform uint atlas_formats;flat in uint glyph_atlas;"
    "in vec2 uv;in vec4 color;flat in uint glyph_flags;flat in vec2 blend_luma;flat in uint text_attributes;"
    "flat in uint foreground_layers;flat in float layer_stride;flat in vec3 layer_ink;"
    "uniform float linear_correction;uniform vec2 viewport_size,cell_size,cursor_cell,cursor_shape;out vec4 result;"
    "uniform vec4 cursor_color,cursor_text_color;"
    "vec3 cursor_linear(vec3 c){return mix(c/12.92,pow((c+.055)/1.055,vec3(2.4)),step(vec3(.04045),c));}"
    "float encode_y(float y){return y<=.0031308?y*12.92:1.055*pow(y,1./2.4)-.055;}"
    "float decode_y(float y){return y<=.04045?y/12.92:pow((y+.055)/1.055,2.4);}"
    "vec4 sample_atlas(vec2 p){vec4 c;"
    "if(glyph_atlas==0u)c=textureLod(atlas,p,0.);"
    "else if(glyph_atlas==1u)c=textureLod(atlas1,p,0.);"
    "else if(glyph_atlas==2u)c=textureLod(atlas2,p,0.);"
    "else if(glyph_atlas==3u)c=textureLod(atlas3,p,0.);"
    "else if(glyph_atlas==4u)c=textureLod(atlas4,p,0.);"
    "else if(glyph_atlas==5u)c=textureLod(atlas5,p,0.);"
    "else if(glyph_atlas==6u)c=textureLod(atlas6,p,0.);"
    "else if(glyph_atlas==7u)c=textureLod(atlas7,p,0.);else if(glyph_atlas==8u)c=textureLod(atlas8,p,0.);else if(glyph_atlas==9u)c=textureLod(atlas9,p,0.);else c=textureLod(atlas10,p,0.);"
    "if((atlas_formats&(1u<<glyph_atlas))==0u)c.a=c.r;return c;}"
    , GTY_COLR_SHADER,
    "void glyph_main(){vec4 sample_color;"
    "if((glyph_flags&191u)==191u){result=paintgraph();return;}"
    "if((glyph_flags&176u)==176u){vec4 combined=vec4(0.);"
    "for(uint layer=0u;layer<(glyph_flags&15u)+1u;++layer){"
    "vec4 tile=sample_atlas(uv+vec2(0.,float(layer)*layer_stride));"
    "if(((foreground_layers>>layer)&1u)!=0u)tile=vec4(color.rgb*tile.a,tile.a);"
    "combined=tile+combined*(1.-tile.a);}result=combined*color.a;return;}"
    "if((glyph_flags&16u)!=0u){vec4 combined=vec4(0.);vec3 ink_bytes=round(layer_ink*255.);"
    "for(uint layer=0u;layer<(glyph_flags&15u)+1u;++layer){"
    "vec4 tile=round(sample_atlas(uv+vec2(0.,float(layer)*layer_stride))*255.);"
    "if(((foreground_layers>>layer)&1u)!=0u)tile=vec4(floor(ink_bytes*tile.a/255.),tile.a);"
    "combined=tile+floor(combined*(255.-tile.a)/255.);}sample_color=combined/255.;}"
    "else sample_color=sample_atlas(uv);"
    "if((glyph_flags&32u)!=0u){"
    "if(sample_color.a==0.){result=vec4(0.);return;}"
    "vec3 s=sample_color.rgb/sample_color.a;"
    "vec3 linear_rgb=mix(s/12.92,pow((s+.055)/1.055,vec3(2.4)),step(vec3(.04045),s));"
    "float a=sample_color.a*color.a;result=vec4(linear_rgb*a,a);return;}"
    "float coverage=sample_color.a;"
    "vec3 ink=color.rgb;vec2 pair=blend_luma;"
    "vec2 g=vec2(gl_FragCoord.x,viewport_size.y-gl_FragCoord.y)/cell_size;"
    "if(cursor_shape.x<1.5&&int(g.y)==int(cursor_cell.y)&&g.x>=cursor_cell.x&&g.x<cursor_cell.x+cursor_shape.y){"
    "ink=cursor_linear(cursor_text_color.rgb);float bg=dot(cursor_linear(cursor_color.rgb),vec3(.2126,.7152,.0722));"
    "pair=vec2(bg,mix(bg,dot(ink,vec3(.2126,.7152,.0722)),color.a));}"
    /* Match encoded-luminance interpolation between the background and the
     * full-coverage composite, then solve the required linear coverage. The
     * 1e-4 guard avoids dividing by near-equal luminances. Endpoints stay exact. */
    "float delta=pair.y-pair.x;"
    "if(linear_correction>.5&&abs(delta)>.0001&&coverage>0.&&coverage<1.){"
    "float target_y=decode_y(mix(encode_y(pair.x),encode_y(pair.y),coverage));"
    "coverage=clamp((target_y-pair.x)/delta,0.,1.);}"
    "float a=coverage*color.a;result=vec4(ink*a,a);}"
    "void main(){glyph_main();if((text_attributes&2u)!=0u)result*=.5;}"};

static void gty_gl_fail(gty_gl_renderer *r, gty_status status) {
    if (r == NULL) return;
    (void)InterlockedCompareExchange(&r->status, (LONG)status, (LONG)GTY_OK);
}

static bool gty_gl_owned(gty_gl_renderer *r) {
    return r != NULL && r->context != NULL && r->owner == GetCurrentThreadId() &&
           wglGetCurrentContext() == r->context;
}

static uint32_t gty_gl_next_frame_delay(void *context) {
    gty_gl_renderer *r = context;
    uint32_t interval;
    ULONGLONG age;
    if (!gty_gl_owned(r)) return 0u;
    interval = r->config.cursor_blink_interval_ms;
    if (!r->config.show_cursor || !r->cursor_visible || interval == 0u ||
        ((unsigned)r->cursor_style & 1u) == 0u) return UINT32_MAX;
    age = GetTickCount64() - r->cursor_epoch;
    /* A slow present can cross a boundary after begin_frame selected its phase.
     * Catch up immediately instead of skipping the newly due half-period. */
    if (r->cursor_drawn != (((age / interval) & 1u) == 0u)) return 1u;
    return interval - (uint32_t)(age % interval);
}

static gty_status gty_gl_check(gty_gl_renderer *r) {
    if (r->gl.GetError() != GL_NO_ERROR) gty_gl_fail(r, GTY_DEPENDENCY_ERROR);
    return (gty_status)InterlockedCompareExchange(&r->status, 0, 0);
}

static GLuint gty_gl_shader(gty_gl_renderer *r, GLenum type, GLsizei count, const char *const *sources) {
    GLint compiled = GL_FALSE;
    GLuint shader = r->gl.CreateShader(type);
    if (shader == 0u) return 0u;
    r->gl.ShaderSource(shader, count, sources, NULL);
    r->gl.CompileShader(shader);
    r->gl.GetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled == GL_TRUE) return shader;
    r->gl.DeleteShader(shader);
    return 0u;
}

static GLuint gty_gl_program(gty_gl_renderer *r, const char *vertex,
                              GLsizei fragment_count, const char *const *fragments) {
    GLuint vs = gty_gl_shader(r, GL_VERTEX_SHADER, 1, &vertex);
    GLuint fs = gty_gl_shader(r, GL_FRAGMENT_SHADER, fragment_count, fragments);
    GLuint program = 0u;
    GLint linked = GL_FALSE;
    if (vs != 0u && fs != 0u) {
        program = r->gl.CreateProgram();
        r->gl.AttachShader(program, vs);
        r->gl.AttachShader(program, fs);
        r->gl.LinkProgram(program);
        r->gl.GetProgramiv(program, GL_LINK_STATUS, &linked);
        if (linked != GL_TRUE) {
            r->gl.DeleteProgram(program);
            program = 0u;
        }
    }
    if (vs != 0u) r->gl.DeleteShader(vs);
    if (fs != 0u) r->gl.DeleteShader(fs);
    return program;
}

static void gty_gl_release(gty_gl_renderer *r) {
    unsigned i;
    if (r->context != NULL && wglGetCurrentContext() == r->context &&
        r->gl.DeleteProgram != NULL) {
        for (i = 0u; i < 3u; ++i)
            if (r->programs[i] != 0u) r->gl.DeleteProgram(r->programs[i]);
        if (r->image_program != 0u) r->gl.DeleteProgram(r->image_program);
        if (r->present_program != 0u) r->gl.DeleteProgram(r->present_program);
        for (i = 0u; i < GTY_IMAGE_MAX_DRAWS; ++i)
            if (r->images[i].texture != 0u) r->gl.DeleteTextures(1, &r->images[i].texture);
        for (size_t atlas = 0u; atlas < GTY_FONT_ATLAS_MAX; ++atlas) {
            GLuint *texture = gty_gl_atlas_texture(r,atlas);
            if (*texture != 0u) { r->gl.DeleteTextures(1,texture); *texture = 0u; }
        }
        if (r->frame_texture != 0u) r->gl.DeleteTextures(1, &r->frame_texture);
        if (r->framebuffer != 0u) r->gl.DeleteFramebuffers(1, &r->framebuffer);
        if (r->cells != 0u) r->gl.DeleteBuffers(1, &r->cells);
        if (r->backgrounds != 0u) r->gl.DeleteBuffers(1, &r->backgrounds);
        if (r->paint_buffer != 0u) r->gl.DeleteBuffers(1, &r->paint_buffer);
        if (r->vao != 0u) r->gl.DeleteVertexArrays(1, &r->vao);
    }
    memset(r->images, 0, sizeof(r->images));
    gty_image_draw_clear(&r->image_draws); r->image_program = 0u;
    r->present_program = 0u;
    if (r->context != NULL) {
        (void)wglMakeCurrent(NULL, NULL);
        (void)wglDeleteContext(r->context);
        r->context = NULL;
    }
    if (r->dc != NULL) {
        (void)ReleaseDC((HWND)r->config.native_window, r->dc);
        r->dc = NULL;
    }
    r->owner = 0u;
    memset(&r->gl, 0, sizeof(r->gl));
    memset(r->programs, 0, sizeof(r->programs));
    r->vao = r->cells = r->backgrounds = r->paint_buffer = r->texture = 0u;
    r->frame_texture = r->framebuffer = 0u;
    r->viewport_width = r->viewport_height = 0;
    r->uploaded_cells = 0u;
    r->uploaded_paint_work = 0u;
    if (r->gpu_bytes != 0u) gty_gl_uncharge(r,r->gpu_bytes);
    r->cells_bytes = r->backgrounds_bytes = r->paints_bytes = r->frame_bytes = 0u;
    memset(r->atlas_bytes,0,sizeof(r->atlas_bytes));
}

static gty_status gty_gl_enter(void *context) {
    gty_gl_renderer *r = (gty_gl_renderer *)context;
    PIXELFORMATDESCRIPTOR pfd = {0};
    PFNWGLCREATECONTEXTATTRIBSARBPROC create_context = NULL;
    HGLRC modern;
    GLint major = 0, minor = 0;
    gty_grid_color *empty_backgrounds = NULL;
    void *empty_storage=NULL; size_t empty_bytes=0u;
    int format;
    const int attributes[] = {
        WGL_CONTEXT_MAJOR_VERSION_ARB, 4, WGL_CONTEXT_MINOR_VERSION_ARB, 3,
        WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB, 0
    };
    if (r == NULL || r->atlas == NULL || r->background_colors == NULL ||
        r->context != NULL || wglGetCurrentContext() != NULL)
        return GTY_INVALID_STATE;
    r->owner = GetCurrentThreadId();
    InterlockedExchange(&r->status, GTY_OK);
    r->dc = GetDC((HWND)r->config.native_window);
    if (r->dc == NULL) goto failure;
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cAlphaBits = 8;
    pfd.iLayerType = PFD_MAIN_PLANE;
    format = GetPixelFormat(r->dc);
    if (format == 0) {
        format = ChoosePixelFormat(r->dc, &pfd);
        if (format == 0 || !SetPixelFormat(r->dc, format, &pfd)) goto failure;
    }
    if (r->config.background_transparency > 0.f &&
        (DescribePixelFormat(r->dc,format,sizeof(pfd),&pfd) == 0 || pfd.cAlphaBits < 8u)) goto failure;
    r->context = wglCreateContext(r->dc);
    if (r->context == NULL || !wglMakeCurrent(r->dc, r->context)) goto failure;

    AcquireSRWLockExclusive(&gty_gl_loader_lock);
    if (gladLoadWGL(r->dc) && GLAD_WGL_ARB_create_context)
        create_context = glad_wglCreateContextAttribsARB;
    ReleaseSRWLockExclusive(&gty_gl_loader_lock);
    if (create_context == NULL) goto failure;
    modern = create_context(r->dc, NULL, attributes);
    if (modern == NULL) goto failure;
    (void)wglMakeCurrent(NULL, NULL);
    (void)wglDeleteContext(r->context);
    r->context = modern;
    if (!wglMakeCurrent(r->dc, r->context)) goto failure;

    AcquireSRWLockExclusive(&gty_gl_loader_lock);
    if (gladLoadGL() && GLAD_GL_VERSION_4_3) {
#define GTY_GL_COPY(type, name) r->gl.name = glad_gl##name;
        GTY_GL_FUNCTIONS(GTY_GL_COPY)
#undef GTY_GL_COPY
    }
    ReleaseSRWLockExclusive(&gty_gl_loader_lock);
    if (r->gl.GetError == NULL) goto failure;
#define GTY_GL_REQUIRE(type, name) if (r->gl.name == NULL) goto failure;
    GTY_GL_FUNCTIONS(GTY_GL_REQUIRE)
#undef GTY_GL_REQUIRE
    r->gl.GetIntegerv(GL_MAJOR_VERSION, &major);
    r->gl.GetIntegerv(GL_MINOR_VERSION, &minor);
    if (major < 4 || (major == 4 && minor < 3)) goto failure;

    r->programs[0] = gty_gl_program(r, gty_fullscreen_vertex, (GLsizei)(sizeof(gty_background_fragment)/sizeof(*gty_background_fragment)), gty_background_fragment);
    r->programs[1] = gty_gl_program(r, gty_fullscreen_vertex, (GLsizei)(sizeof(gty_grid_fragment)/sizeof(*gty_grid_fragment)), gty_grid_fragment);
    r->programs[2] = gty_gl_program(r, gty_text_vertex, (GLsizei)(sizeof(gty_text_fragment)/sizeof(*gty_text_fragment)), gty_text_fragment);
    r->image_program = gty_gl_program(r, gty_image_vertex, (GLsizei)(sizeof(gty_image_fragment)/sizeof(*gty_image_fragment)), gty_image_fragment);
    r->present_program = gty_gl_program(r,gty_fullscreen_vertex,
        (GLsizei)(sizeof(gty_present_fragment)/sizeof(*gty_present_fragment)),gty_present_fragment);
    if (r->programs[0] == 0u || r->programs[1] == 0u || r->programs[2] == 0u || r->image_program == 0u || r->present_program == 0u)
        goto failure;
    r->gl.GenVertexArrays(1, &r->vao);
    r->gl.BindVertexArray(r->vao);
    r->gl.GenBuffers(1, &r->cells);
    r->gl.BindBuffer(GL_SHADER_STORAGE_BUFFER, r->cells);
    if (gty_gl_buffer_storage(r,&r->cells_bytes,
        r->cell_count*sizeof(gty_cell_text),NULL,GL_DYNAMIC_DRAW) != GTY_OK) goto failure;
    r->gl.GenBuffers(1, &r->backgrounds);
    r->gl.BindBuffer(GL_SHADER_STORAGE_BUFFER, r->backgrounds);
    gty_status cpu_status=gty_array_allocate(r->config.allocator,r->cell_count,sizeof(*empty_backgrounds),&empty_storage,&empty_bytes);
    if (cpu_status!=GTY_OK) { gty_gl_fail(r,cpu_status); goto failure; }
    empty_backgrounds=empty_storage;
    if (gty_gl_buffer_storage(r,&r->backgrounds_bytes,
        r->cell_count*sizeof(*empty_backgrounds),empty_backgrounds,GL_DYNAMIC_DRAW) != GTY_OK) goto failure;
    r->config.allocator.deallocate(r->config.allocator.context,empty_storage,empty_bytes);
    empty_backgrounds = NULL; empty_storage=NULL;
    r->gl.GenBuffers(1,&r->paint_buffer);
    r->gl.BindBuffer(GL_SHADER_STORAGE_BUFFER,r->paint_buffer);
    if (gty_gl_buffer_storage(r,&r->paints_bytes,r->paint_count == 0u ? sizeof(gty_paint_instruction) :
        (size_t)r->paint_count*sizeof(*r->paints),r->paints,GL_STATIC_DRAW) != GTY_OK) goto failure;
    r->gl.PixelStorei(GL_UNPACK_ALIGNMENT,1);
    if (gty_gl_atlases_upload(r,r) != GTY_OK) goto failure;
    r->gl.GenTextures(1, &r->frame_texture);
    /* It is now also sampled by the native-output pass. No mip chain exists;
     * make level0 complete rather than relying on the default mipmap filter. */
    r->gl.BindTexture(GL_TEXTURE_2D,r->frame_texture);
    r->gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    r->gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    r->gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    r->gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    r->gl.GenFramebuffers(1, &r->framebuffer);
    if (gty_gl_check(r) != GTY_OK) goto failure;
    return GTY_OK;

failure:
    if (empty_storage!=NULL) r->config.allocator.deallocate(r->config.allocator.context,empty_storage,empty_bytes);
    gty_gl_fail(r, GTY_DEPENDENCY_ERROR);
    gty_gl_release(r);
    return gty_gl_renderer_last_status(r);
}

static void gty_gl_exit(void *context) {
    gty_gl_renderer *r = (gty_gl_renderer *)context;
    if (!gty_gl_owned(r)) { gty_gl_fail(r, GTY_INVALID_STATE); return; }
    gty_gl_release(r);
}

static gty_status gty_gl_upload(void *context, const gty_cell_text *cells,
                                size_t count) {
    gty_gl_renderer *r = (gty_gl_renderer *)context;
    size_t i;
    uint64_t paint_work = UINT64_C(256)*1024u*1024u;
    if (!gty_gl_owned(r)) return GTY_INVALID_STATE;
    if (count > r->cell_count) return GTY_CAPACITY_EXCEEDED;
    if (count != 0u && cells == NULL) return GTY_INVALID_ARGUMENT;
    for (i = 0u; i < count; ++i) {
        uint32_t width = r->config.atlas_width;
        uint32_t height = r->config.atlas_height;
        if (cells[i].glyph_x > width || cells[i].glyph_w > width - cells[i].glyph_x ||
            cells[i].glyph_y > height || cells[i].glyph_h > height - cells[i].glyph_y ||
            cells[i].grid_x >= r->config.cols || cells[i].grid_y >= r->config.rows ||
            cells[i].atlas >= r->atlas_count || ((cells[i].flags & GTY_CELL_COLOR_GLYPH) != 0u &&
                gty_gl_atlas_format(r,cells[i].atlas) != GTY_ATLAS_RGBA8)) return GTY_INVALID_DATA;
        if ((cells[i].flags & GTY_CELL_LAYERED_COLOR) != 0u) {
            unsigned layers = (cells[i].flags & GTY_CELL_LAYER_COUNT_MASK) + 1u;
            unsigned foreground = cells[i].padding[0] | ((unsigned)cells[i].padding[1] << 8u);
            bool linear = (cells[i].flags & GTY_CELL_LINEAR_COLOR) == GTY_CELL_LINEAR_COLOR;
            if ((cells[i].flags & GTY_CELL_PAINT_GRAPH) == GTY_CELL_PAINT_GRAPH) {
                if (foreground >= r->paint_count) return GTY_INVALID_DATA;
                const gty_paint_instruction *header = &r->paints[foreground];
                if (header->kind != GTY_PAINT_HEADER || header->a == 0u || header->a > GTY_PAINT_MAX_OPS ||
                    header->a >= r->paint_count-foreground || header->b == 0u || header->b > GTY_PAINT_MAX_PLANES ||
                    cells[i].glyph_h > (height-cells[i].glyph_y)/header->b) return GTY_INVALID_DATA;
                uint64_t work = (uint64_t)cells[i].glyph_w*cells[i].glyph_h*header->c;
                if (work > paint_work) return GTY_CAPACITY_EXCEEDED;
                paint_work -= work; continue;
            }
            if ((cells[i].flags & GTY_CELL_COLOR_GLYPH) == 0u ||
                (linear ? (layers > 2u || (foreground != 0u && foreground != (1u << (layers-1u)))) : foreground == 0u) ||
                (foreground >> layers) != 0u ||
                cells[i].glyph_h > (height - cells[i].glyph_y) / layers) return GTY_INVALID_DATA;
        }
    }
    r->gl.BindBuffer(GL_SHADER_STORAGE_BUFFER, r->cells);
    if (count != 0u) r->gl.BufferSubData(GL_SHADER_STORAGE_BUFFER, 0,
        (GLsizeiptr)(count * sizeof(*cells)), cells);
    if (gty_gl_check(r) != GTY_OK) return gty_gl_renderer_last_status(r);
    r->uploaded_cells = count;
    r->uploaded_paint_work = UINT64_C(256)*1024u*1024u-paint_work;
    return GTY_OK;
}

static bool gty_gl_begin(void *context) {
    gty_gl_renderer *r = (gty_gl_renderer *)context;
    RECT rect;
    if (!gty_gl_owned(r)) return false;
    if (gty_gl_renderer_last_status(r) != GTY_OK) return false;
    r->cursor_drawn = r->config.show_cursor && r->cursor_visible;
    if (r->cursor_drawn && r->config.cursor_blink_interval_ms != 0u &&
        ((unsigned)r->cursor_style & 1u) != 0u)
        r->cursor_drawn = (((GetTickCount64() - r->cursor_epoch) /
            r->config.cursor_blink_interval_ms) & 1u) == 0u;
    if (!GetClientRect((HWND)r->config.native_window, &rect)) return false;
    r->gl.ActiveTexture(GL_TEXTURE0);
    if (rect.right <= 0 || rect.bottom <= 0) {
        rect.right = r->viewport_width > 0 ? r->viewport_width : 1;
        rect.bottom = r->viewport_height > 0 ? r->viewport_height : 1;
    }
    if (r->viewport_width != rect.right || r->viewport_height != rect.bottom) {
        GLint width = 0, height = 0;
        /* Target dimensions change only at the GUI/window resize boundary. */
        r->gl.GetIntegerv(GL_MAX_TEXTURE_SIZE, &width);
        height = width;
        if (rect.right > width || rect.bottom > height) {
            gty_gl_fail(r, GTY_CAPACITY_EXCEEDED); return false;
        }
        r->gl.BindTexture(GL_TEXTURE_2D, r->frame_texture);
        if (gty_gl_texture_storage(r,&r->frame_bytes,GL_SRGB8_ALPHA8,
            rect.right,rect.bottom,GL_RGBA,NULL) != GTY_OK) return false;
        r->viewport_width = rect.right;
        r->viewport_height = rect.bottom;
    }
    r->gl.BindFramebuffer(GL_FRAMEBUFFER, r->framebuffer);
    r->gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
        GL_TEXTURE_2D, r->frame_texture, 0);
    if (r->gl.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        gty_gl_fail(r, GTY_DEPENDENCY_ERROR); return false;
    }
    r->gl.Enable(GL_FRAMEBUFFER_SRGB);
    r->gl.Viewport(0, 0, rect.right, rect.bottom);
    r->gl.Disable(GL_DEPTH_TEST);
    r->gl.Disable(GL_CULL_FACE);
    r->gl.Enable(GL_BLEND);
    r->gl.BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    r->gl.BindVertexArray(r->vao);
    r->gl.BindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, r->cells);
    r->gl.BindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, r->backgrounds);
    r->gl.BindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, r->paint_buffer);
    r->gl.BindTexture(GL_TEXTURE_2D, r->texture);
    return gty_gl_check(r) == GTY_OK;
}

static void gty_gl_uniform2(gty_gl_renderer *r, GLuint program,
                             const char *name, float x, float y) {
    GLint location = r->gl.GetUniformLocation(program, name);
    if (location >= 0) r->gl.Uniform2f(location, x, y);
}

static int gty_gl_image_compare(const void *left, const void *right) {
    const gty_image_draw *a = left, *b = right;
    if (a->z != b->z) return a->z < b->z ? -1 : 1;
    return a->image_id == b->image_id ? 0 : a->image_id < b->image_id ? -1 : 1;
}
static gty_status gty_gl_images_sync(gty_gl_renderer *r, const gty_image_draw_list *list) {
    bool keep[GTY_IMAGE_MAX_DRAWS] = {false};
    gty_status status;
    if (list->count > GTY_IMAGE_MAX_DRAWS) return GTY_INVALID_DATA;
    for (size_t i = 0u; i < list->count; ++i) {
        const gty_image_draw *draw = &list->draws[i];
        if (draw->pixels == NULL || !isfinite(draw->x) || !isfinite(draw->y) ||
            !isfinite(draw->width) || !isfinite(draw->height) || draw->width <= 0.f || draw->height <= 0.f ||
            !isfinite(draw->u) || !isfinite(draw->v) || !isfinite(draw->uw) || !isfinite(draw->vh) ||
            draw->u < 0.f || draw->v < 0.f || draw->uw <= 0.f || draw->vh <= 0.f ||
            draw->u + draw->uw > 1.000001f || draw->v + draw->vh > 1.000001f ||
            !isfinite(draw->clip_x) || !isfinite(draw->clip_y) || !isfinite(draw->clip_width) ||
            !isfinite(draw->clip_height) || draw->clip_width <= 0.f || draw->clip_height <= 0.f) return GTY_INVALID_DATA;
        for (size_t j = 0u; j < GTY_IMAGE_MAX_DRAWS; ++j)
            if (r->images[j].pixels == draw->pixels) keep[j] = true;
    }
    for (size_t j = 0u; j < GTY_IMAGE_MAX_DRAWS; ++j) if (!keep[j] && r->images[j].texture != 0u) {
        r->gl.DeleteTextures(1, &r->images[j].texture);
        if (gty_gl_check(r) != GTY_OK) return gty_gl_renderer_last_status(r);
        gty_gl_uncharge(r,r->images[j].bytes); r->images[j] = (gty_gl_image){0};
    }
    for (size_t i = 0u; i < list->count; ++i) {
        size_t found = GTY_IMAGE_MAX_DRAWS, empty = GTY_IMAGE_MAX_DRAWS;
        uint32_t width, height;
        const uint8_t *pixels;
        GLint limit;
        for (size_t j = 0u; j < GTY_IMAGE_MAX_DRAWS; ++j) {
            if (r->images[j].pixels == list->draws[i].pixels) { found = j; break; }
            if (r->images[j].texture == 0u) empty = j;
        }
        if (found != GTY_IMAGE_MAX_DRAWS) continue;
        if (empty == GTY_IMAGE_MAX_DRAWS) return GTY_CAPACITY_EXCEEDED;
        pixels = gty_image_pixels_data(list->draws[i].pixels, &width, &height);
        r->gl.GetIntegerv(GL_MAX_TEXTURE_SIZE, &limit);
        if (pixels == NULL || width > (uint32_t)limit || height > (uint32_t)limit) return GTY_CAPACITY_EXCEEDED;
        r->gl.GenTextures(1, &r->images[empty].texture);
        r->gl.BindTexture(GL_TEXTURE_2D, r->images[empty].texture);
        r->gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        r->gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        r->gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        r->gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        status = gty_gl_texture_storage(r,&r->images[empty].bytes,GL_SRGB8_ALPHA8,
            (GLsizei)width,(GLsizei)height,GL_RGBA,pixels);
        if (status != GTY_OK) return status;
        r->images[empty].pixels = list->draws[i].pixels;
    }
    /* Input snapshot retains every pixel version while old renderer references
     * are released. Cache identity is the immutable payload, never an image ID. */
    gty_image_draw_clear(&r->image_draws);
    for (size_t i = 0u; i < list->count; ++i) {
        status = gty_image_draw_append(&r->image_draws, &list->draws[i]);
        if (status != GTY_OK) return status;
    }
    qsort(r->image_draws.draws, r->image_draws.count, sizeof(gty_image_draw), gty_gl_image_compare);
    return GTY_OK;
}
static void gty_gl_images_draw(gty_gl_renderer *r, unsigned layer) {
    GLuint program = r->image_program;
    r->gl.UseProgram(program); r->gl.Enable(GL_BLEND);
    gty_gl_uniform2(r, program, "viewport_size", (float)r->viewport_width, (float)r->viewport_height);
    gty_gl_uniform2(r, program, "cell_size", (float)r->config.cell_width, (float)r->config.cell_height);
    for (size_t i = 0u; i < r->image_draws.count; ++i) {
        const gty_image_draw *draw = &r->image_draws.draws[i];
        unsigned actual = draw->z < INT32_MIN / 2 ? 0u : draw->z < 0 ? 1u : 2u;
        if (actual != layer) continue;
        for (size_t j = 0u; j < GTY_IMAGE_MAX_DRAWS; ++j) if (r->images[j].pixels == draw->pixels) {
            r->gl.BindTexture(GL_TEXTURE_2D, r->images[j].texture); break;
        }
        r->gl.Uniform4f(r->gl.GetUniformLocation(program, "destination"), draw->x, draw->y, draw->width, draw->height);
        r->gl.Uniform4f(r->gl.GetUniformLocation(program, "source"), draw->u, draw->v, draw->uw, draw->vh);
        r->gl.Uniform4f(r->gl.GetUniformLocation(program, "clip"), draw->clip_x, draw->clip_y, draw->clip_width, draw->clip_height);
        r->gl.DrawArrays(GL_TRIANGLES, 0, 6);
    }
}
static void gty_gl_default_backgrounds(gty_gl_renderer *r) {
    /* Replace defaults exactly once, before images below the default background.
     * Flattened panes may resolve distinct OSC default colors. */
    GLuint grid = r->programs[1]; r->gl.UseProgram(grid); r->gl.Disable(GL_BLEND);
    gty_gl_uniform2(r,grid,"viewport_size",(float)r->viewport_width,(float)r->viewport_height);
    gty_gl_uniform2(r,grid,"cell_size",(float)r->config.cell_width,(float)r->config.cell_height);
    gty_gl_uniform2(r,grid,"grid_size",(float)r->config.cols,(float)r->config.rows);
    r->gl.Uniform1f(r->gl.GetUniformLocation(grid,"background_stage"),1.f);
    r->gl.Uniform1f(r->gl.GetUniformLocation(grid,"background_opacity"),1.f-r->config.background_transparency);
    r->gl.DrawArrays(GL_TRIANGLES,0,3);
    r->gl.Uniform1f(r->gl.GetUniformLocation(grid,"background_stage"),0.f);
}
static void gty_gl_submit(void *context, const gty_pass *pass) {
    gty_gl_renderer *r = (gty_gl_renderer *)context;
    uint32_t i;
    uint64_t paint_work = UINT64_C(256)*1024u*1024u;
    if (!gty_gl_owned(r)) { gty_gl_fail(r, GTY_INVALID_STATE); return; }
    if (pass == NULL || pass->step_count > 8u) {
        gty_gl_fail(r, GTY_INVALID_ARGUMENT); return;
    }
    /* Validate the entire pass before issuing GPU work. */
    for (i = 0u; i < pass->step_count; ++i) {
        const gty_step *step = &pass->steps[i];
        if ((unsigned)step->kind > (unsigned)GTY_STEP_CELL_TEXT || step->first != 0u ||
            (step->kind == GTY_STEP_CELL_TEXT && step->count > r->uploaded_cells) ||
            (step->kind != GTY_STEP_CELL_TEXT && step->count != 1u)) {
            gty_gl_fail(r, GTY_INVALID_DATA); return;
        }
        if (step->kind == GTY_STEP_CELL_TEXT && step->count != 0u) {
            if (r->uploaded_paint_work > paint_work) { gty_gl_fail(r,GTY_CAPACITY_EXCEEDED); return; }
            paint_work -= r->uploaded_paint_work;
        }
    }
    for (i = 0u; i < pass->step_count; ++i) {
        const gty_step *step = &pass->steps[i];
        if (step->kind == GTY_STEP_CELL_BACKGROUND && r->config.background_transparency > 0.f)
            gty_gl_default_backgrounds(r);
        if (r->image_draws.count != 0u) {
            if (step->kind == GTY_STEP_CELL_BACKGROUND) gty_gl_images_draw(r, 0u);
            if (step->kind == GTY_STEP_CELL_TEXT) gty_gl_images_draw(r, 1u);
        }
        GLuint program = r->programs[(unsigned)step->kind];
        r->gl.UseProgram(program);
        if (step->kind == GTY_STEP_BACKGROUND) {
            uint32_t c = r->background_override ?
                (r->background_color & UINT32_C(0xffffff00)) | (pass->clear_rgba & 255u) : pass->clear_rgba;
            r->gl.Disable(GL_BLEND);
            r->gl.Uniform4f(r->gl.GetUniformLocation(program, "clear_color"),
                (float)(c >> 24u) / 255.0f, (float)((c >> 16u) & 255u) / 255.0f,
                (float)((c >> 8u) & 255u) / 255.0f, (float)(c & 255u) / 255.0f*(1.f-r->config.background_transparency));
        } else {
            r->gl.Enable(GL_BLEND);
            gty_gl_uniform2(r, program, "viewport_size",
                (float)r->viewport_width, (float)r->viewport_height);
            gty_gl_uniform2(r, program, "cell_size",
                (float)r->config.cell_width, (float)r->config.cell_height);
            gty_gl_uniform2(r, program, "grid_size",
                (float)r->config.cols, (float)r->config.rows);
            gty_gl_uniform2(r, program, "atlas_size",
                (float)r->config.atlas_width, (float)r->config.atlas_height);
            gty_gl_uniform2(r, program, "cursor_cell",
                r->cursor_drawn ? (float)r->cursor_col : -1.0f,
                r->cursor_drawn ? (float)r->cursor_row : -1.0f);
            gty_gl_uniform2(r, program, "cursor_shape",
                (float)(((unsigned)r->cursor_style + 1u) / 2u), (float)r->cursor_span);
            uint32_t cursor = r->cursor_override ? r->cursor_color : r->config.cursor_color;
            r->gl.Uniform4f(r->gl.GetUniformLocation(program, "cursor_color"),
                (float)(cursor >> 24u) / 255.0f, (float)((cursor >> 16u) & 255u) / 255.0f,
                (float)((cursor >> 8u) & 255u) / 255.0f, 1.0f);
            if (step->kind == GTY_STEP_CELL_BACKGROUND) {
                r->gl.Uniform1f(r->gl.GetUniformLocation(program,"background_stage"),0.f);
                r->gl.Uniform1f(r->gl.GetUniformLocation(program,"background_opacity"),1.f-r->config.background_transparency);
                r->gl.Uniform1f(r->gl.GetUniformLocation(program, "decoration_only"),0.f);
                bool below = r->image_draws.count != 0u && r->image_draws.draws[0].z < INT32_MIN / 2;
                r->gl.Uniform1f(r->gl.GetUniformLocation(program, "image_below_bg"),
                    below ? 1.f : 0.f);
            }
        }
        if (step->kind == GTY_STEP_CELL_TEXT) {
            uint32_t cursor_text = r->config.cursor_text_color;
            r->gl.Uniform4f(r->gl.GetUniformLocation(program, "cursor_text_color"),
                (float)(cursor_text >> 24u) / 255.0f, (float)((cursor_text >> 16u) & 255u) / 255.0f,
                (float)((cursor_text >> 8u) & 255u) / 255.0f, 1.0f);
            r->gl.BindTexture(GL_TEXTURE_2D, r->texture);
            uint32_t c = r->background_override ?
                (r->background_color & UINT32_C(0xffffff00)) | (pass->clear_rgba & 255u) : pass->clear_rgba;
            r->gl.Uniform1f(r->gl.GetUniformLocation(program, "min_contrast"), r->config.min_contrast);
            r->gl.Uniform1ui(r->gl.GetUniformLocation(program,"atlas_formats"),gty_gl_atlases_bind(r));
            r->gl.Uniform1f(r->gl.GetUniformLocation(program, "linear_correction"),
                r->config.linear_correction ? 1.0f : 0.0f);
            r->gl.Uniform4f(r->gl.GetUniformLocation(program, "clear_color"),
                (float)(c >> 24u) / 255.0f, (float)((c >> 16u) & 255u) / 255.0f,
                (float)((c >> 8u) & 255u) / 255.0f, (float)(c & 255u) / 255.0f);
            r->gl.DrawArraysInstanced(GL_TRIANGLES, 0, 6, (GLsizei)step->count);
        } else r->gl.DrawArrays(GL_TRIANGLES, 0, 3);
        if (step->kind == GTY_STEP_CELL_TEXT) {
            /* Decorations belong above glyph ink (including opaque emoji),
             * below positive-z images. Keep the cursor's painted area intact. */
            program = r->programs[1]; r->gl.UseProgram(program);
            gty_gl_uniform2(r,program,"viewport_size",(float)r->viewport_width,(float)r->viewport_height);
            gty_gl_uniform2(r,program,"cell_size",(float)r->config.cell_width,(float)r->config.cell_height);
            gty_gl_uniform2(r,program,"grid_size",(float)r->config.cols,(float)r->config.rows);
            gty_gl_uniform2(r,program,"cursor_cell",r->cursor_drawn ? (float)r->cursor_col : -1.f,
                r->cursor_drawn ? (float)r->cursor_row : -1.f);
            gty_gl_uniform2(r,program,"cursor_shape",(float)(((unsigned)r->cursor_style+1u)/2u),(float)r->cursor_span);
            r->gl.Uniform1f(r->gl.GetUniformLocation(program,"decoration_only"),1.f);
            r->gl.DrawArrays(GL_TRIANGLES,0,3);
            if (r->image_draws.count != 0u) gty_gl_images_draw(r, 2u);
        }
    }
    (void)gty_gl_check(r);
}

static gty_status gty_gl_composite_present(gty_gl_renderer *r, GLuint target) {
    r->gl.Disable(GL_FRAMEBUFFER_SRGB); r->gl.Disable(GL_BLEND);
    r->gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,target);
    r->gl.UseProgram(r->present_program);
    r->gl.ActiveTexture(GL_TEXTURE0); r->gl.BindTexture(GL_TEXTURE_2D,r->frame_texture);
    r->gl.DrawArrays(GL_TRIANGLES,0,3);
    return gty_gl_check(r);
}
static void gty_gl_present(void *context) {
    gty_gl_renderer *r = (gty_gl_renderer *)context;
    if (!gty_gl_owned(r)) { gty_gl_fail(r, GTY_INVALID_STATE); return; }
    if (gty_gl_renderer_last_status(r) != GTY_OK) return;
    r->gl.BindFramebuffer(GL_READ_FRAMEBUFFER,r->framebuffer);
    if (r->config.background_transparency > 0.f) {
        if (gty_gl_composite_present(r,0u) != GTY_OK) return;
    } else {
        /* Opaque presentation copies encoded bytes without re-encoding. */
        r->gl.Disable(GL_FRAMEBUFFER_SRGB);
        r->gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,0u);
        r->gl.BlitFramebuffer(0,0,r->viewport_width,r->viewport_height,
            0,0,r->viewport_width,r->viewport_height,GL_COLOR_BUFFER_BIT,GL_NEAREST);
    }
    if (gty_gl_check(r) != GTY_OK) return;
    if (!SwapBuffers(r->dc))
        gty_gl_fail(r, GTY_IO_ERROR);
}

static gty_status gty_gl_frame_status(void *context) {
    return gty_gl_renderer_last_status((gty_gl_renderer *)context);
}



gty_status gty_gl_renderer_create(const gty_gl_renderer_config *config,
                                  gty_gl_renderer **out_renderer) {
    gty_gl_renderer *r;
    gty_gl_renderer_config effective;
    size_t atlas_length;
    const gty_paint_instruction *paints = NULL; uint32_t paint_count = 0u;
    if (config == NULL || config->gpu_budget == NULL || !gty_allocator_valid(config->allocator)) return GTY_INVALID_ARGUMENT;
    uint64_t used;
    gty_status budget_status = gty_gpu_budget_usage(config->gpu_budget,&used);
    if (budget_status != GTY_OK) return budget_status;
    effective = *config;
    if ((effective.cursor_color & 255u) != 255u || (effective.cursor_text_color & 255u) != 255u)
        return GTY_INVALID_ARGUMENT;
    if (effective.cursor_blink_interval_ms == UINT32_MAX) return GTY_INVALID_ARGUMENT;
    if (effective.min_contrast == 0.0f) effective.min_contrast = 1.0f;
    if (!(effective.min_contrast >= 1.0f && effective.min_contrast <= 21.0f))
        return GTY_INVALID_ARGUMENT;
    if (!(effective.background_transparency >= 0.f && effective.background_transparency <= 1.f))
        return GTY_INVALID_ARGUMENT;
    if (config->font != NULL) {
        gty_font_metrics metrics;
        gty_font_atlas atlas;
        gty_status status = gty_font_get_metrics(config->font, &metrics);
        if (status != GTY_OK) return status;
        status = gty_font_get_atlas(config->font, &atlas);
        if (status != GTY_OK) return status;
        status = gty_font_get_paints(config->font,&paints,&paint_count);
        if (status != GTY_OK) return status;
        effective.cell_width = metrics.cell_width;
        effective.cell_height = metrics.cell_height;
        effective.atlas_width = atlas.width;
        effective.atlas_height = atlas.height;
        effective.atlas_pixels = atlas.pixels;
        effective.atlas_length = atlas.length;
        effective.atlas_format = atlas.format;
    }
    config = &effective;
    if (config == NULL || out_renderer == NULL ||
        (config->atlas_format != GTY_ATLAS_R8 && config->atlas_format != GTY_ATLAS_RGBA8) ||
        !IsWindow((HWND)config->native_window) ||
        (GetClassLongPtrW((HWND)config->native_window, GCL_STYLE) & CS_OWNDC) == 0 ||
        config->rows == 0u || config->cols == 0u ||
        config->rows > 4096u || config->cols > 4096u ||
        config->cell_width == 0u || config->cell_width > 4096u ||
        config->cell_height == 0u || config->cell_height > 4096u ||
        config->atlas_width == 0u || config->atlas_width > 4096u ||
        config->atlas_height == 0u || config->atlas_height > 4096u ||
        config->atlas_pixels == NULL) return GTY_INVALID_ARGUMENT;
    *out_renderer = NULL;
    if ((size_t)config->rows * config->cols > GTY_GL_MAX_GRID_CELLS)
        return GTY_CAPACITY_EXCEEDED;
    atlas_length = (size_t)config->atlas_width * config->atlas_height *
        (config->atlas_format == GTY_ATLAS_RGBA8 ? 4u : 1u);
    if (atlas_length != config->atlas_length) return GTY_INVALID_ARGUMENT;
    if (config->atlas_format == GTY_ATLAS_RGBA8) {
        for (size_t offset = 0u; offset < atlas_length; offset += 4u)
            if (config->atlas_pixels[offset] > config->atlas_pixels[offset + 3u] ||
                config->atlas_pixels[offset + 1u] > config->atlas_pixels[offset + 3u] ||
                config->atlas_pixels[offset + 2u] > config->atlas_pixels[offset + 3u]) return GTY_INVALID_DATA;
    }
    void *storage=NULL; size_t bytes=0u;
    gty_status allocation_status=gty_array_allocate(config->allocator,1u,sizeof(*r),&storage,&bytes);
    if (allocation_status!=GTY_OK) return allocation_status;
    r=storage; r->object_allocator=config->allocator;
    r->config = *config;
    r->gpu_budget = config->gpu_budget;
    r->cursor_style = GTY_CURSOR_STEADY_UNDERLINE;
    r->cursor_span = 1u;
    r->cursor_epoch = GetTickCount64();
    r->cell_count = (size_t)config->rows * config->cols;
    storage=NULL;
    allocation_status=gty_array_allocate(config->allocator,atlas_length,1u,&storage,&r->cpu_atlas_bytes);
    r->atlas=storage;
    if (allocation_status!=GTY_OK) { (void)gty_gl_renderer_destroy(r); return allocation_status; }
    storage=NULL;
    allocation_status=gty_array_allocate(config->allocator,r->cell_count,sizeof(*r->background_colors),&storage,&r->cpu_background_bytes);
    r->background_colors=storage;
    if (allocation_status!=GTY_OK) { (void)gty_gl_renderer_destroy(r); return allocation_status; }
    memcpy(r->atlas, config->atlas_pixels, atlas_length);
    if (paint_count != 0u) {
        storage=NULL;
        allocation_status=gty_array_allocate(config->allocator,paint_count,sizeof(*r->paints),&storage,&r->cpu_paint_bytes);
        r->paints=storage;
        if (allocation_status!=GTY_OK) { (void)gty_gl_renderer_destroy(r); return allocation_status; }
        memcpy(r->paints,paints,(size_t)paint_count*sizeof(*r->paints)); r->paint_count = paint_count;
    }

    r->atlas_count = 1u;
    if (config->font != NULL) {
        size_t count; gty_status status = gty_font_get_atlas_count(config->font,&count);
        if (status != GTY_OK) { (void)gty_gl_renderer_destroy(r); return status; }
        for (size_t i = 1u; i < count; ++i) {
            gty_font_atlas atlas; status = gty_font_get_atlas_at(config->font,i,&atlas);
            if (status != GTY_OK) { (void)gty_gl_renderer_destroy(r); return status; }
            if (atlas.width != config->atlas_width || atlas.height != config->atlas_height ||
                (atlas.format != GTY_ATLAS_R8 && atlas.format != GTY_ATLAS_RGBA8)) {
                (void)gty_gl_renderer_destroy(r); return GTY_INVALID_DATA;
            }
            storage=NULL;
            allocation_status=gty_array_allocate(config->allocator,atlas.length,1u,&storage,&r->cpu_extra_bytes[i-1u]);
            r->extra_atlases[i-1u]=storage;
            if (allocation_status!=GTY_OK) { (void)gty_gl_renderer_destroy(r); return allocation_status; }
            memcpy(r->extra_atlases[i-1u],atlas.pixels,atlas.length);
            r->extra_formats[i-1u] = atlas.format; ++r->atlas_count;
        }
    }
    r->config.atlas_pixels = r->atlas;
    *out_renderer = r;
    return GTY_OK;
}

static gty_status gty_gl_build_row(void *context, const gty_render_state *state,
                                   uint32_t row, gty_cell_text *cells,
                                   size_t capacity, size_t *out_count) {
    gty_gl_renderer *r = (gty_gl_renderer *)context;
    if (!gty_gl_owned(r)) return GTY_INVALID_STATE;
    return gty_font_build_row(r->config.font, state, row, cells, capacity, out_count);
}

static gty_status gty_gl_upload_grid(gty_gl_renderer *r) {
    r->gl.BindBuffer(GL_SHADER_STORAGE_BUFFER, r->backgrounds);
    r->gl.BufferSubData(GL_SHADER_STORAGE_BUFFER, 0,
        (GLsizeiptr)(r->cell_count * sizeof(*r->background_colors)), r->background_colors);
    return gty_gl_check(r);
}

static gty_status gty_gl_snapshot(void *context, const gty_render_state *state) {
    gty_gl_renderer *r = (gty_gl_renderer *)context;
    size_t index;
    if (!gty_gl_owned(r)) return GTY_INVALID_STATE;
    if (state == NULL || state->rows != r->config.rows || state->cols != r->config.cols)
        return GTY_INVALID_ARGUMENT;
    if (state->cursor_row >= state->rows || state->cursor_style < GTY_CURSOR_BLINK_BLOCK ||
        state->cursor_style > GTY_CURSOR_STEADY_BAR) return GTY_INVALID_DATA;
    if ((state->background_override && (state->background_color & 255u) != 255u) ||
        (state->cursor_override && (state->cursor_color & 255u) != 255u)) return GTY_INVALID_DATA;
    if (r->cursor_row != state->cursor_row || r->cursor_col != state->cursor_col ||
        r->cursor_visible != state->cursor_visible || r->cursor_style != state->cursor_style ||
        r->cursor_generation != state->source_generation) r->cursor_epoch = GetTickCount64();
    r->cursor_row = state->cursor_row;
    r->cursor_col = state->cursor_col < state->cols ? state->cursor_col : state->cols - 1u;
    r->cursor_visible = state->cursor_visible;
    r->cursor_style = state->cursor_style;
    r->cursor_generation = state->source_generation;
    r->background_color = state->background_color;
    r->cursor_color = state->cursor_color;
    r->background_override = state->background_override;
    r->cursor_override = state->cursor_override;
    if (gty_cell_is_continuation(&state->cells[(size_t)r->cursor_row * state->cols + r->cursor_col]) &&
        r->cursor_col != 0u) --r->cursor_col;
    r->cursor_span = state->cells[(size_t)r->cursor_row * state->cols + r->cursor_col].width == 2u &&
        r->cursor_col + 1u < state->cols ? 2u : 1u;
    for (index = 0u; index < r->cell_count; ++index) {
        const gty_cell *cell = &state->cells[index];
        if ((cell->flags & ~GTY_CELL_CONTINUATION) != 0u) return GTY_INVALID_DATA;
        const gty_cell *text_cell = cell;
        if (gty_cell_is_continuation(cell)) {
            if (index % state->cols == 0u || state->cells[index-1u].width != 2u ||
                gty_cell_is_continuation(&state->cells[index-1u])) return GTY_INVALID_DATA;
            text_cell = &state->cells[index-1u];
        }
        gty_grapheme_metadata metadata;
        gty_status status = gty_grapheme_get_metadata(state->graphemes, &text_cell->codepoint, &metadata);
        if (status != GTY_OK) return status;
        r->background_colors[index].background = (cell->attrs & GTY_ATTR_INVERSE) != 0u ?
            cell->foreground : cell->background;
        r->background_colors[index].decoration = (cell->attrs & GTY_ATTR_UNDERLINE) != 0u ?
            ((cell->attrs & GTY_ATTR_INVERSE) != 0u ? cell->background : cell->foreground) : 0u;
        if ((cell->attrs & GTY_ATTR_UNDERLINE) != 0u) {
            if (metadata.underline_color != 0u) r->background_colors[index].decoration = metadata.underline_color;
        }
        r->background_colors[index].flags = (cell->attrs & (GTY_ATTR_BACKGROUND_SET | GTY_ATTR_INVERSE)) | (metadata.attributes << 8u);
        r->background_colors[index].foreground = (cell->attrs & GTY_ATTR_INVERSE) != 0u ? cell->background : cell->foreground;
    }
    {
        gty_status status = gty_gl_images_sync(r, &state->images);
        if (status != GTY_OK) return status;
    }
    return gty_gl_upload_grid(r);
}

static gty_status gty_gl_grid_storage(gty_gl_renderer *r, size_t count, const gty_grid_color *backgrounds) {
    r->gl.BindBuffer(GL_SHADER_STORAGE_BUFFER, r->cells);
    gty_status status = gty_gl_buffer_storage(r,&r->cells_bytes,count*sizeof(gty_cell_text),NULL,GL_DYNAMIC_DRAW);
    if (status != GTY_OK) return status;
    r->gl.BindBuffer(GL_SHADER_STORAGE_BUFFER, r->backgrounds);
    return gty_gl_buffer_storage(r,&r->backgrounds_bytes,count*sizeof(*backgrounds),backgrounds,GL_DYNAMIC_DRAW);
}

static gty_status gty_gl_resize(void *context, uint32_t cols, uint32_t rows) {
    gty_gl_renderer *r = context;
    size_t count;
    gty_grid_color *backgrounds;
    gty_status status;
    if (!gty_gl_owned(r)) return GTY_INVALID_STATE;
    status = gty_gl_renderer_last_status(r);
    if (status != GTY_OK) return status;
    if (cols == 0u || rows == 0u || cols > 4096u || rows > 4096u) return GTY_INVALID_ARGUMENT;
    count = (size_t)cols * rows;
    if (count > GTY_GL_MAX_GRID_CELLS) return GTY_CAPACITY_EXCEEDED;
    if (cols == r->config.cols && rows == r->config.rows) return GTY_OK;
    void *storage=NULL; size_t bytes=0u;
    status=gty_array_allocate(r->config.allocator,count,sizeof(*backgrounds),&storage,&bytes);
    if (status!=GTY_OK) return status;
    backgrounds=storage;
    /* Preserve object identity and immutable atlas/program state. GPU allocation
     * failure is terminal; never render against partially resized storage. */
    status = gty_gl_grid_storage(r, count, backgrounds);
    if (status != GTY_OK) { r->config.allocator.deallocate(r->config.allocator.context,storage,bytes); return status; }
    r->config.allocator.deallocate(r->config.allocator.context,r->background_colors,r->cpu_background_bytes);
    r->background_colors = backgrounds;
    r->cpu_background_bytes=bytes;
    r->config.cols = cols;
    r->config.rows = rows;
    r->cell_count = count;
    r->uploaded_cells = 0u;
    r->uploaded_paint_work = 0u;
    return GTY_OK;
}

static gty_status gty_gl_update(void *context, void *prepared, uint32_t cols, uint32_t rows) {
    gty_gl_renderer *r = context, *candidate = prepared;
    gty_status status;
    if (!gty_gl_owned(r)) return GTY_INVALID_STATE;
    if (candidate == NULL || candidate == r || candidate->config.native_window != r->config.native_window ||
        candidate->config.cols != cols || candidate->config.rows != rows ||
        candidate->gpu_budget != r->gpu_budget) return GTY_INVALID_ARGUMENT;
    if (candidate->context != NULL || candidate->owner != 0u || candidate->atlas == NULL ||
        candidate->background_colors == NULL || gty_gl_renderer_last_status(candidate) != GTY_OK)
        return GTY_INVALID_STATE;
    status = gty_gl_renderer_last_status(r);
    if (status != GTY_OK) return status;
    /* CPU candidates are bounded/validated by create. All uploads run between
     * frames on the retained owner; failure forbids drawing the partial result. */
    if (candidate->config.background_transparency > 0.f) {
        PIXELFORMATDESCRIPTOR format;
        int pixel_format = GetPixelFormat(r->dc);
        if (pixel_format == 0 || DescribePixelFormat(r->dc,pixel_format,sizeof(format),&format) == 0 || format.cAlphaBits < 8u)
            return GTY_DEPENDENCY_ERROR;
    }
    r->gl.BindBuffer(GL_PIXEL_UNPACK_BUFFER, 0u);
    r->gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    r->gl.ActiveTexture(GL_TEXTURE0);
    status = gty_gl_atlases_upload(r,candidate);
    if (status != GTY_OK) return status;
    r->gl.BindBuffer(GL_SHADER_STORAGE_BUFFER,r->paint_buffer);
    status = gty_gl_buffer_storage(r,&r->paints_bytes,candidate->paint_count == 0u ? sizeof(gty_paint_instruction) :
        (size_t)candidate->paint_count*sizeof(*candidate->paints),candidate->paints,GL_STATIC_DRAW);
    if (status != GTY_OK) return status;
    r->gl.ActiveTexture(GL_TEXTURE0);
    status = gty_gl_check(r);
    if (status == GTY_OK && candidate->cell_count != r->cell_count)
        status = gty_gl_grid_storage(r, candidate->cell_count, candidate->background_colors);
    if (status != GTY_OK) return status;
    /* Commit moves owned CPU buffers and the font borrow only after GPU success.
     * The caller keeps both fonts alive through acknowledgement. */
    gty_gl_cpu_release(r);
    for (size_t i = 0u; i < (GTY_FONT_ATLAS_MAX-1); ++i) {
        r->extra_atlases[i] = candidate->extra_atlases[i];
        r->cpu_extra_bytes[i]=candidate->cpu_extra_bytes[i]; candidate->cpu_extra_bytes[i]=0u;
        r->extra_formats[i] = candidate->extra_formats[i]; candidate->extra_atlases[i] = NULL;
    }
    r->atlas_count = candidate->atlas_count; candidate->atlas_count = 0u;
    r->config = candidate->config;
    r->cpu_atlas_bytes=candidate->cpu_atlas_bytes; candidate->cpu_atlas_bytes=0u;
    r->cpu_background_bytes=candidate->cpu_background_bytes; candidate->cpu_background_bytes=0u;
    r->cpu_paint_bytes=candidate->cpu_paint_bytes; candidate->cpu_paint_bytes=0u;
    r->atlas = candidate->atlas;
    r->background_colors = candidate->background_colors;
    r->paints = candidate->paints; r->paint_count = candidate->paint_count;
    r->cell_count = candidate->cell_count;
    r->uploaded_cells = 0u;
    r->uploaded_paint_work = 0u;
    candidate->atlas = NULL;
    candidate->background_colors = NULL;
    candidate->paints = NULL; candidate->paint_count = 0u;
    candidate->config = (gty_gl_renderer_config){0};
    candidate->cell_count = 0u;
    return GTY_OK;
}

gty_render_thread_backend gty_gl_renderer_backend(gty_gl_renderer *renderer) {
    gty_render_thread_backend result = {0};
    result.frame = (gty_render_backend){renderer, gty_gl_begin, gty_gl_submit, gty_gl_present};
    result.upload_cells = gty_gl_upload;
    result.thread_enter = gty_gl_enter;
    result.thread_exit = gty_gl_exit;
    result.frame_status = gty_gl_frame_status;
    if (renderer != NULL && renderer->config.font != NULL)
        result.build_row = gty_gl_build_row;
    result.upload_snapshot = gty_gl_snapshot;
    result.resize = gty_gl_resize;
    result.update = gty_gl_update;
    result.next_frame_delay = gty_gl_next_frame_delay;
    if (renderer != NULL) { result.cell_width = renderer->config.cell_width; result.cell_height = renderer->config.cell_height; }
    if (renderer != NULL && renderer->config.continuous_frames)
        result.idle_frame_interval_ms = GTY_GL_CONTINUOUS_WAIT_MS;
    return result;
}

gty_status gty_gl_renderer_upload_backgrounds(gty_gl_renderer *r,
                                              const uint32_t *rgba, size_t count) {
    if (!gty_gl_owned(r)) return GTY_INVALID_STATE;
    if (rgba == NULL || count != r->cell_count) return GTY_INVALID_ARGUMENT;
    for (size_t i = 0u; i < count; ++i)
        r->background_colors[i] = (gty_grid_color){rgba[i], 0u, GTY_ATTR_BACKGROUND_SET, 0u};
    return gty_gl_upload_grid(r);
}

gty_status gty_gl_renderer_read_pixels(gty_gl_renderer *r, uint32_t x, uint32_t y,
                                       uint32_t width, uint32_t height,
                                       uint8_t *rgba, size_t capacity) {
    size_t required;
    if (!gty_gl_owned(r)) return GTY_INVALID_STATE;
    if (rgba == NULL || width == 0u || height == 0u ||
        x > (uint32_t)r->viewport_width || width > (uint32_t)r->viewport_width - x ||
        y > (uint32_t)r->viewport_height || height > (uint32_t)r->viewport_height - y)
        return GTY_INVALID_ARGUMENT;
    if ((size_t)width > SIZE_MAX / 4u / height) return GTY_CAPACITY_EXCEEDED;
    required = (size_t)width * height * 4u;
    if (capacity < required) return GTY_CAPACITY_EXCEEDED;
    r->gl.PixelStorei(GL_PACK_ALIGNMENT, 1);
    r->gl.ReadPixels((GLint)x, (GLint)y, (GLsizei)width, (GLsizei)height,
        GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    return gty_gl_check(r);
}

gty_status gty_gl_renderer_last_status(gty_gl_renderer *r) {
    return r == NULL ? GTY_INVALID_ARGUMENT :
        (gty_status)InterlockedCompareExchange(&r->status, 0, 0);
}

gty_status gty_gl_renderer_destroy(gty_gl_renderer *r) {
    if (r == NULL) return GTY_OK;
    /* A live context must first be released by its owning thread. */
    if (r->context != NULL) return GTY_INVALID_STATE;
    gty_gl_cpu_release(r);
    stl_allocator allocator=r->object_allocator;
    allocator.deallocate(allocator.context,r,sizeof(*r));
    return GTY_OK;
}
