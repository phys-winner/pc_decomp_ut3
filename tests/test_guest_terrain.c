/* Canonical terrain + actual lifted displacement helper, no game/device data. */
#include "host.h"
#include <assert.h>
#include <windows.h>
#include <sys/mman.h>

extern void oracle_terrain(void), oracle_height(void), void_guest_terrain_init(void);
extern void fixture_reset_mode(void);
extern unsigned long long fixture_checks(void), fixture_mismatches(void);
extern void fixture_set_drift(int);
extern void production_height(void), fixture_height_native(void), fixture_height_checked(void);
extern void production_terrain(void);
extern void fixture_slopes(const float *,float *);
extern int void_guest_hot_terrain_mode(void);
recomp_ehframe_t *g_eh_frames;
uint32_t g_eh_obj, g_eh_info;
enum { arena=0x100000, arena_size=0x180000, globals=0x1700000, globals_size=0x700000,
    object=arena+0x100, component=arena+0x300, info=arena+0x600, terrain=arena+0x1000,
    driver=arena+0x2000, vtable=arena+0x2100, heights=arena+0x10000,
    displacement=arena+0x30000, output=arena+0x50000, stack=arena+0x170000,
    lock_va=0xF0000100u, unlock_va=0xF0000200u };
static uint8_t before[arena_size], expected[arena_size];
static unsigned variant, calls, yields, comparisons, timing, lifted_calls, checks_seen;
static uint32_t trace, rng=0x17198ABDu;
static recomp_func_t entry;
static uint32_t random32(void) { rng^=rng<<13; rng^=rng>>17; rng^=rng<<5; return rng; }
const char *void_data_dir(void) { return "."; }
void void_log(const char *fmt, ...) { (void)fmt; }
void void_dispatch_add(uint32_t va, recomp_func_t fn) { assert(va==0xF69C90); entry=fn; }

