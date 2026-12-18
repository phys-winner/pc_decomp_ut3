/* RH18. Native scene plan and renderer-owned retained targets. The original
 * record is drawn once; HUD records see the exact restored typed state. */
#include "rhi_constants.inc"
int rhi_postfx_compare_enabled, rhi_postfx_native_active, rhi_postfx_frame_pending;
int rhi_postfx_lifecycle_active;
void rhi_postfx_configure(int mode)
{
    rhi_postfx_compare_enabled=mode==2;rhi_postfx_native_active=mode==1;
    /* Keep ordered cleanup enabled across a diagnostic live flip. Startup
     * mode 0/2 never acquires native targets or adds lifecycle records. */
    if(mode==1)rhi_postfx_lifecycle_active=1;
}
extern d3d_shader *rhi_postfx_shader(unsigned);

/* A source signature is mandatory: the SM3 CTAB binds SceneColorTexture to
 * sampler 0 and the pixel program actually samples it. Stripped/unknown shaders
 * fail closed. UI/Canvas RTs alone are not evidence of a scene composite. */
static uint32_t rhi_fx_word(const uint8_t *p) {uint32_t v;memcpy(&v,p,4);return v;}
static int rhi_postfx_scene_shader(const d3d_shader *shader)
{
    if(!shader || !shader->bytecode || shader->size<8 || shader->size%4)return 0;
    const uint8_t *b=shader->bytecode;uint32_t n=shader->size/4;
    if(rhi_fx_word(b)!=0xffff0300u)return 0;
    int signature=0,sampled=0;
    for(uint32_t i=1;i<n;){
        uint32_t op=rhi_fx_word(b+4*i),code=op&65535u;
        if(code==65535)return signature && sampled && i==n-1;
        uint32_t length=code==65534?((op>>16)&32767u):((op>>24)&15u);
        if(length>n-i-1)return 0;
        if(code==65534 && length>=8 && rhi_fx_word(b+4*(i+1))==0x42415443u){
            const uint8_t *table=b+4*(i+2);uint32_t bytes=(length-1)*4;
            uint32_t count=rhi_fx_word(table+12),offset=rhi_fx_word(table+16);
            if(offset>bytes || count>(bytes-offset)/20)return 0;
            for(uint32_t j=0;j<count;++j){
                const uint8_t *c=table+offset+j*20;uint32_t name=rhi_fx_word(c);
                /* D3DXSHADER_CONSTANTINFO: register set SAMPLER=3, s0, count=1. */
                if(rhi_fx_word(c+4)!=3 || (rhi_fx_word(c+8)&65535u)!=1)continue;
                static const char scene_name[]="SceneColorTexture";
                if(name<=bytes && sizeof scene_name<=bytes-name && !memcmp(table+name,scene_name,sizeof scene_name))signature=1;
            }
        }else if(code!=65534){
            if(!length || code==65 || (op&0x10000000u))return 0; /* TEXKILL/predication */
            uint32_t dst=rhi_fx_word(b+4*(i+1));
            if((((dst>>28)&7u)|((dst>>8)&24u))==9)return 0; /* depth output */
            if(code==66 && length==3 && rhi_fx_word(b+4*(i+3))==0xa0e40800u)sampled=1;
        }
        i+=length+1;
    }
    return 0;
}
/* Only a verified POSITION/TEXCOORD pass-through VS is bounded. SceneColor
 * uses TEXCOORD.xy, so the stock screen stage's .xy write is sufficient; no
 * inference from input vertices is safe for arbitrary transforms or shaders. */
static int rhi_postfx_identity_vs(const d3d_shader *shader)
{
    if(!shader || !shader->bytecode || shader->size<8 || shader->size%4)return 0;
    const uint8_t *b=shader->bytecode;uint32_t n=shader->size/4;
    if(rhi_fx_word(b)!=0xfffe0300u)return 0;
    int position_in=-1,texcoord_in=-1,position_out=-1,texcoord_out=-1;
    unsigned position_writes=0,texcoord_writes=0;
    for(uint32_t i=1;i<n;){
        uint32_t op=rhi_fx_word(b+4*i),code=op&65535u,length=(op>>24)&15u;
        if(code==65535)return i==n-1 && position_writes==1 && texcoord_writes==1;
        if(code==65534){length=(op>>16)&32767u;if(length>n-i-1)return 0;i+=length+1;continue;}
        if(length!=2 || i+3>n || (op&0x10000000u))return 0;
        uint32_t declaration=rhi_fx_word(b+4*(i+1)),operand=rhi_fx_word(b+4*(i+2));
        if(code==31){
            if(declaration!=0x80000000u && declaration!=0x80000005u)return 0;
            int *input=(declaration==0x80000000u)?&position_in:&texcoord_in;
            int *output=(declaration==0x80000000u)?&position_out:&texcoord_out;
            if((operand&0xfffff800u)==0x900f0000u){if(*input>=0)return 0;*input=(int)(operand&2047u);}
            else if((operand&0xfffff800u)==0xe00f0000u ||
                (declaration==0x80000005u && (operand&0xfffff800u)==0xe0030000u)){
                if(*output>=0)return 0;
                *output=(int)(operand&2047u);
            }
            else return 0;
        }else if(code==1){
            uint32_t destination=declaration&0xfffff800u,source=operand&0xfffff800u;
            unsigned reg=declaration&2047u,source_reg=operand&2047u;
            if(source!=0x90e40000u)return 0; /* exact xyzw source swizzle, no modifier */
            if(destination==0xe00f0000u && position_out>=0 && (int)reg==position_out){
                if(position_in<0 || (int)source_reg!=position_in || ++position_writes!=1)return 0;
            }else if((destination==0xe0030000u || destination==0xe00f0000u) &&
                texcoord_out>=0 && (int)reg==texcoord_out){
                /* TEXCOORD.xy is the sampled SceneColor coordinate. Full copy
                 * is accepted too; partial/sparse masks fail closed. */
                if(texcoord_in<0 || (int)source_reg!=texcoord_in || ++texcoord_writes!=1)return 0;
            }else return 0;
        }else return 0;
        i+=3;
    }
    return 0;
}
/* Prove two native triangles cover the attachment rectangle. Bounding boxes
 * alone accept partial/degenerate geometry; they are only a legacy heuristic.
 * The common edge must be a diagonal and all four corners must be present. */
