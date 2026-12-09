/* Complete guest-state comparisons against canonical lifted VM bodies. */
#include "host.h"
#include <assert.h>
#include <sys/mman.h>
#include <windows.h>

extern void oracle_00BD3830(void), oracle_00BD3AC0(void), oracle_00BD4440(void), oracle_00BD4480(void);
extern void fixture_reset_mode(void);
extern unsigned long long fixture_checks(void), fixture_mismatches(void);
extern void fixture_corrupt_opcode(unsigned, recomp_func_t);
extern void sub_00BC0850(void),sub_00BC0880(void),sub_00BC0890(void),sub_00BC08A0(void),sub_00BC08B0(void),sub_00BC08C0(void);
static uint32_t literal_vas[]={0xBC0850,0xBC0880,0xBC0890,0xBC08A0,0xBC08B0,0xBC08C0};
static recomp_func_t literal_fns[]={sub_00BC0850,sub_00BC0880,sub_00BC0890,sub_00BC08A0,sub_00BC08B0,sub_00BC08C0};
recomp_ehframe_t *g_eh_frames;
uint32_t g_eh_obj, g_eh_info;
enum { arena=0x100000, arena_size=0x40000, globals=0x1D00000, globals_size=0x100000,
       object=arena+0x100, vtable=arena+0x300, frame=arena+0x500, function=arena+0x700,
       props=arena+0x1000, prop_class=arena+0x5000, code=arena+0x6000, script=arena+0x8000,
       result=arena+0xA000, state=arena+0xB000, stack=arena+0x30000,
       remote_va=0xF0000100u, native_va=0xF0000200u, first_opcode=0xF0010000u };
