/* Hor+ at the original unconstrained world projection, after camera/zoom logic. */
#include "host.h"
#include <errno.h>

extern void __real_sub_00486270(void);
extern void __real_sub_00C85710(void);
extern void __real_sub_006B4F80(void);
extern void __real_sub_00E7FDB0(void);
extern void __real_sub_00E5F9B0(void);
extern int void_machine_is_owned(void);

static int camera_projection_ready;
typedef struct { uint32_t stack,frame,player; } camera_call_scope;
static _Thread_local camera_call_scope camera_call;
static _Thread_local uint64_t camera_frame;
/* How much wider the last player view is than the original one; 1 without Hor+. */
static double camera_widening = 1;
/* tan(FOV / 2) of the same view in the original. */

static double hor_plus_half_angle(double half, double width, double height)
{
    double aspect = width / height;
    return aspect > 4.0 / 3.0 ? atan(tan(half) * aspect / (4.0 / 3.0)) : half;
}

/* Same trusted frame boundary as HUD cleanup, including a nonlocal unwind. */
void void_ui_camera_frame_begin(void)
{
    if(!void_machine_is_owned())return;
    ++camera_frame;
    memset(&camera_call,0,sizeof camera_call);
}

void __wrap_sub_00C85710(void)
{
    int saved_errno=errno;
    camera_call_scope previous=camera_call;
    uint64_t frame=camera_frame;
    memset(&camera_call,0,sizeof camera_call);
    if(void_machine_is_owned()&&g_esp>=0x1E0u&&g_ecx) {
        camera_call.frame=g_esp-4;
        camera_call.stack=(camera_call.frame&~15u)-0x1D8u;
        camera_call.player=g_ecx;
    }
    errno=saved_errno;
    __real_sub_00C85710();
    saved_errno=errno;
    if(frame==camera_frame)camera_call=previous;
    else memset(&camera_call,0,sizeof camera_call);
    errno=saved_errno;
}

static int camera_projection_pinned(void)
{
    static const uint8_t entry[]={0xD9,0x44,0x24,0x04,0xF3,0x0F,0x10,0x54,0x24,0x10,0xD9,0xF2};
    static const uint8_t caller[]={0xE8,0x62,0x06,0x80,0xFF,0xB9,0x10,0,0,0};
    static const uint8_t frame[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x6A,0xFF,0x68,0x89,0xD1,0x66,0x01};
    static const uint8_t output[]={0x8D,0x8C,0x24,0x84,0x01,0,0};
    if(camera_projection_ready)return camera_projection_ready>0;
    if(!void_vm_readable(0x00486270u,sizeof entry)||!void_vm_readable(0x00C85C09u,sizeof caller)||
       !void_vm_readable(0x00C85710u,sizeof frame)||!void_vm_readable(0x00C85BF7u,sizeof output))return 0;
    camera_projection_ready=!memcmp(GPTR(0x00486270u),entry,sizeof entry)&&
        !memcmp(GPTR(0x00C85C09u),caller,sizeof caller)&&!memcmp(GPTR(0x00C85710u),frame,sizeof frame)&&
        !memcmp(GPTR(0x00C85BF7u),output,sizeof output) ? 1 : -1;
    return camera_projection_ready>0;
}

void __wrap_sub_00486270(void)
{
    int saved_errno=errno,entered=0;
    uint32_t stack=g_esp,return_site,original_half=0;
    if(void_machine_is_owned()&&camera_call.stack==stack&&camera_call.frame==g_ebp&&
       camera_call.player&&camera_call.player==g_ebx&&stack<=UINT32_MAX-0x1C8u&&
       void_vm_readable(stack,20)) {
        memcpy(&return_site,GPTR(stack),4);
        /* The other original caller is the constrained/cinematic camera. */
        if(return_site==RECOMP_RETADDR&&g_ecx==stack+0x188u&&
           camera_projection_pinned()&&void_vm_writable(stack+4,4)&&
           void_vm_writable(g_ecx,64)) {
            float args[4];memcpy(args,GPTR(stack+4),sizeof args);
            if(isfinite(args[0])&&args[0]>0&&args[0]<1.5707963267948966&&
               isfinite(args[1])&&args[1]>0&&isfinite(args[2])&&args[2]>0&&
               isfinite(args[3])&&args[3]>0) {
                float half=(float)hor_plus_half_angle(args[0],args[1],args[2]);
                camera_widening=1;
                if(isfinite(half)&&half>args[0]&&half<1.5707963267948966) {
                    camera_widening=tan(half)/tan(args[0]);
                    memcpy(&original_half,GPTR(stack+4),4);
                    memcpy(GPTR(stack+4),&half,4);entered=1;
                }
            }
        }
    }
    errno=saved_errno;
    __real_sub_00486270();
    if(entered) {
        /* This pinned leaf has no calls/yields; keep the projection and restore its input. */
        saved_errno=errno;
        memcpy(GPTR(stack+4),&original_half,4);
        errno=saved_errno;
    }
}