static int rhi_postfx_rectangle(const RhiUPRecord *up,const uint8_t *vertices,
    const void *indices,uint32_t pos,const float lo[2],const float hi[2])
{
    unsigned mask[2]={0,0};
    const unsigned strip[]={0,1,2,2,1,3};
    for(unsigned i=0;i<6;++i){
        uint32_t element=up->draw.primitive==5?strip[i]:i,index=element;
        if(indices){index=0;memcpy(&index,(const uint8_t *)indices+element*(up->index32?4u:2u),up->index32?4u:2u);}
        if(index>=up->draw.num_vertices)return 0;
        float xy[2];memcpy(xy,vertices+(size_t)index*up->stride+pos,8);
        unsigned corner=0;
        for(unsigned j=0;j<2;++j){
            float tolerance=fmaxf(.0001f,(hi[j]-lo[j])*.00001f);
            if(fabsf(xy[j]-hi[j])<tolerance)corner|=1u<<j;
            else if(fabsf(xy[j]-lo[j])>=tolerance)return 0;
        }
        mask[i/3]|=1u<<corner;
    }
    unsigned common=mask[0]&mask[1];
    return __builtin_popcount(mask[0])==3 && __builtin_popcount(mask[1])==3 &&
        (mask[0]|mask[1])==15 && (common==9 || common==6);
}
static uint32_t rhi_postfx_shader_hash(const d3d_shader *shader)
{
    if(!shader || !shader->bytecode)return 0;
    uint32_t hash=2166136261u;
    for(uint32_t i=0;i<shader->size;++i)hash=(hash^shader->bytecode[i])*16777619u;
    return hash;
}
static void rhi_postfx_trace_reject(const d3d_device *d,const RhiUPRecord *up,unsigned choices,const char *reason)
{
    if(!rhi_trace_enabled || !d || !up || !choices ||
        (up->draw.primitive!=4 && up->draw.primitive!=5))return;
    const d3d_texture *tex=d->st.textures[0];
    if(!rhi_postfx_scene_shader(d->st.ps) && (!tex || tex->rtype!=3 || !(tex->usage&1)))return;
    uint32_t ps=rhi_postfx_shader_hash(d->st.ps),vs=rhi_postfx_shader_hash(d->st.vs);
    static struct {uint32_t ps,vs;const char *reason;} seen[512];static unsigned used;
    for(unsigned i=0;i<used;++i)
        if(seen[i].ps==ps && seen[i].vs==vs && !strcmp(seen[i].reason,reason))return;
    if(used==sizeof seen/sizeof seen[0])return;
    seen[used].ps=ps;seen[used].vs=vs;seen[used].reason=reason;++used;
    void_log("[postfx-probe] ps=%08x vs=%08x reject=%s",ps,vs,reason);
}
static int rhi_postfx_rejected(const d3d_device *d,const RhiUPRecord *up,unsigned choices,const char *reason)
{
    rhi_postfx_trace_reject(d,up,choices,reason);
    return 0;
}
static void rhi_postfx_trace_probe(const d3d_device *d,const RhiUPRecord *up,unsigned choices)
{
    if(!rhi_trace_enabled || !d || !up || !choices || up->draw.primitives!=2 ||
        (up->draw.primitive!=4 && up->draw.primitive!=5))return;
    const d3d_state *s=&d->st;const d3d_surface *bb=d->backbuffer;
    const d3d_texture *tex=s->textures[0];
    if(!bb || d->rt[0]!=bb || !tex || tex->rtype!=3 || !(tex->usage&1))return;
    uint32_t ps=rhi_postfx_shader_hash(s->ps),vs=rhi_postfx_shader_hash(s->vs);
    static uint32_t seen[32][2];static unsigned used;
    for(unsigned i=0;i<used;++i)if(seen[i][0]==ps && seen[i][1]==vs)return;
    if(used==sizeof seen/sizeof seen[0])return;
    seen[used][0]=ps;seen[used++][1]=vs;
    void_log("[postfx-probe] ps=%08x ctab=%u vs=%08x identity=%u rt=%ux%u tex=%ux%u viewport=%u,%u,%u,%u srgb=%u/%u choices=%u",
        ps,rhi_postfx_scene_shader(s->ps),vs,rhi_postfx_identity_vs(s->vs),bb->width,bb->height,
        tex->width,tex->height,s->viewport[0],s->viewport[1],s->viewport[2],s->viewport[3],
        s->ss[0][11],s->rs[194],choices);
}
static void rhi_postfx_trace_extent(const d3d_device *d,unsigned choices,const float lo[2],const float hi[2],
    const float pmin[2],const float pmax[2])
{
    if(!rhi_trace_enabled || !choices)return;
    const d3d_surface *bb=d->backbuffer;const d3d_texture *tex=d->st.textures[0];
    float v[8]={lo[0],lo[1],hi[0],hi[1],pmin[0],pmin[1],pmax[0],pmax[1]};
    static float seen[32][8];static unsigned used;
    for(unsigned i=0;i<used;++i)if(!memcmp(seen[i],v,sizeof v))return;
    if(used==sizeof seen/sizeof seen[0])return;
    memcpy(seen[used++],v,sizeof v);
    void_log("[postfx-probe] scene quad %.9g,%.9g..%.9g,%.9g uv %.9g,%.9g..%.9g,%.9g rt=%ux%u tex=%ux%u",
        v[4],v[5],v[6],v[7],v[0],v[1],v[2],v[3],bb->width,bb->height,tex->width,tex->height);
}
static int rhi_postfx_plan_checked(const d3d_device *d, const RhiUPRecord *up,
    uint32_t bytes, unsigned choices, RhiPostfxPlan *plan, int require_rectangle)
{
    memset(plan, 0, sizeof *plan);
    const d3d_state *s=&d->st;
    const d3d_surface *bb=d->backbuffer;
    const d3d_texture *tex=s->textures[0];
    const d3d_decl *decl=s->decl;
    const uint8_t *vertices; const void *indices;
    rhi_postfx_trace_probe(d,up,choices);
    if(!choices || choices>7 || (choices&5)==5)return 0; /* one upscaler at most */
    if(!bb || !bb->width || !bb->height || d->rt[1] || d->rt[2] || d->rt[3] || d->rt[0]!=bb)
        return rhi_postfx_rejected(d,up,choices,"attachment_format");
    if(!rhi_postfx_scene_shader(s->ps))return rhi_postfx_rejected(d,up,choices,"ctab");
    if(!rhi_postfx_identity_vs(s->vs))return rhi_postfx_rejected(d,up,choices,"shader_identity");
    if(s->viewport[0] || s->viewport[1] || s->viewport[2]!=bb->width || s->viewport[3]!=bb->height)
        return rhi_postfx_rejected(d,up,choices,"viewport_extent");
    if(s->rs[7] || s->rs[27] || s->rs[15] || s->rs[52] || s->rs[152] || s->rs[168]!=15 || s->rs[8]!=3)
        return rhi_postfx_rejected(d,up,choices,"state");
    if(!tex || tex->rtype!=3 || !(tex->usage&1))return rhi_postfx_rejected(d,up,choices,"attachment_format");
    if(!decl || decl->count<1 || decl->count>64 || !rhi_up_decode(up,bytes,&vertices,&indices))
        return rhi_postfx_rejected(d,up,choices,"geometry");
    /* Geometry is read only from the bounded native record, never a guest UP
     * pointer, COM declaration getter or a topology-only candidate shortcut. */
    uint32_t count=up->draw.num_vertices, uv=UINT32_MAX, pos=UINT32_MAX;
    if((up->draw.primitive!=4 && up->draw.primitive!=5) || up->draw.primitives!=2 || count<4 || count>6)
        return rhi_postfx_rejected(d,up,choices,"topology");
    for (int i=0;i<decl->count;++i) {
        const d3d_vertex_element *e=&decl->elements[i];
        if (!e->stream && e->type==1 && e->usage==5 && !e->usage_index) uv=e->offset;
        if (!e->stream && e->type==3 && !e->usage && !e->usage_index) pos=e->offset;
    }
    if(!rhi_up_fetch_valid(up->stride,up->vertex_bytes,uv,8,count-1) ||
        !rhi_up_fetch_valid(up->stride,up->vertex_bytes,pos,16,count-1))
        return rhi_postfx_rejected(d,up,choices,"geometry");
    RhiUPSpan span;
    if(!rhi_up_span(&up->draw,up->stride,indices,up->index32,&span) || span.first_vertex ||
        span.vertex_bytes!=up->vertex_bytes)return rhi_postfx_rejected(d,up,choices,"geometry");
    float lo[2]={1.e10f,1.e10f},hi[2]={-1.e10f,-1.e10f};
    float pmin[2]={1.e10f,1.e10f},pmax[2]={-1.e10f,-1.e10f};
    for (unsigned i=0;i<count;++i) {
        float p[4],t[2];
        memcpy(p,vertices+(size_t)i*up->stride+pos,16);
        if(!isfinite(p[2]) || p[2]<0 || p[2]>1 || p[3]!=1)return rhi_postfx_rejected(d,up,choices,"geometry");
        memcpy(t,vertices+(size_t)i*up->stride+uv,8);
        for (unsigned j=0;j<2;++j) {
            if(!isfinite(p[j]) || !isfinite(t[j]))return rhi_postfx_rejected(d,up,choices,"geometry");
            lo[j]=fminf(lo[j],t[j]);hi[j]=fmaxf(hi[j],t[j]);
            pmin[j]=fminf(pmin[j],p[j]);pmax[j]=fmaxf(pmax[j],p[j]);
        }
    }
    rhi_postfx_trace_extent(d,choices,lo,hi,pmin,pmax);
    float x=pmax[0]-pmin[0],y=pmax[1]-pmin[1];
    if(!((fabsf(x-2)<.02f && fabsf(y-2)<.02f) ||
        (fabsf(x-bb->width)<2 && fabsf(y-bb->height)<2)))
        return rhi_postfx_rejected(d,up,choices,"viewport_extent");
    /* The game draws trunc(trunc(size*scale)/scale) pixels: at a Screen Percentage
     * that does not divide the display evenly the quad ends up to one source texel
     * and one pixel before the right and bottom edges. */
    float ux=hi[0]-lo[0],uy=hi[1]-lo[1];
    if(!(ux>0) || !(uy>0))return rhi_postfx_rejected(d,up,choices,"viewport_extent");
    float short_x=2.f*(1.f/ux+1.f)/bb->width,short_y=2.f*(1.f/uy+1.f)/bb->height;
    if(pmin[0]<-1.f-1.f/bb->width-.00001f || pmin[0]>-1.f ||
        pmax[0]<1.f-1.f/bb->width-short_x || pmax[0]>1.f ||
        pmin[1]<-1.f || pmin[1]>-1.f+1.f/bb->height+short_y ||
        pmax[1]<1.f || pmax[1]>1.f+1.f/bb->height+.00001f)
        return rhi_postfx_rejected(d,up,choices,"geometry");
    double iw=roundf((hi[0]-lo[0])*tex->width),ih=roundf((hi[1]-lo[1])*tex->height);
    if (!bb->width || !bb->height || iw<bb->width/4 || ih<bb->height/4 || iw>bb->width || ih>bb->height ||
        iw<1 || ih<1 || lo[0]<-.01f || lo[1]<-.01f || hi[0]>1.01f || hi[1]>1.01f)
        return rhi_postfx_rejected(d,up,choices,"viewport_extent");
    *plan=(RhiPostfxPlan){bb->width,bb->height,(uint32_t)iw,(uint32_t)ih,choices,1,{3},s->ss[0][11],s->rs[194],(d3d_texture *)tex,(d3d_surface *)bb};
    if (!(choices&5)) {plan->input_w=plan->width;plan->input_h=plan->height;}
    if (choices&2) plan->pass[plan->count++]=2;
    if (choices&1) {plan->pass[plan->count++]=0;plan->pass[plan->count++]=1;}
    if (choices&4) plan->pass[plan->count++]=4;
    /* Scissor remains in absolute capture coordinates when the viewport shrinks.
     * Require coverage of both the capture and the final full-frame output. */
    if(s->rs[174] && (s->scissor[0] || s->scissor[1] ||
        s->scissor[2]<bb->width || s->scissor[3]<bb->height))
        return rhi_postfx_rejected(d,up,choices,"scissor");
    /* Both triangles must survive the D3D y-down cull convention. */
    const unsigned strip[]={0,1,2,2,1,3};
    for(unsigned t=0;t<2;++t){
        float xy[3][2];
        for(unsigned j=0;j<3;++j){unsigned e=up->draw.primitive==5?strip[t*3+j]:t*3+j;uint32_t k=e;
            if(indices){k=0;memcpy(&k,(const uint8_t *)indices+e*(up->index32?4u:2u),up->index32?4u:2u);}
            if(k>=count)return rhi_postfx_rejected(d,up,choices,"geometry");
            memcpy(xy[j],vertices+(size_t)k*up->stride+pos,8);}
        float area=(xy[1][0]-xy[0][0])*(xy[2][1]-xy[0][1])-(xy[1][1]-xy[0][1])*(xy[2][0]-xy[0][0]);
        if(s->rs[22]<1 || s->rs[22]>3 || (s->rs[22]==2 && area<0) || (s->rs[22]==3 && area>0))
            return rhi_postfx_rejected(d,up,choices,"cull");
    }
    if(require_rectangle && !rhi_postfx_rectangle(up,vertices,indices,pos,pmin,pmax))
        return rhi_postfx_rejected(d,up,choices,"geometry");
    return 1;
}
static int rhi_postfx_plan(const d3d_device *d,const RhiUPRecord *up,uint32_t bytes,unsigned choices,RhiPostfxPlan *plan)
{
    return rhi_postfx_plan_checked(d,up,bytes,choices,plan,1);
}