static uint8_t before[arena_size+globals_size], expected[arena_size+globals_size];
static unsigned variant, calls, yields, rehook, noisy, comparisons;
static unsigned mismatch_logs;
static uint32_t trace, rng=0x6837A05Du;
void void_guest_terrain_init(void) {} /* Terrain has its own canonical-body fixture. */
void void_ui_hud_guest_hot_bind(void_fn virtual_entry,void_fn final_entry)
{
    assert(virtual_entry==void_dispatch_find(0xBD4440));
    assert(final_entry==void_dispatch_find(0xBD4480));
}
const char *void_data_dir(void) { return "."; }
void void_log(const char *fmt, ...)
{
    if(strstr(fmt,"mismatch at"))++mismatch_logs;
    if (!noisy) return;
    va_list ap;va_start(ap,fmt);vfprintf(stderr,fmt,ap);va_end(ap);fputc('\n',stderr);
}
_Noreturn void void_fatal(const char *fmt, ...)
{
    va_list ap;va_start(ap,fmt);vfprintf(stderr,fmt,ap);va_end(ap);abort();
}
static uint32_t random32(void) { rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng; }
static void record(void)
{
    trace=(trace^g_eax)*16777619u;trace=(trace^g_ecx)*16777619u;
    trace=(trace^g_edx)*16777619u;trace=(trace^g_esp)*16777619u;
    trace=(trace^g_flag_a)*16777619u;trace=(trace^g_flag_b)*16777619u;
    trace=(trace^g_flag_k)*16777619u;trace=(trace^g_flag_cf)*16777619u;
    for (unsigned i=0;i<32;i+=4) trace=(trace^MEM32(g_esp+i))*16777619u;
}
static void opcode_b(void);
static void opcode(void)
{
    record();++calls;
    const uint32_t f=MEM32(g_esp+4), out=MEM32(g_esp+8), pc=MEM32(f+12);
    const uint32_t token=MEM8(pc-1);
    if (out) MEM32(out)=0x91000000u+token;
    MEM32(state)=(MEM32(state)^token)*16777619u;
    if (rehook && calls==13) void_dispatch_add(first_opcode+0x70*16u,opcode_b);
    g_eax=token*17u;g_edx=token*31u;
    g_flag_k=FK_TEST;g_flag_a=g_flag_b=token;g_flag_cf=0;
    g_esp+=12;
}
static void opcode_b(void) { opcode();MEM32(state)^=0xABCDEF01u; }
static void remote(void) { record();g_eax=variant%7==1;g_esp+=16; }
static void native_call(void)
{
    record();++MEM32(state+4);
    const uint32_t out=MEM32(g_esp+8);
    if (out) MEM32(out)=0xA55A;
    g_eax=0x55AA;g_esp+=12;
}
static void on_yield(void) { ++yields;record(); }
recomp_func_t void_resolve(uint32_t va)
{
    recomp_func_t fn=void_dispatch_find(va);
    if (!fn) void_fatal("unresolved %08X\n",va);
    return fn;
}
void sub_01288EF2(void) { g_esp+=4; } /* Security cookie boundary. */
void sub_01288FD4(void) { uint32_t p=ARG(0),v=ARG(1),n=ARG(2);if(n)memset(GPTR(p),v,n);g_esp+=4; }
void sub_01289640(void) { unsigned n=g_ecx&63u;uint64_t v=((uint64_t)g_edx<<32)|g_eax;v<<=n;g_eax=(uint32_t)v;g_edx=(uint32_t)(v>>32);g_esp+=4; }
void sub_00B778E0(void) { g_eax=0;g_esp+=4; }
void sub_00B81E70(void) { MEM32(g_ecx)=300;MEM32(g_ecx+4)=0;g_eax=g_ecx;g_esp+=16; }
void sub_00404A00(void) { g_esp+=4; }
void sub_004055A0(void) { void_fatal("unexpected allocator\n"); }
void sub_00B4F1F0(void) { void_fatal("unexpected growth\n"); }
void sub_00B541F0(void) { record();g_esp+=4; }
void sub_00B54280(void) { record();g_esp+=4; }
void sub_00BD0AC0(void) { g_eax=ARG(0);MEM32(g_eax+4)=0;g_esp+=8; }
void sub_00BD7BF0(void) { MEM32(ARG(0))=0;g_esp+=8; }
void sub_0043B720(void) { g_esp+=8; }
void sub_00BCA2E0(void) { record();g_eax=0xCA2E0;g_esp+=16; }
void sub_00B86460(void) { record();g_eax=function;g_esp+=16; }
void sub_00BD3830(void) { oracle_00BD3830(); }
void sub_00BD3AC0(void) { oracle_00BD3AC0(); }
void sub_00BD4440(void) { oracle_00BD4440(); }
void sub_00BD4480(void) { oracle_00BD4480(); }
static void snapshot(uint8_t *p) { memcpy(p,GPTR(arena),arena_size);memcpy(p+arena_size,GPTR(globals),globals_size); }
static void restore(const uint8_t *p) { memcpy(GPTR(arena),p,arena_size);memcpy(GPTR(globals),p+arena_size,globals_size); }
static void callbacks_reset(void)
{
    calls=yields=trace=0;
    void_dispatch_add(first_opcode+0x70*16u,opcode);
}
static void select_mode(int mode)
{
    FILE *f=fopen("guest-hot","wb");assert(f);fputc('0'+mode,f);fclose(f);fixture_reset_mode();
}
static unsigned make_code(uint32_t where,unsigned count,uint32_t seed)
{
    unsigned n=0;
    for (;n<count;++n) MEM8(where+n)=(uint8_t)(seed>=240?0x60+n%6:0x50+(seed+n*37u)%160);
    return n;
}
static void setup(unsigned entry,unsigned n)
{
    variant=n;
    memset(GPTR(arena),0,arena_size);memset(GPTR(globals),0,globals_size);
    memset(GPTR(stack-0x6000),n&255,0x6000);
    for(unsigned i=0;i<256;++i)MEM32(0x1DE6740+i*4u)=first_opcode+i*16u;
    for(unsigned i=0;i<6;++i)MEM32(0x1DE6740+(0x60+i)*4u)=literal_vas[i];
    g_fs_base=arena+0xE000;MEM32(g_fs_base)=0x12345678;
    MEM32(0x1D324E0)=0xE5473091;
    MEM32(object)=vtable;MEM32(vtable+0xF8)=remote_va;
    MEM32(function+0xAC)=native_va;
    MEM32(frame+4)=function;MEM32(frame+8)=object;
    MEM32(frame+12)=code;MEM32(frame+16)=result+0x400;
    MEM32(function+0x90)=n%9==2?0x20:0;
    MEM32(function+0x2C)=n%11==0?300:0;
    MEM32(function+0x30)=0;
    MEM32(object+0x18)=arena+0xD000;
    MEM32(arena+0xD000+0x20)=0xFFFFFFFFu;
    unsigned length=n%120;
    if(entry==0) {
        unsigned at=make_code(code,length,n);
        MEM8(code+at++)=4;MEM8(code+at++)=0x70;
        if(n%3==0)MEM8(code+at++)=0x41;
        MEM8(code+at)=0;
        if(n%13==0)MEM32(function+4)=UINT32_MAX;
        if(n%11==0){MEM32(object+8)=2;MEM32(object+12)=0x1234;}
        MEM32(stack+4)=frame;MEM32(stack+8)=n%5==0?0:result;
    } else {
        MEM32(function+0x90)=n%17==0?0x400u:n%19==0?0:2;
        if(n%23==0)MEM16(function+0x94)=1;
        const unsigned parameters=n%18;
        MEM32(function+0x50)=parameters*8+32;
        MEM32(function+0x4C)=parameters?props:0;
        MEM32(function+0x54)=script;
        for(unsigned i=0;i<parameters;++i) {
            uint32_t p=props+i*0x100u;
            MEM32(p+0x34)=prop_class;MEM32(p+0x40)=i+1<parameters?p+0x100:0;
            MEM32(p+0x4C)=0x10u+(n%3==0?0x100u:0);
            MEM32(p+0x64)=i*8u;
            MEM8(code+i)=(uint8_t)(0x80+(n+i*37u)%112);
            MEM8(script+i)=(uint8_t)(0x80+(n+i*17u)%112);
        }
        MEM8(code+parameters)=0x16;
        unsigned at=parameters+1;
        if(n%3==0)MEM8(code+at++)=0x41;
        MEM8(code+at)=0;
        unsigned end=make_code(script+parameters,length,n)+parameters;
        MEM8(script+end++)=4;MEM8(script+end++)=0x70;MEM8(script+end)=0;
        MEM32(stack+4)=frame;MEM32(stack+8)=n%5==0?0:result;
        MEM32(stack+12)=function;
        if(entry==2) {MEM32(code)=300;MEM32(code+4)=0;MEM32(frame+12)=code;}
        if(entry==3) {MEM32(code)=function;MEM32(frame+12)=code;}
        /* Bridges consume their name/function before parameter evaluation. */
        if(entry>=2) {
            uint32_t offset=entry==2?8:4;
            memmove(GPTR(code+offset),GPTR(code+0x1000),parameters+2);
            for(unsigned i=0;i<parameters;++i)MEM8(code+offset+i)=(uint8_t)(0x80+(n+i*37u)%112);
            MEM8(code+offset+parameters)=0x16;MEM8(code+offset+parameters+1)=0;
        }
    }
    g_eax=random32();g_ecx=object;g_edx=random32();g_ebx=random32();
    g_esi=random32();g_edi=random32();g_ebp=random32();g_esp=stack;
    g_flag_k=FK_TEST;g_flag_a=g_flag_b=random32();g_flag_cf=0;
    MEM32(stack)=RECOMP_RETADDR;
    g_backedges=n%7==0?RECOMP_YIELD_EVERY-3:0;recomp_yield_hook=on_yield;
}
static void compare_case(unsigned which,unsigned n)
{
    static recomp_func_t originals[]={oracle_00BD3830,oracle_00BD3AC0,oracle_00BD4440,oracle_00BD4480};
    static uint32_t addresses[]={0xBD3830,0xBD3AC0,0xBD4440,0xBD4480};
    setup(which,n);rehook=n%4==0;
    void_regs input={0},oracle={0},actual={0};void_regs_save(&input);snapshot(before);
    callbacks_reset();originals[which]();void_regs_save(&oracle);snapshot(expected);
    unsigned count=calls,yield_count=yields;uint32_t hash=trace;
    for(int mode=0;mode<=2;++mode) {
        restore(before);void_regs_load(&input);callbacks_reset();select_mode(mode);
        void_dispatch_find(addresses[which])();void_regs_save(&actual);
        snapshot(before); /* Compare every guest byte, including dead stack slots. */
        if(memcmp(before,expected,sizeof before)||memcmp(&actual,&oracle,sizeof actual)||
           count!=calls||yield_count!=yields||hash!=trace||fixture_mismatches()) {
            fprintf(stderr,"FAIL entry %u case %u mode %d calls %u/%u yields %u/%u trace %08X/%08X\n",
                    which,n,mode,calls,count,yields,yield_count,trace,hash);
            for(unsigned j=0;j<sizeof before;++j)if(before[j]!=expected[j]){fprintf(stderr,"first byte +%X %02X/%02X\n",j,before[j],expected[j]);break;}
            abort();
        }
        ++comparisons;
        /* Recreate the same input without perturbing the saved RNG state. */
        uint32_t saved_rng=rng;rng=1;setup(which,n);rng=saved_rng;
        snapshot(before);
    }
}
static double seconds(void) { LARGE_INTEGER value,freq;QueryPerformanceCounter(&value);QueryPerformanceFrequency(&freq);return (double)value.QuadPart/freq.QuadPart; }
static void timing(void)
{
    static recomp_func_t originals[]={oracle_00BD3830,oracle_00BD3AC0};
    static uint32_t addresses[]={0xBD3830,0xBD3AC0};
    rehook=0;
    for(unsigned workload=0;workload<4;++workload) {
        unsigned which=workload&1u;
        double elapsed[2]={0};
        for(unsigned pass=0;pass<6;++pass) {
            for(unsigned order=0;order<2;++order) {
                unsigned native=(pass+order)&1u;
                setup(which,workload<2?118:478);select_mode(native);rehook=0;callbacks_reset();
                void_regs input={0};void_regs_save(&input);snapshot(before);
                recomp_func_t fn=native?void_dispatch_find(addresses[which]):originals[which];
                double begin=seconds();
                for(unsigned i=0;i<120000;++i) {
                    /* Only writable frame/VM globals need resetting between iterations. */
                    MEM32(frame+12)=code;MEM32(0x1DEA74C)=0;void_regs_load(&input);fn();
                }
                elapsed[native]+=seconds()-begin;
            }
        }
        printf("timing %s %08X native/lifted %.4f (native %.6fs lifted %.6fs; 720000 calls/mode)\n",
               workload<2?"mixed":"literal",addresses[which],elapsed[1]/elapsed[0],elapsed[1],elapsed[0]);
    }
}
extern recomp_func_t baseline_resolve_site(recomp_icache_t *,uint32_t);
extern int fixture_mode_value(void);
extern int fixture_component(unsigned);
extern void fixture_literal_call(uint32_t,int);
static void literal_cases(void)
{
    const uint32_t outputs[]={result,stack+32,stack+36,stack+28,frame+12,frame};
    unsigned tested=0;
    for(unsigned literal=0;literal<6;++literal)for(unsigned alias=0;alias<6;++alias)
    for(unsigned n=0;n<12;++n) {
        setup(0,n);g_esp=stack+32;g_ecx=random32();
        MEM32(g_esp)=frame;MEM32(g_esp+4)=outputs[alias];
        g_flag_k=FK_EFLAGS;g_flag_a=random32();g_flag_b=random32();g_flag_cf=random32()&1u;
        void_regs input={0},oracle={0},actual={0};void_regs_save(&input);snapshot(before);
        PUSH32(g_esp,RECOMP_RETADDR);literal_fns[literal]();void_regs_save(&oracle);snapshot(expected);
        for(int checking=0;checking<=1;++checking) {
            restore(before);void_regs_load(&input);
            fixture_literal_call(literal_vas[literal],checking);void_regs_save(&actual);
            if(memcmp(GPTR(arena),expected,arena_size)||memcmp(GPTR(globals),expected+arena_size,globals_size)||memcmp(&actual,&oracle,sizeof actual)) {
                fprintf(stderr,"FAIL literal %u alias %u seed %u checked %d\n",literal,alias,n,checking);abort();
            }
            ++tested;
        }
    }
    assert(!fixture_mismatches());
    printf("PASS literal fusion: %u exact state/arena comparisons including result/argument/return-slot aliases\n",tested);
}
static void literal_hook_cases(void)
{
    for(unsigned literal=0;literal<6;++literal) {
        setup(0,5);rehook=0;g_esp=stack+32;MEM32(g_esp)=frame;MEM32(g_esp+4)=result;
        void_dispatch_add(literal_vas[literal],opcode_b);
        void_regs input={0},oracle={0},actual={0};void_regs_save(&input);snapshot(before);
        calls=trace=0;PUSH32(g_esp,RECOMP_RETADDR);opcode_b();void_regs_save(&oracle);snapshot(expected);
        const uint32_t expected_trace=trace;
        for(int checking=0;checking<=1;++checking) {
            restore(before);void_regs_load(&input);calls=trace=0;
            fixture_literal_call(literal_vas[literal],checking);void_regs_save(&actual);
            assert(calls==1&&trace==expected_trace&&!memcmp(&actual,&oracle,sizeof actual));
            assert(!memcmp(GPTR(arena),expected,arena_size)&&!memcmp(GPTR(globals),expected+arena_size,globals_size));
        }
        void_dispatch_add(literal_vas[literal],literal_fns[literal]);
    }
    assert(!fixture_mismatches());
    puts("PASS all six literal hooks: native/checked callback exactly once, complete state retained");
}
static recomp_func_t cached(recomp_icache_t *site,uint32_t va,int baseline)
{
    return site->key==~va?site->fn:baseline?baseline_resolve_site(site,va):void_resolve_site(site,va);
}
static void cache_cases(void)
{
    static recomp_icache_t toggled;
    for(unsigned i=0;i<5;++i) void_dispatch_add(0xF2000000u+16*i,native_call);
    select_mode(0); (void)fixture_mode_value();
    for(unsigned pass=0;pass<3;++pass) for(unsigned i=0;i<5;++i) {
        assert(cached(&toggled,0xF2000000u+16*i,0)==native_call);
        assert(toggled.key==~0xF2000000u);
    }
    select_mode(1); (void)fixture_mode_value();
    assert(cached(&toggled,0xF2000010u,0)==native_call && toggled.key==~0xF2000010u);
    select_mode(0); (void)fixture_mode_value();
    assert(cached(&toggled,0xF2000000u,0)==native_call && toggled.key==~0xF2000010u);
    void_dispatch_add(0xF2000000u,opcode_b);
    assert(cached(&toggled,0xF2000000u,0)==opcode_b);
    select_mode(1); (void)fixture_mode_value();
    puts("PASS icache component: disabled lookup retains inline key; enabled promotes; disabled invalidation stays correct");
    static recomp_icache_t mono,poly,mega;
    for(unsigned i=0;i<1024;++i)void_dispatch_add(0xF1000000u+16*i,(i&1)?opcode:opcode_b);
    for(unsigned n=0;n<20000;++n) {
        unsigned i=random32()&1023u;uint32_t va=0xF1000000u+16*i;
        assert(cached(&mono,0xF1000000u,0)==opcode_b);
        assert(cached(&poly,0xF1000000u+16*(i%5),0)==((i%5)&1?opcode:opcode_b));
        assert(cached(&mega,va,0)==(i&1?opcode:opcode_b));
        if(n>=6000)assert(cached(&mega,va,0)==(i&1?opcode:opcode_b));
    }
    assert(mega.fills&0x40000000u);
    for(unsigned i=0;i<1024;++i)void_dispatch_add(0xF1000000u+16*i,native_call);
    for(unsigned i=0;i<1024;++i)assert(cached(&mega,0xF1000000u+16*i,0)==native_call);
    puts("PASS core caches: mono/poly/table promotion, repeat hits, all 1024 changed targets invalidated");
    static recomp_icache_t bench[2];double times[2]={0};
    for(unsigned pass=0;pass<6;++pass)for(unsigned order=0;order<2;++order) {
        unsigned baseline=(pass+order)&1u;double begin=seconds();
        for(unsigned n=0;n<20000000;++n) {
            uint32_t va=0xF1000000u+16*((n/16)%5);
            if(cached(&bench[baseline],va,baseline)!=native_call)abort();
        }
        times[baseline]+=seconds()-begin;
    }
    printf("timing resolver bursts native/previous %.4f (native %.6fs previous %.6fs; 120000000 lookups/mode)\n",times[0]/times[1],times[0],times[1]);
}
static void mode_cases(void)
{
    const char *names[]={"guest-hot-literal","guest-hot-icache","guest-hot-hud","guest-hot-terrain"};
    remove("guest-hot");fixture_reset_mode();assert(fixture_mode_value()==0);
    for(int mode=0;mode<=2;++mode){select_mode(mode);assert(fixture_mode_value()==mode);}
    FILE *f=fopen("guest-hot","wb");assert(f);fputs("invalid",f);fclose(f);fixture_reset_mode();assert(fixture_mode_value()==0);
    for(unsigned bits=0;bits<16;++bits) for(int master=0;master<=2;++master) {
        for(unsigned i=0;i<4;++i) {
            f=fopen(names[i],"wb"); assert(f); fputc('0'+((bits>>i)&1u),f); fclose(f);
        }
        select_mode(master); assert(fixture_mode_value()==master);
        for(unsigned i=0;i<4;++i) assert(fixture_component(i)==(int)((bits>>i)&1u));
        _putenv_s("UT3_EXECUTION_MODE","exact"); fixture_reset_mode();
        for(unsigned i=0;i<4;++i) assert(fixture_component(i)==0);
        _putenv_s("UT3_EXECUTION_MODE","");
    }
    for(unsigned i=0;i<4;++i) remove(names[i]);
    for(int mode=0;mode<=2;++mode) {
        select_mode(mode);_putenv_s("UT3_EXECUTION_MODE","exact");fixture_reset_mode();assert(fixture_mode_value()==0);
        _putenv_s("UT3_EXECUTION_MODE","");
    }
    puts("PASS safe guest-hot absent/invalid=0; 48 component sets and exact-mode precedence");
}
static void mismatch_case(void)
{
    assert(!fixture_mismatches()&&!mismatch_logs);
    setup(0,5);g_esp=stack+32;MEM32(g_esp)=frame;MEM32(g_esp+4)=result;
    void_regs input={0},oracle={0},actual={0};void_regs_save(&input);snapshot(before);
    fixture_literal_call(literal_vas[0],0); /* Prime the registered target cache. */
    restore(before);void_regs_load(&input);
    PUSH32(g_esp,RECOMP_RETADDR);literal_fns[0]();void_regs_save(&oracle);snapshot(expected);
    restore(before);void_regs_load(&input);
    fixture_corrupt_opcode(literal_vas[0],opcode_b);
    fixture_literal_call(literal_vas[0],1);void_regs_save(&actual);
    assert(!memcmp(GPTR(arena),expected,arena_size)&&!memcmp(&actual,&oracle,sizeof actual));
    assert(fixture_mismatches()==1&&mismatch_logs==1);
    puts("PASS injected stale target: one intentional mismatch detected/logged, lifted decision and state retained");
}
static void registration_cases(void)
{
    const uint32_t vas[]={0xBD3830,0xBD3AC0,0xBD4440,0xBD4480};
    recomp_func_t lifted[]={sub_00BD3830,sub_00BD3AC0,sub_00BD4440,sub_00BD4480};
    remove("guest-hot"); fixture_reset_mode(); void_guest_hot_init();
    for(unsigned i=0;i<4;++i) assert(void_dispatch_find(vas[i])==lifted[i]);
    select_mode(1); void_guest_hot_init();
    for(unsigned i=0;i<4;++i) assert(void_dispatch_find(vas[i])!=lifted[i]);
    _putenv_s("UT3_EXECUTION_MODE","exact"); fixture_reset_mode(); void_guest_hot_init();
    for(unsigned i=0;i<4;++i) assert(void_dispatch_find(vas[i])==lifted[i]);
    _putenv_s("UT3_EXECUTION_MODE","");
    puts("PASS startup registration: default/exact bind lifted entries directly; native binds specializations");
}
int main(void)
{
    assert(mmap((void *)(VOID_GUEST_BASE+arena),arena_size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0)!=(void *)-1);
    assert(mmap((void *)(VOID_GUEST_BASE+globals),globals_size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0)!=(void *)-1);
    void_site_cache_init();
    void_dispatch_add(remote_va,remote);void_dispatch_add(native_va,native_call);
    for(unsigned i=0;i<256;++i)void_dispatch_add(first_opcode+i*16u,opcode);
    for(unsigned i=0;i<256;++i)MEM32(0x1DE6740+i*4u)=first_opcode+i*16u;
    for(unsigned i=0;i<6;++i)void_dispatch_add(literal_vas[i],literal_fns[i]);
    select_mode(1);
    void_guest_hot_init();
    for(unsigned which=0;which<4;++which)for(unsigned n=0;n<300;++n) {
        /* setup clears GNatives too, restore its immutable entries there. */
        compare_case(which,n);
    }
    printf("PASS guest hot: %u complete arena/register/callback comparisons, %llu checked dispatches, %llu mismatches\n",comparisons,fixture_checks(),fixture_mismatches());
    literal_cases();
    literal_hook_cases();
    printf("PASS clean checked comparisons: %llu checks, %llu unexpected mismatches\n",fixture_checks(),fixture_mismatches());
    mode_cases();
    timing();
    cache_cases();
    mismatch_case();
    registration_cases();
    return 0;
}
