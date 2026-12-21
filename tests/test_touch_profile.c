/* Execute the production mailbox with the existing synthetic guest/metadata fixture. */
#define main touch_context_checks_main
#include "test_touch_game.c"
#undef main

enum { PROFILE_FIELDS=0x180000, SUBSYSTEM=0x181000, SUBSYSTEM_CLASS=0x182000,
       SAVED_DATA=0x183000, DEFAULT_DATA=0x184000, PROFILE_SUPER=0x185000,
       COMMAND=VIEWPORT+0x500, SOURCE=VIEWPORT+0x508, DESTINATION=SUBSYSTEM+0xA0 };

static void profile_fixture(void)
{
    fixture();
    name(STRING_KIND,"StrProperty");name(SUBSYSTEM_CLASS,"OnlineSubsystemGameSpy");
    put(SUBSYSTEM+CLASS_OFFSET,SUBSYSTEM_CLASS);
    put(VEHICLE_PROPERTY+NEXT_OFFSET,PROFILE_FIELDS);
    property(PROFILE_FIELDS,"PortProfileCommand",INT_KIND,0x500,PROFILE_FIELDS+0x100);
    property(PROFILE_FIELDS+0x100,"PortProfileSubsystem",OBJECT_KIND,0x504,PROFILE_FIELDS+0x200);
    property(PROFILE_FIELDS+0x200,"PortProfileName",STRING_KIND,0x508,0);
    put(SUBSYSTEM_CLASS+CHILDREN_OFFSET,PROFILE_FIELDS+0x300);
    property(PROFILE_FIELDS+0x300,"LocalProfileName",STRING_KIND,0xA0,0);
    put(COMMAND,1);put(VIEWPORT+0x504,SUBSYSTEM);
    const uint16_t saved[]={0x418,0x433,0x440,0x43E,0x43A,0xD83D,0xDE00,0};
    const uint16_t fallback[]={'P','l','a','y','e','r',0};
    memcpy(GPTR(SAVED_DATA),saved,sizeof saved);memcpy(GPTR(DEFAULT_DATA),fallback,sizeof fallback);
    put(SOURCE,SAVED_DATA);put(SOURCE+4,8);put(SOURCE+8,16);
    put(DESTINATION,DEFAULT_DATA);put(DESTINATION+4,7);put(DESTINATION+8,8);
}

static void rejected(void)
{
    uint32_t source[3],destination[3],context[4];
    memcpy(source,GPTR(SOURCE),12);memcpy(destination,GPTR(DESTINATION),12);
    (void)void_touch_game_read(context);
    assert(!memcmp(source,GPTR(SOURCE),12));
    assert(!memcmp(destination,GPTR(DESTINATION),12));
}

