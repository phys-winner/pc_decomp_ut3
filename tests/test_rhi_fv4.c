#define _GNU_SOURCE
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <EGL/egl.h>
#include <assert.h>
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define FOURCC(a,b,c,d) ((uint32_t)(a)|((uint32_t)(b)<<8)|((uint32_t)(c)<<16)|((uint32_t)(d)<<24))
typedef struct { uint32_t format; } d3d_texture;
typedef struct { struct { uint32_t ss[20][14], stream_freq[16]; d3d_texture *textures[20]; } st; } d3d_device;
static void void_fatal(const char *text) { fprintf(stderr,"%s\n",text); abort(); }
/* SAMPLING */
static GLuint unit_sampler[32];
static unsigned generated, deleted;
static void mock_gen(GLsizei count, GLuint *ids) { assert(count==1); *ids=++generated; }
static void mock_delete(GLsizei count, const GLuint *ids) { assert(count==1 && *ids); ++deleted; }
static void mock_parameter_i(GLuint s, GLenum name, GLint value) { (void)s;(void)name;(void)value; }
static void mock_parameter_f(GLuint s, GLenum name, GLfloat value) { (void)s;(void)name;(void)value; }
static void mock_parameter_fv(GLuint s, GLenum name, const GLfloat *value) { (void)s;(void)name;(void)value; }
#define glGenSamplers mock_gen
#define glDeleteSamplers mock_delete
#define glSamplerParameteri mock_parameter_i
#define glSamplerParameterf mock_parameter_f
#define glSamplerParameterfv mock_parameter_fv
/* SAMPLERS */
#undef glGenSamplers
#undef glDeleteSamplers
#undef glSamplerParameteri
#undef glSamplerParameterf
#undef glSamplerParameterfv

static uint32_t instances_for(d3d_device *d)
{
/* INSTANCES */
    return instances;
}
static GLuint compile(GLenum type, const char *src)
{
    GLuint shader=glCreateShader(type);
    rhi_gl_shader_source(shader,1,&src,NULL);glCompileShader(shader);
    GLint good=0;glGetShaderiv(shader,GL_COMPILE_STATUS,&good);
    if(!good) { char log[4096];glGetShaderInfoLog(shader,sizeof log,NULL,log);fprintf(stderr,"%s\n",log); }
    assert(good);return shader;
}
static GLuint program(const char *vs, const char *ps)
{
    GLuint v=compile(GL_VERTEX_SHADER,vs),p=compile(GL_FRAGMENT_SHADER,ps),gl=glCreateProgram();
    glAttachShader(gl,v);glAttachShader(gl,p);glLinkProgram(gl);
    GLint good=0;glGetProgramiv(gl,GL_LINK_STATUS,&good);assert(good);
    glDeleteShader(v);glDeleteShader(p);rhi_gl_use_program(gl);return gl;
}
static void save_source(const char *directory,const char *name,const char *src,int vertex)
{
    char path[2048];snprintf(path,sizeof path,"%s/%s",directory,name);
    char *patched=rhi_gl_sampling_source(src,vertex);FILE *f=fopen(path,"wb");assert(f);
    fputs(patched,f);fclose(f);free(patched);
}
static const char *plain_vs="#version 310 es\nprecision highp float;\nvoid main(){"
    "vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(p*2.0-1.0,0,1);}";