/* First-person weapons are drawn with a projection of their own (the proxy of
 * UUTSkeletalMeshComponent), which Hor+ leaves alone: they keep their authored
 * size. Their effects are drawn with the scene projection, which shows everything
 * camera_widening times closer to the centre than the original one, so whatever
 * starts at the weapon is moved outwards by that much. */
#define RADIANS_PER_HALF_DEGREE 0.008726646259971648

/* UUTParticleSystemComponent's transform moves an effect from the weapon's
 * projection to the scene's: x' = x * cot(FOV / 2) / cot(player FOV / 2). It does
 * not know about the wider scene; the same factor in its FOV makes it exact. */
void __wrap_sub_006B4F80(void)
{
    enum { COMPONENT_FOV = 0x238 };
    int saved_errno = errno, adjusted = 0;
    uint32_t field = g_ecx + COMPONENT_FOV;
    float original;
    if (camera_widening > 1 && void_machine_is_owned() && g_ecx && field > g_ecx && void_vm_writable(field, 4)) {
        memcpy(&original, GPTR(field), sizeof original);
        if (isfinite(original) && original > 0 && original < 180) {
            float fov = (float)(atan(tan(original * RADIANS_PER_HALF_DEGREE) / camera_widening) / RADIANS_PER_HALF_DEGREE);
            memcpy(GPTR(field), &fov, sizeof fov);
            adjusted = 1;
        }
    }
    errno = saved_errno;
    __real_sub_006B4F80();
    if (adjusted) memcpy(GPTR(field), &original, sizeof original);
}

/* The view of the local player who owns the component, as the function above
 * finds it: outermost Owner -> local PlayerController -> GetPlayerViewPoint. */
static int weapon_view(uint32_t component, float location[3], int32_t rotation[3])
{
    enum { COMPONENT_OWNER = 0x4C, ACTOR_OWNER = 0x60, LOCAL_CONTROLLER = 0x64A0B0, GET_VIEW_POINT = 0x621890 };
    uint32_t actor = MEM32(component + COMPONENT_OWNER);
    for (int depth = 0; actor && depth < 16; ++depth) {
        if (!void_vm_readable(actor + ACTOR_OWNER, 4)) return 0;
        uint32_t owner = MEM32(actor + ACTOR_OWNER);
        if (!owner) break;
        actor = owner;
    }
    if (!actor) return 0;
    uint32_t controller = void_call_guest(LOCAL_CONTROLLER, 1, &actor, 0);
    if (!controller) return 0;
    uint32_t stack = g_esp, scratch = (g_esp - 24) & ~15u;
    memset(GPTR(scratch), 0, 24);
    g_esp = scratch;
    uint32_t args[2] = { scratch, scratch + 12 };
    void_call_guest_this(GET_VIEW_POINT, controller, 2, args);
    memcpy(location, GPTR(scratch), 12);
    memcpy(rotation, GPTR(scratch + 12), 12);
    g_esp = stack;
    return isfinite(location[0]) && isfinite(location[1]) && isfinite(location[2]);
}