typedef struct {unsigned shader,source,target;uint32_t w,h,iw,ih;} RhiPostfxPass;
/* Resource 3 denotes the original scene source / output attachment. This one
 * descriptor function drives execution and the comparison of effective queues. */
static RhiPostfxPass rhi_postfx_descriptor(const RhiPostfxPlan *p,unsigned n)
{
    unsigned shader=p->pass[n];int small=shader==2 || shader==3;
    return (RhiPostfxPass){shader,shader==3?3:shader==1?2:shader==2?0:(p->choices&2?1:0),
        shader==3?0:shader==1 || shader==4?3:shader==2?(p->choices&5?1:3):2,
        small?p->input_w:p->width,small?p->input_h:p->height,
        shader==1?p->width:p->input_w,shader==1?p->height:p->input_h};
}
static struct {
    d3d_texture *texture[3];
    d3d_surface_rt surface[3];
    uint32_t width,height,input_w,input_h;
    int frame_done;
} rhi_fx;
static void rhi_postfx_release_targets(void *unused)
{
    (void)unused;
    for (unsigned i=0;i<3;++i) if (rhi_fx.texture[i]) {
        d3d_texture *t=rhi_fx.texture[i];
        d3d_surface *s=&rhi_fx.surface[i].s;
        d3d_gl_forget_surface(s);
        if (d3d_vk_active) {d3d_vk_surface_free(s);d3d_vk_texture_free(t);}
        if (t->gl) {d3d_gl_forget_texture(t->gl);glDeleteTextures(1,&t->gl);}
        free(t->surfaces);free(t);
    }
    memset(&rhi_fx,0,sizeof rhi_fx);
}
static void rhi_postfx_next_frame(void *unused) {(void)unused;rhi_fx.frame_done=0;}
void rhi_postfx_present(uint32_t device)
{
    (void)device;
    if (rhi_postfx_lifecycle_active && rhi_postfx_frame_pending) {
        rhi_postfx_frame_pending=0;
        d3d_rt_call(rhi_postfx_next_frame,NULL,0);
    }
}
void rhi_postfx_reset(uint32_t device)
{
    (void)device;
    if (rhi_postfx_lifecycle_active) {
        rhi_postfx_frame_pending=0;
        d3d_rt_call(rhi_postfx_release_targets,NULL,0);
    }
}
static int rhi_postfx_targets(d3d_device *d,const RhiPostfxPlan *p)
{
    if (rhi_fx.texture[2] && rhi_fx.width==p->width && rhi_fx.height==p->height &&
        rhi_fx.input_w==p->input_w && rhi_fx.input_h==p->input_h) return 1;
    rhi_postfx_release_targets(NULL);
    rhi_fx.width=p->width;rhi_fx.height=p->height;rhi_fx.input_w=p->input_w;rhi_fx.input_h=p->input_h;
    for (unsigned i=0;i<3;++i) {
        uint32_t w=i==2?p->width:p->input_w,h=i==2?p->height:p->input_h;
        d3d_texture *t=d3d_texture_new(d,3,w,h,1,1,1,21,0);
        if (!t) {rhi_postfx_release_targets(NULL);return 0;}
        rhi_fx.texture[i]=t;
        rhi_fx.surface[i].s=(d3d_surface){.dev=d,.width=w,.height=h,.format=21,.usage=1,.fmt=t->fmt,.container=t};
    }
    return 1;
}
/* Save only the fields this scope mutates, with borrowed resource lifetimes
 * protected by the surrounding ordered draw record. No full state snapshot. */
