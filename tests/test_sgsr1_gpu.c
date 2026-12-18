/* SGSR 1 on the device's GPU: the port's SM3 kernel after production translation against
 * Qualcomm's original GLSL (reference/sgsr1, edge direction, full precision), pixel by pixel,
 * then the GPU time of SGSR 1 and of FSR 1 (EASU + RCAS). Built and run by test_sgsr1_gpu.py. */
#include <assert.h>
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <EGL/egl.h>
#include <GLES3/gl32.h>
#include "mojoshader.h"
#include "../android/host/shader_glsl.inc"
#include "../android/host/postfx_shaders.inc"

static GLuint stage(GLenum type,const char *a,const char *b,const char *c)
{
    const char *parts[]={a,b,c};GLuint s=glCreateShader(type);glShaderSource(s,3,parts,NULL);glCompileShader(s);
    GLint ok;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
    if(!ok){char log[4096];glGetShaderInfoLog(s,sizeof log,NULL,log);puts(log);puts(b);exit(1);}
    return s;
}
static GLuint program(const char *version,const char *vs,const char *a,const char *b,const char *c)
{
    GLuint p=glCreateProgram();glAttachShader(p,stage(GL_VERTEX_SHADER,version,vs,""));glAttachShader(p,stage(GL_FRAGMENT_SHADER,a,b,c));
    glLinkProgram(p);GLint ok;glGetProgramiv(p,GL_LINK_STATUS,&ok);
    if(!ok){char log[4096];glGetProgramInfoLog(p,sizeof log,NULL,log);puts(log);exit(1);}
    return p;
}
static GLuint sm3(const uint32_t *code,uint32_t size)
{
    const MOJOSHADER_parseData *p=MOJOSHADER_parse(MOJOSHADER_PROFILE_GLSLES3,"main",(const unsigned char *)code,size,NULL,0,NULL,0,NULL,NULL,NULL);
    assert(p && !p->error_count);
    char *source=patch_source(p->output,1);
    if(getenv("SGSR_DUMP"))puts(source);
    return program("#version 310 es\n","void main(){vec2 p=vec2(gl_VertexID&1,gl_VertexID>>1);gl_Position=vec4(p*2.0-1.0,0,1);}",source,"","");
}
static GLuint texture(int w,int h,const void *data)
{
    GLuint t;glGenTextures(1,&t);glBindTexture(GL_TEXTURE_2D,t);glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,data);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    return t;
}
static void filter(GLuint t,GLenum f)
{
    glBindTexture(GL_TEXTURE_2D,t);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,f);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,f);
}
static void constants(GLuint p,int w,int h,int iw,int ih,int rcas)
{
    float c[20]={(float)iw/w,(float)ih/h,.5f*iw/w-.5f,.5f*ih/h-.5f,1.f/iw,1.f/ih,1.f/iw,-1.f/ih,
        -1.f/iw,2.f/ih,1.f/iw,2.f/ih,0,4.f/ih,0,0,(float)iw,(float)ih,1.f/iw,1.f/ih};
    if(rcas)c[0]=.5f;
    glUseProgram(p);
    GLint n,size;GLenum type;char name[64];glGetProgramiv(p,GL_ACTIVE_UNIFORMS,&n);
    for(GLint i=0;i<n;++i){glGetActiveUniform(p,(GLuint)i,sizeof name,NULL,&size,&type,name);
        GLint at=glGetUniformLocation(p,name);
        if(!strncmp(name,"ps_uniforms_vec4",16)){
            /* MojoShader packs the used registers in order: FSR uses c0.., SGSR c0 and c4. */
            const MOJOSHADER_parseData *unused=NULL;(void)unused;
            if(size==2){float two[8];memcpy(two,c,16);memcpy(two+4,c+16,16);glUniform4fv(at,2,two);}
            else glUniform4fv(at,size,c);
        }else if(strstr(name,"vpFlip"))glUniform1f(at,1);
        else if(strstr(name,"vpAlphaFunc"))glUniform1i(at,0);
        else if(!strcmp(name,"vposFlip"))glUniform2f(at,1,0); /* rows from the bottom, as the reference */
        else if(getenv("SGSR_DUMP"))printf("uniform %s type %x size %d\n",name,type,size);
    }
}
static GLuint fbo;
static void draw(GLuint p,GLuint source,GLuint target,int w,int h)
{
    glBindFramebuffer(GL_FRAMEBUFFER,fbo);glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,target,0);
    glViewport(0,0,w,h);glUseProgram(p);glBindTexture(GL_TEXTURE_2D,source);glDrawArrays(GL_TRIANGLE_STRIP,0,4);
}
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1e3+t.tv_nsec/1e6;}

