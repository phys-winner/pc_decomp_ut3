/* The GameSpy services the game was shipped for are closed; OpenSpy (mods/fix_mp/dinput8.dll), which replaced
 * them, closed in December 2026. The community service UT3.sk (https://ut3.sk/en/master-server) speaks the same
 * protocols on one host. Its Windows patch changes only these strings and the verification key of OpenSpy's
 * one; the table holds the same data for the pinned Steam image. The file keeps its historical name. */
#include "host.h"

typedef struct { uint32_t address; const char *before, *after; } openspy_patch;
static const openspy_patch patches[]={
    {0x01D2AE70,"u3.epicgames.com","ut3.sk"},
    {0x01D2A738,"u3.epicgames.com","ut3.sk"},
    {0x01D27DB8,"u3.epicgames.com","ut3.sk"},
    {0x01D2E18C,"u3.epicgames.com","ut3.sk"},
    {0x01B3D338,"http://%s.sake.gamespy.com/SakeStorageServer/StorageServer.asmx","http://ut3.sk/SakeStorageServer/StorageServer.asmx"},
    {0x01D27CA0,"http://%s.sake.gamespy.com/SakeStorageServer/StorageServer.asmx","http://ut3.sk/SakeStorageServer/StorageServer.asmx"},
    {0x01B3D3E8,"http://%s.comp.pubsvs.gamespy.com/CompetitionService/CompetitionService.asmx","http://ut3.sk/CompetitionService/CompetitionService.asmx"},
    {0x01D27AD0,"http://%s.comp.pubsvs.gamespy.com/CompetitionService/CompetitionService.asmx","http://ut3.sk/CompetitionService/CompetitionService.asmx"},
    {0x01D29634,"u3.epicgames.com","ut3.sk"},
    {0x01D27E90,"http://motd.gamespy.com/motd/motd.asp","http://ut3.sk/motd/motd.asp"},
    {0x01D27E28,"http://motd.gamespy.com/motd/vercheck.asp","http://ut3.sk/motd/vercheck.asp"},
    {0x01D27F08,"http://motd.gamespy.com/motd/vercheck.asp","http://ut3.sk/motd/vercheck.asp"},
    {0x01D27380,"https://%s.auth.pubsvs.gamespy.com/AuthService/AuthService.asmx","http://ut3.sk/AuthService/AuthService.asmx"},
    {0x01B47550,
     "BF05D63E93751AD4A59A4A7389CF0BE8A22CCDEEA1E7F12C062D6E194472EFDA5184CCECEB4FBADF5EB1D7ABFE91181453972AA971F624AF9BA8F0F82E2869FB7D44BDE8D56EE50977898F3FEE75869622C4981F07506248BD3D092E8EA05C12B2FA37881176084C8F8B8756C4722CDC57D2AD28ACD3AD85934FB48D6B2D2027",
     "cac6c5f4dff0f255b46f5a79f4f368c3a90d78c4ff96eea06be2515798b09add6f122335d9f478b45e033a7de230f81d16acbdb136e3860c03f7e101015f229c305f2177690e002d09a076e31d786b9761744be3e0cd273be7d0a7687d2d2cf8f23a459cd2802ca99b692d352510656a5ea50a541b9b6ed21df50da3a116913b"}
};

int void_openspy_init(void)
{
    /* Validate every patch before changing any: PE loading already pins the whole original image. */
    for(unsigned i=0;i<sizeof patches/sizeof *patches;i++) {
        const openspy_patch *p=patches+i;
        size_t before=strlen(p->before)+1,after=strlen(p->after)+1;
        if(!void_vm_readable(p->address,before)||!void_vm_readable(p->address,after)||
           memcmp(GPTR(p->address),p->before,before)) {
            void_log("[master server] original data mismatch at %08X",p->address);return 0;
        }
    }
    for(unsigned i=0;i<sizeof patches/sizeof *patches;i++) {
        uint32_t old,ignored;
        if(!void_vm_protect(patches[i].address,(uint32_t)strlen(patches[i].after)+1,4,&old))return 0;
        memcpy(GPTR(patches[i].address),patches[i].after,strlen(patches[i].after)+1);
        if(!void_vm_protect(patches[i].address,(uint32_t)strlen(patches[i].after)+1,old,&ignored))return 0;
    }
    if(getenv("UT3_SIGN_IN_CLEARED"))
        void_log("[master server] sign-in data saved for the closed service was cleared once; the local profile is kept");
    void_log("[master server] UT3.sk services and authentication key installed; lowercase MD5 call sites compiled natively");
    return 1;
}

void void_openspy_md5(void)
{
    static const char digits[]="0123456789abcdef";
    uint32_t source=ARG(0),out=ARG(1);
    if(!void_vm_readable(source,16)||!void_vm_writable(out,33))
        void_lift_trap(0x01243A50u,"GameSpy MD5 buffer is invalid");
    uint8_t digest[16];memcpy(digest,GPTR(source),16);
    for(unsigned i=0;i<16;i++) {
        MEM8(out+2*i)=digits[digest[i]>>4];MEM8(out+2*i+1)=digits[digest[i]&15];
    }
    MEM8(out+32)=0;
    g_eax=16;g_esp+=4;
}