static const unsigned rhi_fx_rs[]={7,27,15,52,174,168,194,22};
typedef struct {
    uint32_t raster[8],sampler[14],viewport[4],fvf;
    float range[2],constants[5][4];
    void *texture,*decl,*vs,*ps;
    d3d_surface *target,*depth;
} RhiPostfxSaved;
static void rhi_postfx_save(d3d_device *d,RhiPostfxSaved *v)
{
    for(unsigned i=0;i<8;++i)v->raster[i]=d->st.rs[rhi_fx_rs[i]];
    memcpy(v->sampler,d->st.ss[0],sizeof v->sampler);
    memcpy(v->viewport,d->st.viewport,sizeof v->viewport);memcpy(v->range,d->st.viewport_z,sizeof v->range);
    memcpy(v->constants,d->st.ps_f,sizeof v->constants);
    v->texture=d->st.textures[0];v->decl=d->st.decl;v->vs=d->st.vs;v->ps=d->st.ps;v->fvf=d->st.fvf;
    v->target=d->rt[0];v->depth=d->ds;
}
static void rhi_postfx_invalidate(d3d_device *d)
{
    d->fbo_dirty=1;rhi_gles_retire_state();
}
static void rhi_postfx_restore(d3d_device *d,const RhiPostfxSaved *v)
{
    for(unsigned i=0;i<8;++i)d->st.rs[rhi_fx_rs[i]]=v->raster[i];
    memcpy(d->st.ss[0],v->sampler,sizeof v->sampler);
    memcpy(d->st.viewport,v->viewport,sizeof v->viewport);memcpy(d->st.viewport_z,v->range,sizeof v->range);
    rhi_constants_write(d->constants,3,0,5,v->constants,RHI_CONSTANT_MIRROR);
    d->st.textures[0]=v->texture;d->st.decl=v->decl;d->st.vs=v->vs;d->st.ps=v->ps;d->st.fvf=v->fvf;
    d->rt[0]=v->target;d->ds=v->depth;rhi_postfx_invalidate(d);
}
static int rhi_postfx_emit(d3d_device *d,const RhiUPRecord *up,uint32_t bytes)
{
    return d3d_vk_active?rhi_vk_draw_up_record(d,up,bytes):rhi_gles_draw_up_record(d,up,bytes);
}
static int rhi_postfx_pass(d3d_device *d,d3d_texture *source,d3d_surface *target,unsigned shader,
    uint32_t w,uint32_t h,uint32_t iw,uint32_t ih)
{
    /* Same POSITIONT quad as the legacy kernel. GLES generates its native
     * screen stage; Vulkan selects the existing explicit screen SM3 stage. */
    static d3d_decl decl={.count=2,.elements={{0,0,3,0,9,0},{0,16,1,0,5,0}},.fvf=0x104};
    struct {RhiUPRecord up;float vertices[24];} record={
        .up={{5,2,0,0,0,4,RHI_DRAW_UP_BIT,0},24,96,0,0},
        .vertices={-.5f,-.5f,0,1,0,0,(float)w-.5f,-.5f,0,1,1,0,
            -.5f,(float)h-.5f,0,1,0,1,(float)w-.5f,(float)h-.5f,0,1,1,1}};
    float constants[20]={
        (float)iw/w,(float)ih/h,.5f*iw/w-.5f,.5f*ih/h-.5f,
        1.f/iw,1.f/ih,1.f/iw,-1.f/ih,-1.f/iw,2.f/ih,1.f/iw,2.f/ih,0,4.f/ih,0,0,
        (float)iw,(float)ih,1.f/iw,1.f/ih};
    if(shader==1)constants[0]=.5f;
    d->rt[0]=target;d->st.textures[0]=source;d->st.decl=&decl;d->st.vs=NULL;d->st.ps=rhi_postfx_shader(shader);d->st.fvf=0x104;
    d->st.viewport[2]=w;d->st.viewport[3]=h;
    /* SGSR1 starts from the bilinear sample; the other kernels read texel centers. */
    d->st.ss[0][5]=d->st.ss[0][6]=shader==4?2:1;
    rhi_constants_write(d->constants,3,0,5,constants,RHI_CONSTANT_MIRROR);
    rhi_postfx_invalidate(d);
    return rhi_postfx_emit(d,&record.up,sizeof record);
}
/* A quad that ends before the edges would leave stale texels in the capture, which
 * is as small as the scene: return a copy that reaches the edges (the caller frees
 * it), or NULL when the original already does. The plan has proven the rectangle. */