static void record(unsigned id)
{
    ++calls;
    if (timing) return;
    trace=(trace^id)*16777619u;
    void_regs saved={0}; void_regs_save(&saved);
    const uint8_t *bytes=(const uint8_t *)&saved;
    for (unsigned i=0;i<sizeof saved;++i) trace=(trace^bytes[i])*16777619u;
    for (unsigned i=0;i<0xA0;i+=4) trace=(trace^MEM32(stack-0xA0+i))*16777619u;
}
void sub_00B55380(void) { fprintf(stderr,"unexpected engine assertion variant %u line %u\n",variant,ARG(2)); abort(); }
void sub_004050E0(void) { record(1); MEM32(g_ecx)=0; MEM32(g_ecx+4)=0; g_eax=g_ecx; g_esp+=8; }
void sub_00405190(void) { record(2); g_esp+=4; }
void sub_0054A470(void) { record(3); g_eax=terrain; g_esp+=4; }
void sub_00DC81B0(void)
{
    production_height();
}
void sub_00F69C90(void) { ++lifted_calls; if(timing==2) production_terrain(); else oracle_terrain(); }
static void lock_buffer(void) { record(5); assert(ARG(1)<=0x110000); g_eax=output; g_esp+=20; }
static void unlock_buffer(void) { record(6); g_esp+=8; }
recomp_func_t void_resolve(uint32_t va)
{
    if (va==lock_va) return lock_buffer;
    if (va==unlock_va) return unlock_buffer;
    fprintf(stderr,"unresolved %08X\n",va); abort();
}
recomp_func_t void_resolve_site(recomp_icache_t *site,uint32_t va) { (void)site; return void_resolve(va); }
static void on_yield(void)
{
    ++yields; record(7);
    if (variant%11==0) MEM32(stack-0xA0+0x64)^=0x80000000u;
}
static void select_mode(int mode)
{
    FILE *f=fopen("guest-hot","wb"); assert(f); fputc('0'+mode,f); fclose(f); fixture_reset_mode();
}
static void setup(unsigned n)
{
    variant=n;
    memset(GPTR(arena),0,arena_size);
    memset(GPTR(stack-0x2000),n&255,0x2000);
    memset(GPTR(output),0xA5,0x110000);
    const uint32_t scales[]={0x3F800000,0x40000000,0x3EAAAAAB,0xBF800000,0x00000000,
        0x80000000,0x00000001,0x007FFFFF,0x00800000,0x7F7FFFFF,0x7F800000,0xFF800000,
        0x7FC12345,0xFFC54321,0x7FA12345};
    const unsigned lod=1u<<(n%5), nx=(n/5)%9, ny=(n/45)%9;
    MEM32(object+0x14)=0xABCD;
    MEM32(object+0x1C)=component; MEM32(object+0x20)=info; MEM32(object+0x24)=16;
    MEM8(object+0x38)=(uint8_t)((n/405)%4);
    MEM32(component+0x18)=nx; MEM32(component+0x1C)=ny;
    MEM32(component+0x28)=nx?nx*16:16; MEM32(component+0x2C)=ny?ny*16:16;
    MEM32(info+0x4C)=0x1010;
    MEM32(info+0x1D4)=(uint32_t)(int32_t)((n/7)%11-5);
    MEM32(info+0x1D8)=(uint32_t)(int32_t)((n/17)%11-5);
    const unsigned size=137;
    MEM32(terrain+0x268)=size; MEM32(terrain+0x26C)=size; MEM32(terrain+0x270)=size-1;
    MEM32(terrain+0x1B4)=heights;
    MEM32(terrain+0x224)=displacement; MEM32(terrain+0x228)=n%7==0?0:size*size;
    MEM32(terrain+0x234)=16;
    MEM32(terrain+0x148)=scales[(n/3)%15]; MEM32(terrain+0x14C)=scales[(n/11)%15];
    MEM32(terrain+0x150)=scales[(n/23)%15]; MEM32(terrain+0x230)=scales[(n/31)%15];
    for (unsigned i=0;i<size*size;++i) {
        MEM16(heights+2*i)=(uint16_t)(n%6==0?0:n%6==1?65535:n%6==2?32768:random32());
        MEM8(displacement+i)=(uint8_t)(n%5==0?127:random32());
    }
    MEM32(0x173D5B8)=0x3F000000; MEM32(0x1A347B0)=0x3C000000;
    MEM32(0x1D324E0)=0xABC12345; MEM32(0x1DEB3E8)=driver;
    MEM32(driver)=vtable; MEM32(vtable+0x38)=lock_va; MEM32(vtable+0x3C)=unlock_va;
    void_regs regs={0};
    regs.eax=0x11223344; regs.ebx=0x1234; regs.ecx=object; regs.edx=0x99887766;
    regs.esi=0x5678; regs.edi=0xFEDC; regs.ebp=0xBA98; regs.esp=stack;
    regs.flag_k=FK_TEST; regs.flag_a=regs.flag_b=0x55AA;
    regs.backedges=n%3==0?RECOMP_YIELD_EVERY-2:n%3==1?RECOMP_YIELD_EVERY-7:0;
    for (unsigned i=0;i<8;++i) for(unsigned j=0;j<4;++j) regs.xmm[i].u32[j]=random32();
    void_regs_load(&regs);
    g_fs_base=arena+0x4000;
    MEM32(stack)=0x12345678; MEM32(stack+4)=lod;
    MEM32(g_fs_base)=0xF001F002;
    calls=yields=trace=0;
    recomp_yield_hook=on_yield;
}
static void run_case(unsigned n)
{
    setup(n);
    void_regs initial={0}, oracle={0}, actual={0}; void_regs_save(&initial);
    memcpy(before,GPTR(arena),arena_size);
    oracle_terrain();
    const unsigned expected_calls=calls, expected_yields=yields;
    const uint32_t expected_trace=trace;
    void_regs_save(&oracle); memcpy(expected,GPTR(arena),arena_size);
    for(int mode=0;mode<3;++mode) {
        select_mode(mode); memcpy(GPTR(arena),before,arena_size); void_regs_load(&initial);
        calls=yields=trace=0; entry(); void_regs_save(&actual);
        if (memcmp(expected,GPTR(arena),arena_size) || memcmp(&oracle,&actual,sizeof actual) ||
            calls!=expected_calls || yields!=expected_yields || trace!=expected_trace || fixture_mismatches()) {
            fprintf(stderr,"case %u mode %d differs: calls %u/%u yields %u/%u trace %08X/%08X\n",
                n,mode,calls,expected_calls,yields,expected_yields,trace,expected_trace);
            for(unsigned i=0;i<arena_size;++i) if(expected[i]!=MEM8(arena+i)) {
                fprintf(stderr,"memory %08X: %02X/%02X\n",arena+i,MEM8(arena+i),expected[i]); break;
            }
            for(unsigned i=0;i<sizeof oracle;++i) if(((uint8_t *)&oracle)[i]!=((uint8_t *)&actual)[i]) {
                fprintf(stderr,"register byte %u: %02X/%02X\n",i,((uint8_t *)&actual)[i],((uint8_t *)&oracle)[i]); break;
            }
            abort();
        }
        ++comparisons;
    }
}
static void time_patches(void)
{
    LARGE_INTEGER start,end;
    for(unsigned control=1;control<=2;++control) for(unsigned style=0;style<4;++style) {
        timing=control;
        int64_t ticks[2]={0,0};
        setup(404+style*405); /* 8x8 patches, LOD 16; all mode bytes. */
        MEM32(terrain+0x148)=MEM32(terrain+0x14C)=MEM32(terrain+0x150)=0x3F800000;
        MEM32(terrain+0x230)=0x3F800000;
        void_regs initial={0}; void_regs_save(&initial); memcpy(before,GPTR(arena),arena_size);
        /* Verify that the retained production-plan timing control writes the
         * same entire output allocation as the independent raw-C oracle. */
        oracle_terrain(); memcpy(expected,GPTR(output),0x110000);
        memcpy(GPTR(arena),before,arena_size); void_regs_load(&initial);
        production_terrain(); assert(!memcmp(expected,GPTR(output),0x110000));
        for(unsigned sample=0;sample<60;++sample) for(unsigned flip=0;flip<2;++flip) {
            const unsigned mode=(sample^flip)&1; select_mode((int)mode);
            memcpy(GPTR(arena),before,arena_size); void_regs_load(&initial); calls=yields=trace=0;
            QueryPerformanceCounter(&start); entry(); QueryPerformanceCounter(&end);
            ticks[mode]+=end.QuadPart-start.QuadPart;
        }
        printf("%s layout %u native/lifted elapsed %.4f (60 patches/mode)\n",
            control==1?"canonical":"production protocol/x87",style,(double)ticks[1]/ticks[0]);
    }
}
static void check_injected_drift(void)
{
    setup(0); select_mode(2);
    void_regs initial={0}, oracle={0}, actual={0}; void_regs_save(&initial);
    memcpy(before,GPTR(arena),arena_size);
    oracle_terrain(); void_regs_save(&oracle); memcpy(expected,GPTR(arena),arena_size);
    const uint32_t expected_trace=trace;
    memcpy(GPTR(arena),before,arena_size); void_regs_load(&initial); calls=yields=trace=0;
    fixture_set_drift(1); entry(); fixture_set_drift(0); void_regs_save(&actual);
    assert(!memcmp(expected,GPTR(arena),arena_size));
    assert(!memcmp(&actual,&oracle,sizeof actual) && trace==expected_trace);
    assert(fixture_mismatches()==1);
    puts("PASS injected height prediction drift: one mismatch detected, complete lifted result retained");
}
static void check_height_protocol(void)
{
    /* No device input dump exists. Minimal candidates cover both bounds exits,
     * every byte displacement, dirty x87 slots and nontrivial incoming flags.
     * Compare the full snapshots, including all flag fields; mask nothing. */
    unsigned tested=0;
    for(unsigned n=0;n<258;++n) {
        setup(0);
        g_ecx=terrain; g_esp=stack;
        MEM32(terrain+0x228)=n==256?0:137*137;
        MEM8(displacement)=(uint8_t)n;
        MEM32(stack+4)=n==257?0xFFFFFFFFu:0;
        MEM32(stack+8)=MEM32(stack+12)=MEM32(stack+16)=0;
        g_flag_k=FK_TEST; g_flag_a=g_flag_b=0; g_flag_cf=0;
        if(!(n&1u)) { g_flag_k=FK_EFLAGS; g_flag_a=0xFE123456; g_flag_b=0xBC765432; g_flag_cf=1; }
        for(unsigned i=0;i<8;++i) { g_st[i]=(double)(i+11); g_st_i64[i]=(int64_t)i+31; }
        void_regs initial={0}, expected_regs={0}, actual={0}, raw={0};
        void_regs_save(&initial); memcpy(before,GPTR(arena),arena_size);
        oracle_height(); void_regs_save(&raw);
        /* n=127 is exactly the observed aggregate XOR 0x7F: flag_b only.
         * The helper returns zero height in either compiled protocol. */
        memcpy(GPTR(arena),before,arena_size); void_regs_load(&initial);
        production_height(); void_regs_save(&expected_regs);
        if(n==127) {
            const uint8_t *a=(const uint8_t *)&raw,*b=(const uint8_t *)&expected_regs;
            unsigned different=0;
            for(unsigned i=0;i<sizeof raw;++i) different|=a[i]^b[i];
            assert(different==0x7F && raw.flag_b==0x7F && expected_regs.flag_b==0);
        }
        memcpy(expected,GPTR(arena),arena_size);
        for(unsigned checked=0;checked<2;++checked) {
            memcpy(GPTR(arena),before,arena_size); void_regs_load(&initial);
            if(checked) fixture_height_checked(); else fixture_height_native();
            void_regs_save(&actual);
            assert(!memcmp(&actual,checked?&raw:&expected_regs,sizeof actual));
            assert(!memcmp(expected,GPTR(arena),arena_size));
            ++tested;
        }
    }
    assert(!fixture_mismatches());
    printf("PASS DC81B0 protocol regression: %u exact snapshots; reproduced 0000007F/00000000 as dead flag_b, no ignored fields\n",tested);
}
static void check_slopes(void)
{
    const uint32_t bits[]={0,0x80000000,1,0x80000001,0x007FFFFF,0x00800000,
        0x3F000000,0x3F800000,0xBF800000,0x7F7FFFFF,0xFF7FFFFF,0x7F800000,
        0xFF800000,0x7FC12345,0xFFC54321,0x7FA12345,0xFFA54321};
    for(unsigned n=0;n<2048;++n) {
        float values[8],out[2];
        for(unsigned i=0;i<8;++i) values[i]=sse_f32(bits[random32()%(sizeof bits/sizeof bits[0])]);
        fixture_slopes(values,out);
    }
    assert(!fixture_mismatches());
    puts("PASS 2048 slope pairs: scalar/NEON signed zeros, subnormals, infinities and distinct quiet/signaling NaNs");
}
static void check_registration(void)
{
    select_mode(0); void_guest_terrain_init(); assert(entry==sub_00F69C90);
    FILE *f=fopen("guest-hot-terrain","wb"); assert(f); fputc('1',f); fclose(f);
    fixture_reset_mode(); void_guest_terrain_init();
    assert(entry!=sub_00F69C90 && void_guest_hot_terrain_mode()==1);
    select_mode(2); assert(void_guest_hot_terrain_mode()==2);
    _putenv_s("UT3_EXECUTION_MODE","exact"); fixture_reset_mode(); void_guest_terrain_init();
    assert(entry==sub_00F69C90 && void_guest_hot_terrain_mode()==0);
    _putenv_s("UT3_EXECUTION_MODE",""); remove("guest-hot-terrain");
    select_mode(1); void_guest_terrain_init(); assert(entry!=sub_00F69C90);
    puts("PASS terrain startup: lifted default, component-only native, checked inheritance and exact override");
}
int main(void)
{
    assert(VirtualAlloc(GPTR(arena),arena_size,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE)==GPTR(arena));
    assert(VirtualAlloc(GPTR(globals),globals_size,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE)==GPTR(globals));
    check_registration(); assert(entry);
    check_height_protocol();
    check_slopes();
    for(unsigned n=0;n<1620;++n) run_case(n);
    assert(fixture_checks() && !fixture_mismatches()); checks_seen=(unsigned)fixture_checks();
    setup(148); select_mode(2); _putenv_s("UT3_EXECUTION_MODE","exact"); fixture_reset_mode();
    unsigned old_lifted=lifted_calls; entry(); assert(lifted_calls==old_lifted+1);
    _putenv_s("UT3_EXECUTION_MODE","");
    printf("PASS %u complete arena/register/callback/yield comparisons, %u checked words, zero mismatches; exact fallback passed\n",comparisons,checks_seen);
    check_injected_drift();
    time_patches();
    return 0;
}