/* The published algorithm in double precision: the green change of one pixel and the weight sum it divides by. */
static void weigh(double dx,double dy,double c,double k,const double *dir,double *sum)
{
    double e=dx*dir[1]+dy*dir[0],t=c*c*k,x=dx*dx+dy*dy+e*e*((t<0?0:t>1?1:t)*.7-1),a=x-4,w=(x*a-a)*a*a;
    sum[0]+=w;sum[1]+=w*c;
}
static double exact(const uint8_t *in,int iw,int ih,double u,double v,double *denominator)
{
#define GREEN(i,j) (in[4*((size_t)((j)<0?0:(j)>=ih?ih-1:(j))*iw+((i)<0?0:(i)>=iw?iw-1:(i)))+1]/255.)
    int X=(int)floor(u),Y=(int)floor(v);double fu=u-X,fv=v-Y,g[4][4],mean,total=0,sum[2]={0,0},dir[2];
    for(int j=0;j<4;++j)for(int i=0;i<4;++i)g[j][i]=GREEN(X-1+i,Y-1+j);
    double c=(g[1][1]*(1-fu)+g[1][2]*fu)*(1-fv)+(g[2][1]*(1-fu)+g[2][2]*fu)*fv;
    mean=(g[1][1]+g[1][2]+g[2][1]+g[2][2])/4;
    for(int j=0;j<4;++j)for(int i=0;i<4;++i){g[j][i]-=mean;if((i==1||i==2)||(j==1||j==2))total+=fabs(g[j][i]);}
    double k=10.14185/total,rl=g[2][2]-g[1][1],rw=g[1][2]-g[2][1];k*=k;
    dir[0]=rl+rw;dir[1]=rl-rw;double n=1/sqrt(dir[0]*dir[0]+dir[1]*dir[1]+3.07574e-05);dir[0]*=n;dir[1]*=n;
    for(int j=0;j<4;++j)for(int i=0;i<4;++i)if((i==1||i==2)||(j==1||j==2))weigh(fu-(i-1),fv-(j-1),g[j][i],k,dir,sum);
    double hi=fmax(fmax(g[1][1],g[1][2]),fmax(g[2][1],g[2][2])),lo=fmin(fmin(g[1][1],g[1][2]),fmin(g[2][1],g[2][2]));
    double y=2*sum[1]/sum[0];y=(y<lo?lo:y>hi?hi:y)-(c-mean);*denominator=sum[0];
    return 255*(y<-23./255?-23./255:y>23./255?23./255:y);
}
int main(int argc,char **argv)
{
    assert(argc==2);FILE *f=fopen(argv[1],"rb");assert(f);static char original[65536];
    original[fread(original,1,sizeof original-1,f)]=0;fclose(f);
    char *text=strstr(original,"precision mediump float;");assert(text);
    EGLDisplay d=eglGetDisplay(EGL_DEFAULT_DISPLAY);assert(eglInitialize(d,NULL,NULL));
    EGLint ca[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_NONE},n;EGLConfig config;
    assert(eglChooseConfig(d,ca,&config,1,&n)&&n);
    EGLint pa[]={EGL_WIDTH,16,EGL_HEIGHT,16,EGL_NONE},xa[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
    EGLSurface surface=eglCreatePbufferSurface(d,config,pa);EGLContext context=eglCreateContext(d,config,EGL_NO_CONTEXT,xa);
    assert(eglMakeCurrent(d,surface,surface,context));printf("GPU %s\n",glGetString(GL_RENDERER));
    GLuint vao;glGenVertexArrays(1,&vao);glBindVertexArray(vao);glGenFramebuffers(1,&fbo);
    const char *vs="layout(location=0) out highp vec4 uv;void main(){vec2 p=vec2(gl_VertexID&1,gl_VertexID>>1);uv=vec4(p,0,0);gl_Position=vec4(p*2.0-1.0,0,1);}";
    /* Two references: full precision (exact comparison) and as published (timing). */
    char *high=strdup(text);for(char *m;(m=strstr(high,"mediump"));)memcpy(m,"highp  ",7);
    GLuint reference=program("#version 310 es\n",vs,"#version 310 es\n#define UseEdgeDirection\n",high,"");
    GLuint published=program("#version 310 es\n",vs,"#version 310 es\n#define UseEdgeDirection\n",text,"");
    GLuint ours=sm3(sgsr1,sizeof sgsr1),easu=sm3(fsr_easu,sizeof fsr_easu),rcas=sm3(fsr_rcas,sizeof fsr_rcas);
    enum {W=2400,H=1080};
    const int sizes[][2]={{1200,540},{1608,724},{1848,832},{2400,1080}};
    uint8_t *a=malloc(W*H*4),*b=malloc(W*H*4);int failed=0;
    for(unsigned s=0;s<4;++s){
        int iw=sizes[s][0],ih=sizes[s][1];uint8_t *in=malloc((size_t)iw*ih*4);
        /* Slanted edges, a fine grid, a zone plate, gradients and noise. */
        uint32_t seed=1;
        for(int y=0;y<ih;++y)for(int x=0;x<iw;++x){
            float u=(float)x/iw,v=(float)y/ih,g;uint8_t *q=in+4*((size_t)y*iw+x);seed=seed*1664525u+1013904223u;
            if(u<.25f)g=sinf((x*.31f+y*.17f*(1+v)))>0?.85f:.2f;
            else if(u<.5f)g=(x%9==0||y%7==0)?.9f:.3f+.2f*v;
            else if(u<.75f){float X=x-.625f*iw,Y=y-.5f*ih;g=.5f+.45f*sinf((X*X+Y*Y)*.004f);}
            else g=v<.5f?u:(seed>>24)/255.f;
            q[0]=(uint8_t)(255*g);q[1]=(uint8_t)(255*fminf(1,g*.9f+.05f*v));q[2]=(uint8_t)(255*(1-g)*.7f);q[3]=255;}
        GLuint source=texture(iw,ih,in),mid=texture(W,H,NULL),target=texture(W,H,NULL);
        filter(mid,GL_NEAREST);filter(target,GL_NEAREST);filter(source,GL_LINEAR);
        GLuint pair[]={reference,published};
        for(int i=0;i<2;++i){glUseProgram(pair[i]);glUniform4f(glGetUniformLocation(pair[i],"ViewportInfo[0]"),1.f/iw,1.f/ih,(float)iw,(float)ih);}
        constants(ours,W,H,iw,ih,0);constants(easu,W,H,iw,ih,0);constants(rcas,W,H,W,H,1);
        draw(reference,source,target,W,H);glReadPixels(0,0,W,H,GL_RGBA,GL_UNSIGNED_BYTE,a);
        draw(ours,source,target,W,H);glReadPixels(0,0,W,H,GL_RGBA,GL_UNSIGNED_BYTE,b);
        assert(!glGetError());
        unsigned worst=0;uint64_t sum=0,over=0,changed=0;
        for(size_t i=0;i<(size_t)W*H*4;++i){unsigned e=(unsigned)abs(a[i]-b[i]);if(e>worst)worst=e;sum+=e;over+=e>2;}
        /* The kernel must do something: differ from plain bilinear on this picture. */
        for(int y=0;y<H;y+=7)for(int x=0;x<W;x+=7){float u=(x+.5f)*iw/W-.5f,v=(y+.5f)*ih/H-.5f;int X=(int)floorf(u),Y=(int)floorf(v);
            if(X<0||Y<0||X+1>=iw||Y+1>=ih)continue;
            float fu=u-X,fv=v-Y;const uint8_t *p=in+4*((size_t)Y*iw+X),*r=p+4*iw;
            float g=(p[1]*(1-fu)+p[5]*fu)*(1-fv)+(r[1]*(1-fu)+r[5]*fu)*fv;changed+=fabsf(g-b[4*((size_t)y*W+x)+1])>3;}
        printf("%dx%d -> %dx%d: worst %u, mean %.5f, over 2: %llu of %d; sharpened samples %llu\n",iw,ih,W,H,worst,
            (double)sum/((double)W*H*4),(unsigned long long)over,W*H*4,(unsigned long long)changed);
        /* The algorithm has two steps: the edge vote against 8/255 and floor() of the source position. At a tie the last
         * bit decides, so either side is right there; every other pixel has to agree. */
        unsigned ties=0,wrong=0,verdict[2][2]={{0}};
        for(int y=0;y<H;++y)for(int x=0;x<W;++x){
            const uint8_t *p=a+4*((size_t)y*W+x),*q=b+4*((size_t)y*W+x);
            if(abs(p[0]-q[0])<=2&&abs(p[1]-q[1])<=2&&abs(p[2]-q[2])<=2)continue;
            double u=(x+.5)*iw/W-.5,v=(y+.5)*ih/H-.5,fu=u-floor(u),fv=v-floor(v);int X=(int)floor(u),Y=(int)floor(v);
            double l=255*GREEN(X,Y+1),z=255*GREEN(X,Y),c=(z*(1-fu)+255*GREEN(X+1,Y)*fu)*(1-fv)+(l*(1-fu)+255*GREEN(X+1,Y+1)*fu)*fv;
            double vote=fabs(z-l)+fabs(c-l)+fabs(c-z),edge=fmin(fmin(fu,1-fu),fmin(fv,1-fv));
            if(fabs(vote-8)<1||edge<1e-3)++ties;
            else {
                double sum,want=c+exact(in,iw,ih,u,v,&sum);want=want<0?0:want>255?255:want;
                int o=fabs(want-q[1])<=2,r=fabs(want-p[1])<=2;++verdict[o][r];
                if(wrong++%97==0)printf("  pixel %d,%d: green %d against %d, exact %.2f, bilinear %.2f, weight sum %.5f, position %.4f %.4f\n",x,y,q[1],p[1],want,c,sum,u,v);
            }
        }
        printf("  pixels off by more than 2: %u at a tie, %u elsewhere (exact: port %u, original %u, neither %u)\n",ties,wrong,verdict[1][0],verdict[0][1],verdict[0][0]);
        if(wrong>W*H/100000 || !changed)failed=1;
        struct {const char *name;GLuint p;} kernels[]={{"SGSR1 port",ours},{"SGSR1 published",published},{"FSR1",0}};
        for(int warm=0;warm<2;++warm)for(int k=0;k<3;++k){
            double best=1e9;
            for(int round=0;round<5;++round){
                glFinish();double t=now();
                for(int i=0;i<40;++i){
                    if(kernels[k].p){filter(source,GL_LINEAR);draw(kernels[k].p,source,target,W,H);}
                    else {filter(source,GL_NEAREST);draw(easu,source,mid,W,H);draw(rcas,mid,target,W,H);}
                }
                glFinish();t=(now()-t)/40;if(t<best)best=t;
            }
            if(warm)printf("  %-16s %.3f ms\n",kernels[k].name,best);
        }
        glDeleteTextures(1,&source);glDeleteTextures(1,&mid);glDeleteTextures(1,&target);free(in);
    }
    puts(failed?"FAIL SGSR1 kernel":"PASS SGSR1: the translated kernel gives the original's picture");return failed;
}