static int rhi_postfx_full_quad(const d3d_device *d,const RhiUPRecord *up,uint32_t bytes,RhiUPRecord **full)
{
    const d3d_decl *decl=d->st.decl;const uint8_t *vertices;const void *indices;uint32_t pos=0;
    *full=NULL;
    if(!rhi_up_decode(up,bytes,&vertices,&indices))return 0;
    for(int i=0;i<decl->count;++i){const d3d_vertex_element *e=&decl->elements[i];
        if(!e->stream && e->type==3 && !e->usage && !e->usage_index)pos=e->offset;}
    float right=-INFINITY,bottom=INFINITY,p[2];
    for(uint32_t i=0;i<up->draw.num_vertices;++i){memcpy(p,vertices+(size_t)i*up->stride+pos,8);
        right=fmaxf(right,p[0]);bottom=fminf(bottom,p[1]);}
    float edge_x=1.f-1.f/d->backbuffer->width,edge_y=-1.f+1.f/d->backbuffer->height;
    if(right>=edge_x && bottom<=edge_y)return 1;
    RhiUPRecord *copy=malloc(bytes);if(!copy)return 0;
    memcpy(copy,up,bytes);uint8_t *out=(uint8_t *)(copy+1);
    for(uint32_t i=0;i<up->draw.num_vertices;++i){uint8_t *v=out+(size_t)i*up->stride+pos;memcpy(p,v,8);
        if(right<edge_x && right-p[0]<1)p[0]=edge_x;
        if(bottom>edge_y && p[1]-bottom<1)p[1]=edge_y;
        memcpy(v,p,8);}
    *full=copy;return 1;
}
int rhi_postfx_draw_record(d3d_device *d,const RhiUPRecord *up,uint32_t bytes,unsigned choices)
{
    RhiPostfxPlan plan;
    if(rhi_fx.frame_done || !rhi_postfx_plan(d,up,bytes,choices,&plan))return 0;
    for(unsigned i=1;i<plan.count;++i)if(!rhi_postfx_shader(plan.pass[i]))return 0;
    if(!rhi_postfx_targets(d,&plan))return 0;
    RhiPostfxPass capture=rhi_postfx_descriptor(&plan,0);
    if(capture.shader!=3 || capture.source!=3 || capture.target>=3)return 0;
    RhiUPRecord *full;if(!rhi_postfx_full_quad(d,up,bytes,&full))return 0;
    RhiPostfxSaved saved;rhi_postfx_save(d,&saved);
    d->ds=NULL;d->rt[0]=&rhi_fx.surface[capture.target].s;
    d->st.viewport[2]=capture.w;d->st.viewport[3]=capture.h;
    d->st.viewport_z[0]=0;d->st.viewport_z[1]=1;
    rhi_postfx_invalidate(d);
    int ok=rhi_postfx_emit(d,full?full:up,bytes); /* original scene, original shaders/sRGB/alpha */
    free(full);
    d->st.rs[7]=d->st.rs[27]=d->st.rs[15]=d->st.rs[52]=d->st.rs[174]=d->st.rs[194]=0;
    d->st.rs[168]=15;d->st.rs[22]=1;
    d->st.ss[0][1]=d->st.ss[0][2]=3;d->st.ss[0][5]=d->st.ss[0][6]=1;d->st.ss[0][11]=0;
    for(unsigned n=1;ok && n<plan.count;++n){
        RhiPostfxPass pass=rhi_postfx_descriptor(&plan,n);
        ok=rhi_postfx_pass(d,rhi_fx.texture[pass.source],pass.target==3?saved.target:&rhi_fx.surface[pass.target].s,
            pass.shader,pass.w,pass.h,pass.iw,pass.ih);
    }
    rhi_postfx_restore(d,&saved);
    /* As in the legacy failure path, redraw the original composite to the
     * restored destination if any offscreen pass failed. Never lose the HUD
     * state or continue presenting a partially filtered scene. */
    if(!ok)return 0;
    rhi_fx.frame_done=1;
    static uint32_t logged[3];
    if(logged[0]!=plan.input_w || logged[1]!=plan.input_h || logged[2]!=choices){
        logged[0]=plan.input_w;logged[1]=plan.input_h;logged[2]=choices;
        void_log("[postfx] %s%s%s: scene %ux%u, output %ux%u",choices&2?"FXAA":"",(choices&2) && (choices&5)?" + ":"",
            choices&4?"SGSR 1":choices&1?"FSR 1":"",plan.input_w,plan.input_h,plan.width,plan.height);
    }
    rhi_postfx_event(RHI_POSTFX_SCENE,1);rhi_postfx_event(RHI_POSTFX_PASSES,plan.count);
    return 1;
}
static uint64_t rhi_postfx_geometry_hash(uint32_t primitive,uint32_t primitives,uint32_t stride,
    uint32_t vb,uint32_t ib,int index32,const void *vertices,const void *indices)
{
    uint32_t words[]={primitive,primitives,stride,vb,ib,ib?!!index32:0};
    const void *parts[]={words,vertices,indices};size_t sizes[]={sizeof words,vb,ib};
    uint64_t hash=UINT64_C(14695981039346656037);
    for(unsigned i=0;i<3;++i)for(size_t j=0;j<sizes[i];++j)hash=(hash^((const uint8_t *)parts[i])[j])*UINT64_C(1099511628211);
    return hash;
}
/* Mode 2 runs only the original. Candidate decoding owns its geometry and
 * compares each actually issued legacy pass, dimensions, order and decision. */