/* A world position at the weapon, away from the view axis by the scene's widening. */
static void move_from_view_axis(float position[3], const float view[3], const int32_t rotation[3], double widening)
{
    static const double radians_per_unit = 6.283185307179586 / 65536;
    double pitch = (rotation[0] & 65535) * radians_per_unit, yaw = (rotation[1] & 65535) * radians_per_unit;
    double axis[3] = { cos(pitch) * cos(yaw), cos(pitch) * sin(yaw), sin(pitch) }, along = 0;
    for (int i = 0; i < 3; ++i) along += (position[i] - view[i]) * axis[i];
    for (int i = 0; i < 3; ++i) {
        double side = position[i] - view[i] - along * axis[i];
        position[i] = (float)(view[i] + along * axis[i] + side * widening);
    }
}

/* A UUTSkeletalMeshComponent (or a class derived from it): its CreateSceneProxy,
 * virtual function 113, makes the proxy with the projection of its own. */
enum { MESH_PROXY_SLOT = 0x1C4, MESH_PROXY = 0x6BD9B0, MESH_OWN_FOV = 0x3D0 };
static int is_weapon_mesh(uint32_t component)
{
    uint32_t vtable;
    return component && void_vm_readable(component, 4) && (vtable = MEM32(component)) != 0 &&
           void_vm_readable(vtable + MESH_PROXY_SLOT, 4) && MEM32(vtable + MESH_PROXY_SLOT) == MESH_PROXY &&
           void_vm_readable(component + MESH_OWN_FOV, 4);
}

/* USkeletalMeshComponent.GetSocketWorldLocationAndRotation as scripts call it:
 * beams and tracers start there. Only first-person weapon meshes (those with the
 * proxy above and an FOV of their own) are meant. */
void __wrap_sub_00E7FDB0(void)
{
    enum { PROPERTY_ADDRESS = 0x1DAC46C };
    uint32_t component = g_ecx, entry = g_esp;
    __real_sub_00E7FDB0();
    int saved_errno = errno;
    float fov, position[3], view[3];
    int32_t rotation[3];
    if (camera_widening > 1 && void_machine_is_owned() && is_weapon_mesh(component)) {
        memcpy(&fov, GPTR(component + MESH_OWN_FOV), sizeof fov);
        /* The original keeps the out parameter's address in its first argument's slot. */
        uint32_t result = MEM32(entry + 8), out = MEM32(entry + 4);
        if (fov > 0 && fov < 180 && result && MEM32(result) && void_vm_writable(out, 12)) {
            void_regs registers;
            uint32_t property[4];
            void_regs_save(&registers);
            memcpy(property, GPTR(PROPERTY_ADDRESS), sizeof property);
            memcpy(position, GPTR(out), sizeof position);
            if (weapon_view(component, view, rotation)) {
                move_from_view_axis(position, view, rotation, camera_widening);
                memcpy(GPTR(out), position, sizeof position);
            }
            memcpy(GPTR(PROPERTY_ADDRESS), property, sizeof property);
            void_regs_load(&registers);
        }
    }
    errno = saved_errno;
}

/* A few effects that stay on a first-person weapon while it fires or charges
 * (Stinger, Link Gun, Bio Rifle, Translocator) are plain UParticleSystemComponents,
 * so nothing moves them into the weapon's projection. The original shows them nearer
 * to the crosshair than their socket, and they are authored for that: the Bio Rifle's
 * globe would be inside the weapon at the socket itself. Only the shift of the wider
 * scene is undone, for their place and their size. */
enum {
    PRIMITIVE_OWNER = 0x4C, PRIMITIVE_DETERMINANT = 0x60, PRIMITIVE_TRANSFORM = 0x70, PRIMITIVE_SCALE = 0x19C,
    ACTOR_COMPONENTS = 0x3C, MESH_ATTACHMENTS = 0x25C, ATTACHMENT_SIZE = 0x30,
    PLAIN_EFFECT_VTABLE = 0x17C15C0
};

/* The scale is an input of the next update too: what was written over it. */
typedef struct { uint32_t component; float original[3], written[3]; uint64_t used; } effect_scale;
static _Thread_local effect_scale effect_scales[32];
static _Thread_local uint64_t effect_scale_clock;

