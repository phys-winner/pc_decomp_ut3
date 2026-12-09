#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <vulkan/vulkan.h>
#include "rhi_commands.h"
int rhi_target_mode(void) { return 0; }
void rhi_target_count(unsigned counter) { (void)counter; }
#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct { GLenum internal; } d3d_format;
typedef struct { GLuint gl; d3d_format *fmt; uint32_t width, height, format; } d3d_surface;
typedef struct { GLuint gl; uint32_t size; uintptr_t rt_shadow; int dirty_pages; } d3d_buffer;
typedef struct { uint16_t stream, offset; uint8_t type; } d3d_vertex_element;
typedef struct d3d_device {
    struct { void *streams[16]; uint32_t stream_stride[16], stream_offset[16], stream_freq[16]; } st;
    d3d_surface *rt[4], *ds, *backbuffer;
    int fbo_dirty;
} d3d_device;
#define BUF_RT(b) (b)
#define GPTR(p) ((void *)(uintptr_t)(p))
#define FB_UNKNOWN UINT_MAX
static d3d_device device;
static d3d_device *d3d_rt_device(void) { return &device; }
static GLuint unit_tex[32], fbo;
static int d3d_vk_active;
static int tracing(d3d_device *d) { (void)d; return 0; }
static void trace_dump(d3d_device *d, d3d_surface *s, const char *why)
{ (void)d; (void)s; (void)why; abort(); }
static void void_log(const char *format, ...) { (void)format; abort(); }
static d3d_surface *ui_surface(d3d_device *d, d3d_surface *s) { (void)d; return s; }
static GLuint d3d_surface_gl_texture(d3d_surface *s, GLenum *target, GLint *level, GLint *layer)
{ *target = GL_TEXTURE_2D; *level = *layer = 0; return s->gl; }
static GLenum depth_attachment(d3d_surface *s) { (void)s; return GL_DEPTH_ATTACHMENT; }
/* RETIRE */
/* FBO */
static uint32_t flush_lo, flush_hi, flushes, full_flushes;
static void d3d_buffer_flush(d3d_buffer *b) { (void)b; ++full_flushes; }
static void d3d_buffer_flush_range(d3d_buffer *b, uint32_t lo, uint32_t hi)
{ assert(hi <= b->size && hi > lo); flush_lo = lo; flush_hi = hi; ++flushes; }
/* ATTRIBUTES */
typedef struct { GLuint buffer; GLint size; GLenum type; GLboolean norm; GLsizei stride; uintptr_t offset; GLuint divisor; } attr_state;
static attr_state attr_cache[16];
static int attr_cache_ready;
static uint32_t enabled_attribs, stream_ring[16];
static GLuint ring_buffer, stream_vbos[16], up_buffer;
static void bind_gl(d3d_device *d, const d3d_vertex_element **elements, int attr_count,
    uint32_t instances, uint32_t first_vertex, uint32_t last_vertex)
{
    const void *up_vertices = NULL;
    uint32_t up_ring_at = 0, up_stride = 0, sparse_count = 0;
    int local_streams = 0, vertex_bounds = 1, usage[16] = {0};
    const int *attr_usage = usage;
/* BIND_GL */
}
static uint8_t arena[4096];
static unsigned arena_used;
static void vk_begin(void) {}
static void *vk_stage(size_t size, size_t alignment, VkBuffer *buffer, VkDeviceSize *offset)
{
    arena_used = (arena_used + alignment - 1) & ~(alignment - 1);
    assert(arena_used + size <= sizeof arena);
    *buffer = (VkBuffer)(uintptr_t)123; *offset = arena_used;
    void *result = arena + arena_used; arena_used += size; return result;
}
static int d3d_vk_stream_buffer(const d3d_buffer *b) { return b->dirty_pages; }
static int vk_stream_geometry(d3d_buffer *b, uint32_t lo, uint32_t bytes, VkBuffer *buffer, VkDeviceSize *offset, int shadow)
{
    (void)shadow;
    assert(lo + bytes <= b->size);
    void *p = vk_stage(bytes, 4, buffer, offset);
    memcpy(p, (const uint8_t *)GPTR(b->rt_shadow) + lo, bytes);
    return 1;
}
/* EXPAND_VK */
static VkBuffer vk_buffers[17];
static VkDeviceSize vk_offsets[17];
static struct { uint32_t bindings; VkVertexInputBindingDescription binding[17]; } key;
static int bind_vk(d3d_device *d, uint32_t instances, uint32_t first, uint32_t last, int local_streams)
{
    typeof(d->st) *s = &d->st;
    uint32_t binding_mask = 2, attribute_end[16] = {[1] = 4};
    uint32_t up_stride = 0, base_vertex = 0;
    int up = 0, indexed = 0;
    VkBuffer *buffers = vk_buffers;
    VkDeviceSize *offsets = vk_offsets;
    offsets[1] = s->stream_offset[1];
    memset(&key, 0, sizeof key);
/* BIND_VK */
    return 1;
fail:
    return 0;
}
static GLuint shader(GLenum type, const char *source)
{
    GLuint object = glCreateShader(type);
    glShaderSource(object, 1, &source, NULL); glCompileShader(object);
    GLint good; glGetShaderiv(object, GL_COMPILE_STATUS, &good); assert(good); return object;
}
static GLuint program(void)
{
    const char *vs = "#version 310 es\nlayout(location=0) in float a;layout(location=1) in float b;"
        "void main(){gl_Position=vec4(a+b+0.0625, float(gl_InstanceID%2)*0.5-0.1875,0,1);gl_PointSize=1.0;}";
    const char *ps = "#version 310 es\nprecision highp float;out vec4 c;void main(){c=vec4(1,0,0,1);}";
    GLuint p = glCreateProgram(), v = shader(GL_VERTEX_SHADER, vs), f = shader(GL_FRAGMENT_SHADER, ps);
    glAttachShader(p, v); glAttachShader(p, f); glLinkProgram(p);
    GLint good; glGetProgramiv(p, GL_LINK_STATUS, &good); assert(good);
    glDeleteShader(v); glDeleteShader(f); glUseProgram(p); return p;
}
int main(void)
{
    EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY); assert(eglInitialize(display, NULL, NULL));
    EGLint config_attrs[] = {EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,
        EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    EGLConfig config; EGLint count;
    assert(eglChooseConfig(display, config_attrs, &config, 1, &count) && count);
    EGLint context_attrs[] = {EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
    EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, context_attrs);
    EGLint surface_attrs[] = {EGL_WIDTH,16,EGL_HEIGHT,16,EGL_NONE};
    EGLSurface surface = eglCreatePbufferSurface(display, config, surface_attrs);
    assert(eglMakeCurrent(display, surface, surface, context));

    d3d_format format = {GL_RGBA8};
    d3d_surface target = {.fmt = &format, .width = 16, .height = 16};
    glGenTextures(1, &target.gl); glBindTexture(GL_TEXTURE_2D, target.gl);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 16, 16);
    device.rt[0] = &target; device.fbo_dirty = 1;
    d3d_gl_bind_targets(&device); assert(!device.fbo_dirty);
    /* A's host address is reused without a target-pointer patch. */
    trace_rt = &target; d3d_gl_forget_surface(&target); assert(!trace_rt);
    d3d_gl_forget_texture(target.gl); assert(device.fbo_dirty);
    glDeleteTextures(1, &target.gl);
    glGenTextures(1, &target.gl); glBindTexture(GL_TEXTURE_2D, target.gl);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 16, 16);
    d3d_gl_bind_targets(&device);
    assert(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    GLint attached; glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
        GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &attached); assert((GLuint)attached == target.gl);

    float vertices[] = {999, 0}, instance_values[] = {999, -.75f, .75f};
    d3d_buffer buffers[2] = {{.size=sizeof vertices, .rt_shadow=(uintptr_t)vertices},
        {.size=sizeof instance_values, .rt_shadow=(uintptr_t)instance_values}};
    GLuint vao; glGenVertexArrays(1, &vao); glBindVertexArray(vao);
    for (unsigned i = 0; i < 2; ++i) {
        glGenBuffers(1, &buffers[i].gl); glBindBuffer(GL_ARRAY_BUFFER, buffers[i].gl);
        glBufferData(GL_ARRAY_BUFFER, buffers[i].size, GPTR(buffers[i].rt_shadow), GL_STATIC_DRAW);
        device.st.streams[i] = &buffers[i]; device.st.stream_offset[i] = 4;
    }
    device.st.stream_freq[0] = 0x40000004; device.st.stream_freq[1] = 0x80000002;
    device.st.stream_stride[1] = 4;
    d3d_vertex_element elements[2] = {{0,0,0},{1,0,0}};
    const d3d_vertex_element *bound[] = {&elements[0], &elements[1]};
    GLuint p = program(); glViewport(0,0,16,16); glClearColor(0,0,0,1); glClear(GL_COLOR_BUFFER_BIT);
    bind_gl(&device, bound, 2, 4, 100, 103);
    assert(flush_lo == 4 && flush_hi == 12 && !full_flushes);
    GLint divisor, stride; glGetVertexAttribiv(1, GL_VERTEX_ATTRIB_ARRAY_DIVISOR, &divisor); assert(divisor == 2);
    glGetIntegeri_v(GL_VERTEX_BINDING_STRIDE, 0, &stride); assert(stride == 0);
    glDrawArraysInstanced(GL_POINTS, 100, 1, 4);
    uint8_t pixels[16*16*4]; glReadPixels(0,0,16,16,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    for (unsigned y = 0; y < 16; ++y) for (unsigned x = 0; x < 16; ++x)
        assert((pixels[(y*16+x)*4] > 200) == ((x == 2 || x == 14) && (y == 6 || y == 10)));
    /* A cache hit must preserve the separate zero-stride binding. */
    bind_gl(&device, bound, 2, 4, 200, 299);
    glGetIntegeri_v(GL_VERTEX_BINDING_STRIDE, 0, &stride); assert(stride == 0);
    buffer_flush_vertices(&buffers[0], 4, 0, 4, 100, 999, 0);
    assert(flush_lo == 4 && flush_hi == 8 && !full_flushes);

    assert(bind_vk(&device, 4, 100, 103, 0));
    float expected[] = {-.75f,-.75f,.75f,.75f};
    assert(key.bindings == 1 && key.binding[0].inputRate == VK_VERTEX_INPUT_RATE_INSTANCE);
    assert(key.binding[0].stride == 4 && !memcmp(arena + vk_offsets[1], expected, sizeof expected));
    buffers[1].dirty_pages = 1;
    assert(bind_vk(&device, 4, 100, 103, 1));
    assert(!memcmp(arena + vk_offsets[1], expected, sizeof expected));
    device.st.stream_stride[1] = 0; device.st.stream_freq[1] = 1;
    assert(bind_vk(&device, 4, 100, 999, 0));
    assert(key.binding[0].stride == 0 && flush_lo == 4 && flush_hi == 8);
    unsigned old_arena = arena_used;
    assert(bind_vk(&device, 4, 100, 999, 1));
    assert(arena_used == old_arena + 4 && key.binding[0].stride == 0);
    assert(!memcmp(arena + vk_offsets[1], &instance_values[1], 4));
    assert(glGetError() == GL_NO_ERROR);
    glDeleteProgram(p); glDeleteVertexArrays(1, &vao);
    for (unsigned i = 0; i < 2; ++i) glDeleteBuffers(1, &buffers[i].gl);
    glDeleteTextures(1, &target.gl); glDeleteFramebuffers(1, &fbo);
    eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
    eglDestroySurface(display,surface); eglDestroyContext(display,context); eglTerminate(display);
    puts("PASS FV5: retired trace, reused FBO, divisor 2 GLES pixels/Vulkan expansion, zero-stride binding/upload");
    return 0;
}
