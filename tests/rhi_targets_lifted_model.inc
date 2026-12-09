/* Independent host model of generated guest constructors and W12 thunks.
 * Offsets: functions_0692.c:170-191 (0158B990), functions_0693.c:7105-7127
 * (01594430), 7207-7222 (015944C0), 7395-7401 / 7555-7562 / 8097-8102 /
 * 8277-8283 (constructor arguments), 7741-7782 (standalone MS argument).
 * No native wrapper builder or creation-description helper is used here. */
static void lifted_owned_destroy(void)
{
    uint32_t sp=g_esp,base=g_ecx;
    void_com_release(host_or_null(MEM32(base+8)));
    void_gfree(base);rhi_return(sp,4,base);
}
static void lifted_create(int cube)
{
    ++original_creates;
    uint32_t sp=g_esp,out=ARG(0),w=ARG(1),h=cube?w:ARG(2),flags=ARG(5);
    uint32_t format=ARG(cube?2:3)&255,resolve=ARG(cube?3:4),src=resolve?resolve-12:0;
    uint32_t df=MEM32(0x1d19f40+36*format),usage=(format==11 || format==12 || format==13 || format==20)?2:1;
    uint32_t face=cube && ARG(4)>=1 && ARG(4)<=5?ARG(4):0,owned=0;
    d3d_surface *s;
    if(src && !(flags&1)) {
        d3d_texture *t=host_or_null(MEM32(src+8));
        s=host_or_null(d3d_texture_surface(t,face,0));void_com_addref(d3d_surface_owner(s));
    } else if(src) {
        d3d_texture *t=d3d_texture_new(&device,3,w,h,1,1,usage,df,0);
        owned=void_galloc(16);uint32_t table=void_galloc(4);
        MEM32(table)=void_thunk(lifted_owned_destroy,strdup("lifted"));
        MEM32(owned)=table;MEM32(owned+4)=1;MEM32(owned+8)=t->com.guest;MEM32(owned+12)=0;
        s=host_or_null(d3d_texture_surface(t,0,0));void_com_addref(d3d_surface_owner(s));
    } else s=d3d_surface_new(&device,w,h,df,usage,0,usage==1?flags&2:0);
    uint32_t base=void_galloc(28);memset(GPTR(base),0,28);
    MEM32(base)=0x1ba894c;MEM32(base+4)=1;MEM32(base+8)=s->com.guest;
    MEM32(base+12)=cube?0:src;MEM32(base+16)=cube?src:0;
    MEM32(base+20)=owned?owned:cube?0:src;MEM32(base+24)=cube && !owned?src:0;
    for(unsigned i=12;i<=24;i+=4)if(MEM32(base+i) && MEM32(base+i)!=owned)++MEM32(MEM32(base+i)+4);
    if(fault==10)MEM32(base+24)^=4;
    if(fault==11)++s->face;
    if(fault==12)++s->multisample;
    if(fault==13)++MEM32(base+4);
    if(fault==17 && src)++MEM32(src+4);
    if(fault==18)++s->width;
    if(fault==19)++s->format;
    if(fault==20)++s->usage;
    if(fault==21)++s->pool;
    if(fault==22 && owned)++owned_texture.levels;
    if(fault==23 && owned)++owned_texture.com.refs;
    if(fault==24 && owned)++MEM32(owned+4);
    MEM32(out)=base+12;rhi_return(sp,28,fault==14?out+4:out);
}
void sub_01594550(void) { lifted_create(0); }
void sub_01594A10(void) { lifted_create(1); }
/* functions_0692.c:465-494 deleting entry and 4670-4776 W12 operations. */
void sub_0158BBD0(void)
{
    uint32_t sp=g_esp,base=g_ecx;
    for(unsigned i=12;i<=24;i+=4) {
        uint32_t child=MEM32(base+i);
        if(child && !--MEM32(child+4)) {
            g_ecx=child;g_esp=sp-8;MEM32(g_esp)=RECOMP_RETADDR;MEM32(g_esp+4)=1;
            void_dispatch_find(MEM32(MEM32(child)))();
        }
    }
    void_com_release(d3d_surface_owner(host_or_null(MEM32(base+8))));
    void_gfree(base);rhi_return(sp,4,base);
}
void sub_0158D450(void)
{ ++original_refs;uint32_t ref=ARG(0);MEM32(ref-8)+=fault==15?2:1;rhi_return(g_esp,4,fault==14?ref+4:ref); }
void sub_0158D470(void)
{
    ++original_refs;uint32_t ref=ARG(0),sp=g_esp;
    if(--MEM32(ref-8) || fault==16)rhi_return(sp,4,fault==16?ref-12:ref);
    else { g_ecx=ref-12;ARG(0)=1;rhi_target_destroy(); }
}
void sub_0158D4A0(void)
{
    ++original_refs;uint32_t ref=ARG(0),sp=g_esp,count=MEM32(ref-8);
    if(!count) { g_ecx=ref-12;ARG(0)=1;rhi_target_destroy(); }
    rhi_return(sp,4,count);
}