static struct {RhiPostfxPlan plan;RhiPostfxSaved saved;d3d_device *device;
    void *textures[3],*surfaces[3],*shaders[RHI_POSTFX_SHADERS];uint64_t geometry;unsigned observed;int active,expected,difference,mismatch,resources;} rhi_fx_qa;
/* An independent area deficit can justify only the known partial/degenerate
 * legacy bbox false positive. A failed native proof alone is never evidence. */
static int rhi_postfx_partial(const d3d_device *d,const RhiUPRecord *up,uint32_t bytes,unsigned choices)
{
    RhiPostfxPlan checked;
    if(!rhi_postfx_plan_checked(d,up,bytes,choices,&checked,0))return 0;
    const uint8_t *v;const void *indices;if(!rhi_up_decode(up,bytes,&v,&indices))return 0;
    const d3d_decl *decl=d->st.decl;
    uint32_t pos=0;for(int i=0;i<decl->count;++i){const d3d_vertex_element *e=&decl->elements[i];
        if(!e->stream && e->type==3 && !e->usage && !e->usage_index)pos=e->offset;}
    float area=0,lo[2]={INFINITY,INFINITY},hi[2]={-INFINITY,-INFINITY};
    const unsigned strip[]={0,1,2,2,1,3};
    for(unsigned t=0;t<2;++t){float p[3][2];for(unsigned j=0;j<3;++j){uint32_t e=up->draw.primitive==5?strip[t*3+j]:t*3+j,k=e;
        if(indices){k=0;memcpy(&k,(const uint8_t *)indices+e*(up->index32?4u:2u),up->index32?4u:2u);}
        if(k>=up->draw.num_vertices)return 0;
        memcpy(p[j],v+(size_t)k*up->stride+pos,8);
        for(unsigned axis=0;axis<2;++axis){lo[axis]=fminf(lo[axis],p[j][axis]);hi[axis]=fmaxf(hi[axis],p[j][axis]);}}
        area+=fabsf((p[1][0]-p[0][0])*(p[2][1]-p[0][1])-(p[1][1]-p[0][1])*(p[2][0]-p[0][0]))*.5f;}
    float bounds=(hi[0]-lo[0])*(hi[1]-lo[1]);
    return bounds>0 && area<bounds-fmaxf(.0001f,bounds*.0001f);
}
void rhi_postfx_legacy_begin(uint32_t device,unsigned slot,const uint32_t *args,unsigned choices,int blocked)
{
    if(rhi_fx_qa.active)return;
    memset(&rhi_fx_qa,0,sizeof rhi_fx_qa);rhi_fx_qa.active=1;
    d3d_device *d=void_com_host(device);
    rhi_fx_qa.device=d;
    if(d)rhi_postfx_save(d,&rhi_fx_qa.saved);
    if(blocked)return;
    int indexed=slot==84;
    RhiDrawRecord a={args[0],args[indexed?3:1],0,indexed?args[1]:0,0,indexed?args[2]:0,indexed?RHI_DRAW_INDEXED_BIT:0,0};
    uint32_t data=args[indexed?6:2],stride=args[indexed?7:3],indices=indexed?args[4]:0;
    RhiUPSpan span;int index32=indexed && args[5]==102;
    if(!d || !rhi_up_guest_span(&a,data,stride,indices,index32,&span))return;
    if(a.primitives!=2 || (a.primitive!=4 && a.primitive!=5) || !stride ||
        span.vertex_bytes/stride<4 || span.vertex_bytes/stride>6)return;
    RhiUPRecord *up=malloc(span.bytes);
    if(!up){rhi_fx_qa.mismatch=1;return;}
    rhi_up_pack(up,&a,data,stride,indices,index32,&span);
    const uint8_t *v;const void *ib;
    if(rhi_up_decode(up,span.bytes,&v,&ib))rhi_fx_qa.geometry=rhi_postfx_geometry_hash(up->draw.primitive,up->draw.primitives,
        up->stride,up->vertex_bytes,up->index_bytes,up->index32,v,ib);
    rhi_fx_qa.expected=rhi_postfx_plan(d,up,span.bytes,choices,&rhi_fx_qa.plan);
    rhi_fx_qa.difference=!rhi_fx_qa.expected && rhi_postfx_partial(d,up,span.bytes,choices);
    if(!rhi_up_compat(d,&a,data,stride,&span))rhi_fx_qa.expected=rhi_fx_qa.difference=0;
    free(up);
}
void rhi_postfx_legacy_scene(uint32_t texture,uint32_t target,uint32_t read,uint32_t write)
{
    if(!rhi_fx_qa.active)return;
    if(!(rhi_fx_qa.expected || rhi_fx_qa.difference) || rhi_fx_qa.plan.source!=void_com_host(texture) ||
        rhi_fx_qa.plan.target!=void_com_host(target) || rhi_fx_qa.plan.srgb_read!=read ||
        rhi_fx_qa.plan.srgb_write!=write)rhi_fx_qa.mismatch=1;
}
void rhi_postfx_legacy_resources(const uint32_t *textures,const uint32_t *surfaces,const uint32_t *shaders)
{
    if(!rhi_fx_qa.active)return;
    rhi_fx_qa.resources=1;
    for(unsigned i=0;i<3;++i){rhi_fx_qa.textures[i]=void_com_host(textures[i]);
        rhi_fx_qa.surfaces[i]=void_com_host(surfaces[i]);
        if(!rhi_fx_qa.textures[i] || !rhi_fx_qa.surfaces[i])rhi_fx_qa.mismatch=1;}
    for(unsigned i=0;i<RHI_POSTFX_SHADERS;++i){
        if(i==3)continue;
        rhi_fx_qa.shaders[i]=void_com_host(shaders[i]);if(!rhi_fx_qa.shaders[i])rhi_fx_qa.mismatch=1;}
}
/* Observe queue-owned UP bytes and the state actually captured for that draw,
 * before publication. No requested-pass callback or second execution. */