static void restore_effect_scale(uint32_t component)
{
    for (int i = 0; i < 32; ++i) {
        effect_scale *saved = &effect_scales[i];
        if (saved->component != component) continue;
        if (!memcmp(GPTR(component + PRIMITIVE_SCALE), saved->written, sizeof saved->written))
            memcpy(GPTR(component + PRIMITIVE_SCALE), saved->original, sizeof saved->original);
        saved->component = 0;
        saved->used = 0;
        return;
    }
}

static void widen_effect_scale(uint32_t component, double widening)
{
    effect_scale *saved = effect_scales;
    for (int i = 1; i < 32; ++i)
        if (effect_scales[i].used < saved->used) saved = &effect_scales[i];
    saved->component = component;
    saved->used = ++effect_scale_clock;
    memcpy(saved->original, GPTR(component + PRIMITIVE_SCALE), sizeof saved->original);
    for (int i = 0; i < 3; ++i) saved->written[i] = (float)(saved->original[i] * widening);
    memcpy(GPTR(component + PRIMITIVE_SCALE), saved->written, sizeof saved->written);
}

/* The FOV of the first-person weapon mesh the component is attached to, or 0. */
static float attached_weapon_fov(uint32_t component)
{
    uint32_t actor = MEM32(component + PRIMITIVE_OWNER);
    if (!actor || !void_vm_readable(actor + ACTOR_COMPONENTS, 8)) return 0;
    uint32_t list = MEM32(actor + ACTOR_COMPONENTS), count = MEM32(actor + ACTOR_COMPONENTS + 4);
    if (!list || count > 256 || !void_vm_readable(list, count * 4)) return 0;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t mesh = MEM32(list + i * 4);
        if (!is_weapon_mesh(mesh)) continue;
        uint32_t attached = MEM32(mesh + MESH_ATTACHMENTS), attachments = MEM32(mesh + MESH_ATTACHMENTS + 4);
        if (!attached || attachments > 256 || !void_vm_readable(attached, attachments * ATTACHMENT_SIZE)) continue;
        for (uint32_t k = 0; k < attachments; ++k) {
            float fov;
            if (MEM32(attached + k * ATTACHMENT_SIZE) != component) continue;
            memcpy(&fov, GPTR(mesh + MESH_OWN_FOV), sizeof fov);
            return fov > 0 && fov < 180 ? fov : 0;
        }
    }
    return 0;
}

/* UPrimitiveComponent::SetTransformedToWorld. */
void __wrap_sub_00E5F9B0(void)
{
    enum { PROPERTY_ADDRESS = 0x1DAC46C };
    uint32_t component = g_ecx;
    int plain = component && MEM32(component) == PLAIN_EFFECT_VTABLE && void_machine_is_owned();
    if (plain) restore_effect_scale(component);
    __real_sub_00E5F9B0();
    if (!plain || !(camera_widening > 1)) return;
    int saved_errno = errno;
    float fov = attached_weapon_fov(component), view[3], matrix[16], determinant;
    int32_t rotation[3];
    if (fov > 0) {
        void_regs registers;
        uint32_t property[4];
        void_regs_save(&registers);
        memcpy(property, GPTR(PROPERTY_ADDRESS), sizeof property);
        if (weapon_view(component, view, rotation)) {
            static const float origin[3];
            memcpy(matrix, GPTR(component + PRIMITIVE_TRANSFORM), sizeof matrix);
            memcpy(&determinant, GPTR(component + PRIMITIVE_DETERMINANT), sizeof determinant);
            for (int row = 0; row < 3; ++row) move_from_view_axis(matrix + row * 4, origin, rotation, camera_widening);
            move_from_view_axis(matrix + 12, view, rotation, camera_widening);
            determinant = (float)(determinant * camera_widening * camera_widening);
            memcpy(GPTR(component + PRIMITIVE_TRANSFORM), matrix, sizeof matrix);
            memcpy(GPTR(component + PRIMITIVE_DETERMINANT), &determinant, sizeof determinant);
            widen_effect_scale(component, camera_widening);
        }
        memcpy(GPTR(PROPERTY_ADDRESS), property, sizeof property);
        void_regs_load(&registers);
    }
    errno = saved_errno;
}