int main(int argc,char **argv)
{
    assert(argc==2);
    uint32_t ss[14]={0};
    for(unsigned i=0;i<512;++i) { ss[4]=i;assert(sampler_for(ss,0,4,0)); }
    unit_sampler[0]=1;ss[4]=512;
    GLuint overflow=sampler_for(ss,0,4,0);assert(overflow==513 && generated==513 && deleted==1);
    assert(unit_sampler[0]==1 && sampler_cache[0].sampler==1);
    for(unsigned i=0;i<10000;++i) assert(sampler_for(ss,0,4,0)==overflow);
    assert(generated==513 && deleted==1 && sampler_count==512);
    for(int i=0;i<sampler_count;++i) mock_delete(1,&sampler_cache[i].sampler);
    assert(generated==deleted);
    d3d_device d={0};
    d.st.stream_freq[0]=1;d.st.stream_freq[1]=0x80000001u;
    uint32_t instances=instances_for(&d);assert(instances==1);
    assert((instances && (d.st.stream_freq[1]&0x80000000u))==1);
    assert((instances && (d.st.stream_freq[0]&0x80000000u))==0);
    assert(instances-1==0); /* upload last element and fetch divisor agree with Vulkan */
    d.st.stream_freq[0]=0x40000007u;assert(instances_for(&d)==7);
    d.st.stream_freq[0]=1;d.st.stream_freq[1]=1;assert(instances_for(&d)==0);

    EGLDisplay display=eglGetDisplay(EGL_DEFAULT_DISPLAY);assert(eglInitialize(display,NULL,NULL));
    EGLint config_attrs[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,
        EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    EGLConfig config;EGLint count;assert(eglChooseConfig(display,config_attrs,&config,1,&count)&&count);
    EGLint context_attrs[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
    EGLContext context=eglCreateContext(display,config,EGL_NO_CONTEXT,context_attrs);assert(context!=EGL_NO_CONTEXT);
    EGLint surface_attrs[]={EGL_WIDTH,1,EGL_HEIGHT,1,EGL_NONE};
    EGLSurface surface=eglCreatePbufferSurface(display,config,surface_attrs);assert(surface!=EGL_NO_SURFACE);
    assert(eglMakeCurrent(display,surface,surface,context));
    glViewport(0,0,1,1);
    const char *pixel="#version 310 es\nprecision highp float;\n#define texture2D texture\n"
        "uniform sampler2D ps_s0;out vec4 color;void main(){color=texture2D(ps_s0,gl_FragCoord.xy/4.0);}";
    save_source(argv[1],"pixel.frag",pixel,0);
    GLuint gl=program(plain_vs,pixel), texture;glGenTextures(1,&texture);glBindTexture(GL_TEXTURE_2D,texture);
    unsigned char red[64],green[16],blue[4]={0,0,255,255};
    for(unsigned i=0;i<16;++i) {red[i*4]=255;red[i*4+1]=red[i*4+2]=0;red[i*4+3]=255;}
    for(unsigned i=0;i<4;++i) {green[i*4]=green[i*4+2]=0;green[i*4+1]=green[i*4+3]=255;}
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,4,4,0,GL_RGBA,GL_UNSIGNED_BYTE,red);
    glTexImage2D(GL_TEXTURE_2D,1,GL_RGBA8,2,2,0,GL_RGBA,GL_UNSIGNED_BYTE,green);
    glTexImage2D(GL_TEXTURE_2D,2,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,blue);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST_MIPMAP_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    unsigned char result[4];
    rhi_gl_sampler_uniforms(&d);glDrawArrays(GL_TRIANGLES,0,3);glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,result);
    assert(result[0]>250 && result[2]<5);
    float bias=2;memcpy(&d.st.ss[0][8],&bias,4);rhi_gl_sampler_uniforms(&d);
    glDrawArrays(GL_TRIANGLES,0,3);glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,result);
    assert(result[2]>250 && result[0]<5);
    d.st.ss[0][8]=FOURCC('G','E','T','4');rhi_gl_sampler_uniforms(&d);
    glDrawArrays(GL_TRIANGLES,0,3);glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,result);assert(result[0]>250);
    rhi_gl_delete_program(gl);

    const char *vertex="#version 310 es\nprecision highp float;\n#define texture2DLod textureLod\n"
        "uniform sampler2D vs_s0;out vec4 v;void main(){v=texture2DLod(vs_s0,vec2(0.5),0.0);"
        "vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(p*2.0-1.0,0,1);}";
    const char *pass="#version 310 es\nprecision highp float;\nin vec4 v;out vec4 color;void main(){color=v;}";
    save_source(argv[1],"vertex.vert",vertex,1);
    gl=program(vertex,pass);glUniform1i(glGetUniformLocation(gl,"vs_s0"),0);
    unsigned char gray[4]={128,128,128,255};
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,gray);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    d3d_texture tex={21};d.st.textures[16]=&tex;d.st.ss[16][11]=0;
    rhi_gl_sampler_uniforms(&d);glDrawArrays(GL_TRIANGLES,0,3);glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,result);
    assert(abs((int)result[0]-128)<=1);
    d.st.ss[16][11]=1;rhi_gl_sampler_uniforms(&d);
    glDrawArrays(GL_TRIANGLES,0,3);glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,result);
    assert(abs((int)result[0]-55)<=1);
    uint32_t old_mask=rhi_gl_current->last_vertex_srgb;
    rhi_gl_sampler_uniforms(&d);assert(rhi_gl_current->last_vertex_srgb==old_mask);
    rhi_gl_delete_program(gl);assert(!rhi_gl_programs && !rhi_gl_current);
    assert(glGetError()==GL_NO_ERROR);
    const char *projected="#version 310 es\nprecision highp float;\n#define texture2DProj textureProj\n"
        "uniform sampler2D ps_s0;out vec4 color;void main(){color=texture2DProj(ps_s0,vec3(0.5,0.5,1.0),2.0);}";
    save_source(argv[1],"projected.frag",projected,0);
    const char *shadow="#version 310 es\nprecision highp float;\nprecision highp sampler2DShadow;\n"
        "uniform sampler2DShadow ps_s0;out vec4 color;void main(){color=vec4(texture(ps_s0,vec3(0.5)));}";
    save_source(argv[1],"shadow.frag",shadow,0);
    glDeleteTextures(1,&texture);eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
    eglDestroySurface(display,surface);eglDestroyContext(display,context);eglTerminate(display);
    puts("PASS software GLES: bias 0=red, +2=blue, GET4=red; vertex sRGB 128 -> 55");
    return 0;
}