int main(void)
{
    assert(mmap((void *)(uintptr_t)VOID_GUEST_BASE,TEST_SIZE,PROT_READ|PROT_WRITE,
                MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED,-1,0)==(void *)(uintptr_t)VOID_GUEST_BASE);
    profile_fixture();
    uint32_t source[3],destination[3],context[4];
    memcpy(source,GPTR(SOURCE),12);memcpy(destination,GPTR(DESTINATION),12);
    /* No touch input, no Java polling: the actual regular input pump serves it. */
    pending_count=0;void_input_pump();
    assert(!MEM32(COMMAND));assert(!memcmp(source,GPTR(DESTINATION),12));
    assert(!memcmp(destination,GPTR(SOURCE),12));
    assert(*(uint16_t *)GPTR(SAVED_DATA)==0x418 && *(uint16_t *)GPTR(SAVED_DATA+10)==0xD83D);
    void_input_pump();assert(!memcmp(source,GPTR(DESTINATION),12)); /* Exactly once. */
    profile_fixture();owned=0;reads=0;void_input_pump();
    assert(!reads && MEM32(COMMAND)==1 && MEM32(SOURCE)==SAVED_DATA);
    owned=1;void_input_pump();assert(!MEM32(COMMAND)&&MEM32(DESTINATION)==SAVED_DATA);
    profile_fixture();assert(touch_game_read(context,0)==1 && MEM32(COMMAND)==1);
    assert(MEM32(DESTINATION)==DEFAULT_DATA); /* Formatter/read-only paths do not serve. */
    profile_fixture();name(PROFILE_SUPER,"OnlineSubsystemGameSpy");
    name(SUBSYSTEM_CLASS,"DerivedSubsystem");put(SUBSYSTEM_CLASS+SUPER_OFFSET,PROFILE_SUPER);
    assert(void_touch_game_read(context)==1 && MEM32(DESTINATION)==SAVED_DATA);
    /* Empty FString ownership is valid both unallocated and allocated. */
    for(unsigned allocated=0;allocated<2;++allocated) {
        profile_fixture();put(DESTINATION,allocated?DEFAULT_DATA:0);
        put(DESTINATION+4,0);put(DESTINATION+8,allocated?8:0);
        assert(void_touch_game_read(context)==1 && MEM32(DESTINATION)==SAVED_DATA);
        assert(MEM32(SOURCE)==(allocated?DEFAULT_DATA:0)&&!MEM32(SOURCE+4));
    }
    const uint32_t bad[][2]={
        {SOURCE,SAVED_DATA+1},{SOURCE,SAVED_DATA+2},{SOURCE,0xFFFFFFFCu},
        {SOURCE,0},{SOURCE+4,17},{SOURCE+4,0xFFFFFFFFu},{SOURCE+8,65537},
        {SOURCE+8,0x80000000u},{SOURCE+8,0},{DESTINATION+4,9},
        {DESTINATION+8,65537},{DESTINATION,DEFAULT_DATA+1},
        {SOURCE,DEFAULT_DATA},{SOURCE,DEFAULT_DATA-4},
        {SOURCE,DESTINATION},{SOURCE,SOURCE},{SOURCE,COMMAND},
        {DESTINATION,SOURCE},{DESTINATION,COMMAND},
        {VIEWPORT+0x504,0},{VIEWPORT+0x504,0xFFFFFFFCu},
        {VIEWPORT+0x504,SUBSYSTEM+1},{SUBSYSTEM+CLASS_OFFSET,0},
        {PROFILE_FIELDS+0x300+CLASS_OFFSET,INT_KIND},
        {PROFILE_FIELDS+0x300+PROPERTY_OFFSET,65532},
        {PROFILE_FIELDS+0x300+PROPERTY_OFFSET,0xA1},
        {PROFILE_FIELDS+0x200+PROPERTY_OFFSET,0x504},
        {PROFILE_FIELDS+0x100+PROPERTY_OFFSET,0x50C},
        {PROFILE_FIELDS+0x200+PROPERTY_OFFSET,65532},
        {PROFILE_FIELDS+0x200+CLASS_OFFSET,INT_KIND},
        {PROFILE_FIELDS+0x100+CLASS_OFFSET,STRING_KIND},
    };
    for(unsigned i=0;i<sizeof bad/sizeof *bad;++i) {
        profile_fixture();put(bad[i][0],bad[i][1]);rejected();
    }
    profile_fixture();*(uint16_t *)GPTR(SAVED_DATA+14)=1;rejected();assert(!MEM32(COMMAND));
    profile_fixture();put(DEFAULT_DATA+12,1);rejected();assert(!MEM32(COMMAND));
    profile_fixture();name(SUBSYSTEM_CLASS,"Unrelated");rejected();assert(!MEM32(COMMAND));
    profile_fixture();name(PROFILE_FIELDS+0x300,"Unrelated");rejected();assert(!MEM32(COMMAND));
    const uint32_t blocked[]={SOURCE,DESTINATION,SAVED_DATA,DEFAULT_DATA,COMMAND,VIEWPORT+0x504};
    for(unsigned i=0;i<sizeof blocked/sizeof *blocked;++i) {
        profile_fixture();denied=blocked[i];rejected();
        profile_fixture();readonly=blocked[i];
        /* Buffer bytes need only be readable: the transfer writes descriptors. */
        if(blocked[i]==SAVED_DATA || blocked[i]==DEFAULT_DATA) {
            assert(void_touch_game_read(context)==1);
            assert(MEM32(DESTINATION)==SAVED_DATA);
        } else rejected();
    }
    profile_fixture();put(COMMAND,2);rejected();assert(MEM32(COMMAND)==2);
    profile_fixture();put(PROFILE_FIELDS+0x300+NEXT_OFFSET,PROFILE_FIELDS+0x300);
    name(PROFILE_FIELDS+0x300,"Unrelated");rejected();assert(!MEM32(COMMAND));
    puts("PASS profile mailbox: guest-owned UTF16 FString swap, once-only acknowledgement, gamepad-only input pump, VM ownership, typed bounded reflection, empty arrays and hostile inputs");
    return 0;
}