void rhi_postfx_observe_enqueue(d3d_device *d,uint32_t primitive,uint32_t primitives,
    uint32_t vertices,uint32_t stride,uint32_t vertex_bytes,uint32_t index_bytes,
    int index32,const void *data,const void *indices)
{
    if(!rhi_fx_qa.active)return;
    const RhiPostfxPlan *p=&rhi_fx_qa.plan;unsigned n=rhi_fx_qa.observed++;
    if(!(rhi_fx_qa.expected || rhi_fx_qa.difference) || !rhi_fx_qa.resources || n>=p->count){rhi_fx_qa.mismatch=1;return;}
    if(!n && rhi_fx_qa.geometry!=rhi_postfx_geometry_hash(primitive,primitives,stride,vertex_bytes,index_bytes,index32,data,indices))rhi_fx_qa.mismatch=1;
    RhiPostfxPass pass=rhi_postfx_descriptor(p,n);
    void *source=pass.source==3?(void *)p->source:rhi_fx_qa.textures[pass.source];
    void *target=pass.target==3?(void *)p->target:rhi_fx_qa.surfaces[pass.target];
    void *shader=pass.shader==3?rhi_fx_qa.saved.ps:rhi_fx_qa.shaders[pass.shader];
    if(d->st.textures[0]!=source || d->rt[0]!=target || d->st.ps!=shader ||
        d->st.viewport[0] || d->st.viewport[1] || d->st.viewport[2]!=pass.w || d->st.viewport[3]!=pass.h ||
        d->st.ss[0][11]!=(n?0:p->srgb_read) || d->st.rs[194]!=(n?0:p->srgb_write) ||
        primitives!=2 || (primitive!=4 && primitive!=5) || !stride || vertices<4 ||
        vertex_bytes/stride<vertices || (n && (primitive!=5 || vertices!=4 || stride!=24 || index_bytes)))rhi_fx_qa.mismatch=1;
    if(n){
        float c[20]={(float)pass.iw/pass.w,(float)pass.ih/pass.h,.5f*pass.iw/pass.w-.5f,.5f*pass.ih/pass.h-.5f,
            1.f/pass.iw,1.f/pass.ih,1.f/pass.iw,-1.f/pass.ih,-1.f/pass.iw,2.f/pass.ih,1.f/pass.iw,2.f/pass.ih,
            0,4.f/pass.ih,0,0,(float)pass.iw,(float)pass.ih,1.f/pass.iw,1.f/pass.ih};
        if(pass.shader==1)c[0]=.5f;
        if(memcmp(c,d->st.ps_f,sizeof c))rhi_fx_qa.mismatch=1;
    }
}
/* A second, ordered check sees the actual render mirror after this draw.
 * It verifies publication/sync, rather than trusting producer setter success.
 * Only mode 2 queues this small receipt; no extra draw, fence or drain. */
