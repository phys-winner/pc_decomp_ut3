"""Exercise the real upload encoder and resource-TU publication observer."""
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[1];host=root/'android/host'
def function(text,sig):
 a=text.rindex(sig);b=text.index('{',a)+1;depth=1
 while depth:depth+=(text[b]=='{')-(text[b]=='}');b+=1
 return text[a:b]
producer=function((host/'d3d9_resource.c').read_text(),'static inline void texture_upload_raw_record(d3d_texture *t,')
source='''
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef void (*d3d_rt_fn)(void *);
void *d3d_rt_begin(d3d_rt_fn,uint32_t);void d3d_rt_commit(void);
#define RHI_UI_UPLOAD_OBSERVER
#include "rhi_commands.h"
typedef struct {int unused;} d3d_format;
typedef struct d3d_texture {uint32_t depth,target;d3d_format *fmt;} d3d_texture;
#define GL_TEXTURE_3D 3
#define TEXTURE_RECORD_TRACE 1
#define TEXTURE_RECORD_CHECK 2
typedef RhiTextureUpload texture_upload_args;
static uint8_t packet[512];static uint32_t packet_bytes;static unsigned observed,published;
int rhi_ui_upload_observing;
static uint32_t d3d_format_rows(const d3d_format *f,uint32_t h){(void)f;return h;}
static uint32_t d3d_format_pitch(const d3d_format *f,uint32_t w){(void)f;return w;}
static void run_texture_upload(void *p){(void)p;}
static void run_texture_upload_traced(void *p){(void)p;}
static void texture_observe_record(RhiTextureUpload a,const d3d_format *f,uint32_t slices,const void *p,uint32_t encoding){(void)a;(void)f;(void)slices;(void)p;(void)encoding;}
void rhi_texture_event(unsigned e,uint64_t n){(void)e;(void)n;}
void *(d3d_rt_begin)(d3d_rt_fn fn,uint32_t size){assert(fn==run_texture_upload);assert(size<=sizeof packet);packet_bytes=size;memset(packet,0,sizeof packet);return packet;}
void (d3d_rt_commit)(void){assert(!rhi_ui_upload_observing||observed==published+1);++published;}
void rhi_ui_observe_upload(const RhiTextureUpload *a,const void *data,uint32_t size){
 assert(!a->face&&!a->level&&!a->x&&!a->y&&a->w==7&&a->h==5&&a->pitch==8);
 assert(size==sizeof *a+39&&size==packet_bytes);
 for(unsigned y=0;y<5;++y)for(unsigned x=0;x<7;++x)assert(((const uint8_t*)data)[8*y+x]==(uint8_t)(9*y+x));
 ++observed;
}
'''+producer+'''
int main(void){
 d3d_texture t={1,2,NULL};uint8_t data[40];memset(data,0xa5,sizeof data);
 for(unsigned y=0;y<5;++y)for(unsigned x=0;x<7;++x)data[8*y+x]=(uint8_t)(9*y+x);
 rhi_ui_upload_observing=1;texture_upload_raw_record(&t,0,0,0,0,7,5,data,8,0);
 assert(observed==1&&published==1);rhi_ui_upload_observing=0;
 texture_upload_raw_record(&t,0,0,0,0,7,5,data,8,0);assert(observed==1&&published==2);
}
'''
with tempfile.TemporaryDirectory() as tmp:
 p=Path(tmp);(p/'test.c').write_text(source)
 subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-I'+str(host),str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
print('M16 actual raw upload record and before-publish observer PASS')