static void rhi_postfx_check_enqueued(void *payload)
{
    const RhiPostfxSaved *expected=payload;RhiPostfxSaved actual={0};
    rhi_postfx_save(RDEV,&actual);
    if(memcmp(expected,&actual,sizeof actual))rhi_postfx_event(RHI_POSTFX_MISMATCH,1);
}
void rhi_postfx_validate_enqueued(d3d_device *d)
{
    if(!rhi_fx_qa.active)return;
    RhiPostfxSaved expected={0};rhi_postfx_save(d,&expected);
    d3d_rt_call(rhi_postfx_check_enqueued,&expected,sizeof expected);
}
void rhi_postfx_legacy_end(int handled)
{
    if(!rhi_fx_qa.active)return;
    RhiPostfxSaved actual={0};
    if(rhi_fx_qa.device){
        rhi_postfx_save(rhi_fx_qa.device,&actual);
        if(memcmp(&actual,&rhi_fx_qa.saved,sizeof actual))rhi_fx_qa.mismatch=1;
    }
    rhi_postfx_event(RHI_POSTFX_COMPARE,1);
    int legacy_expected=rhi_fx_qa.expected || rhi_fx_qa.difference;
    int mismatch=rhi_fx_qa.mismatch || !!handled!=legacy_expected ||
        rhi_fx_qa.observed!=(legacy_expected?rhi_fx_qa.plan.count:0);
    if(!mismatch && rhi_fx_qa.difference)rhi_postfx_event(RHI_POSTFX_EXPECTED,1);
    if(mismatch)rhi_postfx_event(RHI_POSTFX_MISMATCH,1);
    rhi_fx_qa.active=0;
}
