// Optional in-between frames for space flight. Switched on the options screen (Alt+O) or with SMOOTH in the [SPACE]
// section. Drawn through the buffers in Mod_Wide.cpp.
//
// The flight loop moves everything a fixed amount per drawn frame, so drawing it faster would speed up the game.
// Instead the game keeps its own rate, and each BRender scene is drawn a second time with every actor placed half
// way between its last two positions. The half way picture is shown first, then the normal one.

#include "pch.h"

#include <vector>
#include <unordered_map>
#include <math.h>

#include "modifications.h"
#include "memwrite.h"
#include "configTools.h"
#include "Mod_Smooth.h"
#include "Mod_Wide.h"
#include "Space3D.h"

// BRender actor offsets
#define ACTOR_NEXT 0x00
#define ACTOR_CHILDREN 0x08
#define ACTOR_PARENT 0x0C
#define ACTOR_TYPE 0x12
#define ACTOR_MODEL 0x18
#define ACTOR_TRANSFORM_TYPE 0x28
#define ACTOR_TRANSFORM 0x2C

// Flight data offsets
#define SPACE_SIZE 0x27D0C
#define SPACE_SHIP_COUNT 0x95
#define SPACE_SHIP_SIZE 0x3A0
#define SPACE_SHIP_ACTOR 0x1210
#define SPACE_VIEW_SHIP 0x27858
#define SPACE_ORIGIN 0x278A4
#define SPACE_FLARES 0x26868
#define SPACE_FLARES_SIZE 0x2C // 10 positions and their count.

#define MAX_ACTORS 8192
#define STATS_UPDATES 300

enum { TRANSFORM_MATRIX34, TRANSFORM_MATRIX34_LP, TRANSFORM_QUAT, TRANSFORM_EULER, TRANSFORM_LOOK_UP, TRANSFORM_TRANSLATION, TRANSFORM_IDENTITY };

// All transform types keep their translation in the last 3 values.
union TRANSFORM {
    float f[12];
    WORD angle[24];
    DWORD raw[12];
};

struct POSE {
    BYTE* actor;
    DWORD parent;
    DWORD model;
    WORD transform_type;
    BYTE type;
    float moved; // distance since the update before, negative when unknown.
    TRANSFORM transform;
};

struct SCENE {
    std::vector<POSE> last;
    std::unordered_map<BYTE*, size_t> last_index;
    bool valid = false;
};

static bool smooth_active = false;
static bool frame_ready = false;
static bool copy_rest = false;

static UINT smooth_width = 0;
static UINT smooth_height = 0;
static BYTE* smooth_colour = nullptr;
static WORD* smooth_depth = nullptr;
static BYTE* scene_colour = nullptr;

static SCENE scenes[2]; // background, main.
static std::vector<std::pair<BYTE*, BYTE>> types_at_begin;
static BYTE* arg_world = nullptr;
static BYTE* arg_camera = nullptr;
static void* arg_colour = nullptr;
static void* arg_depth = nullptr;

// Main scene actors at their half way positions, in the same order as scenes[1].last once it has been drawn.
static std::vector<TRANSFORM> blended;
static std::vector<char> usable;
static bool main_blended = false;

static BYTE* view_actor = nullptr;
static WORD view_type = 0;
static TRANSFORM view_last = { 0 };
static TRANSFORM view_middle = { 0 };
static TRANSFORM view_restore = { 0 };
static float view_moved = -1.0f;
static bool view_valid = false;
static bool view_usable = false;

static BYTE flares_before[SPACE_FLARES_SIZE];
static BYTE flares_after[SPACE_FLARES_SIZE];
static BYTE flares_middle[SPACE_FLARES_SIZE];
static bool flares_valid = false;

static BYTE space_before[SPACE_SIZE];
static BYTE space_after[SPACE_SIZE];
static BYTE aim_flag_before = 0;
static BYTE aim_flag_after = 0;
static int origin_last[3]{ 0 };
static int origin_middle[3]{ 0 };
static bool origin_valid = false;

static BOOL replaying = FALSE;
static DWORD last_rand = 0;
static LARGE_INTEGER replay_start = { 0 };
static double stat_replay = 0.0;
static double stat_compose = 0.0;

static BYTE* p_aim_flag = (BYTE*)0x522DFC;
static void* p_rand = (void*)0x46CA5C;
static void* p_play_sound = (void*)0x43C6A7;

static LARGE_INTEGER timer_frequency = { 0 };
static LARGE_INTEGER scene_start = { 0 };
static LONGLONG wait_deadline = 0;

static UINT stat_updates = 0;
static UINT stat_copied = 0;
static UINT stat_waits = 0;
static UINT stat_late = 0;
static double stat_scene = 0.0;
static double stat_extra = 0.0;
static double stat_extra_max = 0.0;
static double extra_this_update = 0.0;

static BYTE** p_colour_pixels = (BYTE**)0x51F9D4;
static WORD** p_depth_pixels = (WORD**)0x51FA20;
static BYTE** p_background_world = (BYTE**)0x51F9C8;
static DWORD* p_bounds_callback = (DWORD*)0x55ED94;

static void* p_scene_begin = (void*)0x46D517;
static void* p_scene_add = (void*)0x46D6F1;
static void* p_scene_end = (void*)0x46D70B;


//________________________________________________
static double Elapsed_Ms(const LARGE_INTEGER& start) {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (double)(now.QuadPart - start.QuadPart) * 1000.0 / timer_frequency.QuadPart;
}


//________________________________
static void Smooth_Forget_Poses() {
    scenes[0].valid = false;
    scenes[1].valid = false;
    view_valid = false;
    view_usable = false;
    flares_valid = false;
    origin_valid = false;
    main_blended = false;
}


//____________________________________________________________________________
bool Smooth_Begin(UINT width, UINT height, BYTE* in_scene_colour) {

    if (!smooth_colour || width != smooth_width || height != smooth_height) {
        delete[] smooth_colour;
        delete[] smooth_depth;
        smooth_colour = new (std::nothrow) BYTE[width * height];
        smooth_depth = new (std::nothrow) WORD[width * height];
        if (!smooth_colour || !smooth_depth) {
            delete[] smooth_colour;
            delete[] smooth_depth;
            smooth_colour = nullptr;
            smooth_depth = nullptr;
            Debug_Info_Error("Smooth_Begin: out of memory, in-between frames are off.");
            return false;
        }
    }
    smooth_width = width;
    smooth_height = height;
    scene_colour = in_scene_colour;
    smooth_active = true;
    frame_ready = false;
    copy_rest = false;
    Smooth_Forget_Poses();
    Smooth_Clear_Colour();
    Smooth_Clear_Depth();
    Debug_Info("Smooth_Begin");
    return true;
}


//________________
void Smooth_End() {
    smooth_active = false;
    frame_ready = false;
}


//_________________________
void Smooth_Clear_Colour() {
    if (smooth_active)
        memset(smooth_colour, 0, smooth_width * smooth_height);
}


//________________________
void Smooth_Clear_Depth() {
    if (smooth_active)
        memset(smooth_depth, 0xFF, smooth_width * smooth_height * sizeof(WORD));
}


//___________________
BYTE* Smooth_Colour() {
    return smooth_active ? smooth_colour : nullptr;
}


//_______________________
bool Smooth_Take_Frame() {
    if (!smooth_active)
        return false;
    bool ready = frame_ready;
    frame_ready = false;
    main_blended = false;
    // Something other than flight was shown, so the stored positions are out of date.
    if (!ready)
        Smooth_Forget_Poses();
    return ready;
}


// Waits against fixed deadlines, so that a slow update does not delay the frames after it.
//_________________________
void Smooth_Wait(float Hz) {

    LONGLONG period = (LONGLONG)((double)timer_frequency.QuadPart / Hz);
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);

    wait_deadline += period;
    stat_waits++;
    if (now.QuadPart > wait_deadline)
        stat_late++;
    if (now.QuadPart > wait_deadline + period * 2 || wait_deadline > now.QuadPart + period * 2)
        wait_deadline = now.QuadPart;

    while (now.QuadPart < wait_deadline)
        QueryPerformanceCounter(&now);
}


//________________________________________________________________________
static void Scene_Begin(BYTE* world, BYTE* camera, void* colour, void* depth) {
    __asm {
        pushad
        mov eax, world
        mov edx, camera
        mov ebx, colour
        mov ecx, depth
        call p_scene_begin
        popad
    }
}


//__________________________________
static void Scene_Add(BYTE* world) {
    __asm {
        pushad
        mov eax, world
        call p_scene_add
        popad
    }
}


//_______________________
static void Scene_End() {
    __asm {
        pushad
        call p_scene_end
        popad
    }
}


//_________________________________________________________
template <typename F> static void For_Each_Actor(BYTE* actor, UINT& count, F& use) {

    if (++count > MAX_ACTORS)
        return;
    use(actor);
    for (BYTE* child = *(BYTE**)(actor + ACTOR_CHILDREN); child && count <= MAX_ACTORS; child = *(BYTE**)(child + ACTOR_NEXT))
        For_Each_Actor(child, count, use);
}


//______________________________________________________
static float Distance(const TRANSFORM& a, const TRANSFORM& b) {
    float x = a.f[9] - b.f[9], y = a.f[10] - b.f[10], z = a.f[11] - b.f[11];
    return sqrtf(x * x + y * y + z * z);
}


// Returns false if the change is too large to be normal movement.
//______________________________________________________________________________________________________
static bool Blend(WORD type, const TRANSFORM& a, const TRANSFORM& b, float min_cos, TRANSFORM& out) {

    out = b;
    if (type == TRANSFORM_IDENTITY)
        return true;

    for (int i = 9; i < 12; i++)
        out.f[i] = (a.f[i] + b.f[i]) * 0.5f;

    if (type == TRANSFORM_MATRIX34 || type == TRANSFORM_MATRIX34_LP) {
        float trace = 0.0f;
        for (int row = 0; row < 9; row += 3) {
            const float* ra = &a.f[row];
            const float* rb = &b.f[row];
            float length_a = sqrtf(ra[0] * ra[0] + ra[1] * ra[1] + ra[2] * ra[2]);
            float length_b = sqrtf(rb[0] * rb[0] + rb[1] * rb[1] + rb[2] * rb[2]);
            float x = ra[0] + rb[0], y = ra[1] + rb[1], z = ra[2] + rb[2];
            float length = sqrtf(x * x + y * y + z * z);
            if (!(length_a > 0.0f && length_b > 0.0f && length > 0.0f))
                return false;
            trace += (ra[0] * rb[0] + ra[1] * rb[1] + ra[2] * rb[2]) / (length_a * length_b);
            // Keep the row's scale, which a plain average would shrink.
            float scale = (length_a + length_b) * 0.5f / length;
            out.f[row] = x * scale;
            out.f[row + 1] = y * scale;
            out.f[row + 2] = z * scale;
        }
        return (trace - 1.0f) * 0.5f >= min_cos;
    }
    if (type == TRANSFORM_QUAT) {
        float dot = 0.0f, length = 0.0f;
        for (int i = 0; i < 4; i++)
            dot += a.f[i] * b.f[i];
        for (int i = 0; i < 4; i++) {
            out.f[i] = b.f[i] + (dot < 0.0f ? -a.f[i] : a.f[i]);
            length += out.f[i] * out.f[i];
        }
        if (!(length > 0.0f))
            return false;
        length = sqrtf(length);
        for (int i = 0; i < 4; i++)
            out.f[i] /= length;
        return 2.0f * dot * dot - 1.0f >= min_cos;
    }
    if (type == TRANSFORM_EULER) {
        // The 3 angles wrap at 16 bits, the value after them is the rotation order.
        if (a.angle[3] != b.angle[3])
            return false;
        for (int i = 0; i < 3; i++) {
            short change = (short)(b.angle[i] - a.angle[i]);
            if (cosf(change * 3.14159265f / 32768.0f) < min_cos)
                return false;
            out.angle[i] = (WORD)(a.angle[i] + change / 2);
        }
        return true;
    }
    if (type == TRANSFORM_LOOK_UP) {
        for (int i = 0; i < 6; i++)
            out.f[i] = (a.f[i] + b.f[i]) * 0.5f;
    }
    return true;
}


//____________________________________________________________________________________________
static void __cdecl Smooth_Scene_Before(BYTE* world, BYTE* camera, void* colour, void* depth) {

    Wide_3D_Scene_Begin(world != *p_background_world, false);
    if (!smooth_active)
        return;
    arg_world = world;
    arg_camera = camera;
    arg_colour = colour;
    arg_depth = depth;

    // The game changes some actor types between starting and drawing the scene.
    types_at_begin.clear();
    UINT count = 0;
    auto use = [](BYTE* actor) { types_at_begin.push_back({ actor, actor[ACTOR_TYPE] }); };
    For_Each_Actor(world, count, use);

    QueryPerformanceCounter(&scene_start);
}


//______________________________________
static void __cdecl Smooth_Scene_After() {

    Wide_3D_Scene_End(false);
    if (!smooth_active || !arg_world)
        return;
    BYTE* world = arg_world;
    arg_world = nullptr;
    stat_scene += Elapsed_Ms(scene_start);

    LARGE_INTEGER extra_start;
    QueryPerformanceCounter(&extra_start);

    const bool is_main = world != *p_background_world;
    SCENE& scene = scenes[is_main ? 1 : 0];
    if (!is_main) {
        copy_rest = false;
        extra_this_update = 0.0;
    }

    main_blended = false;
    static std::vector<POSE> poses;
    static std::unordered_map<BYTE*, size_t> index;
    poses.clear();
    blended.clear();
    usable.clear();
    index.clear();

    UINT count = 0;
    auto use = [&](BYTE* actor) {
        POSE pose;
        pose.actor = actor;
        pose.parent = *(DWORD*)(actor + ACTOR_PARENT);
        pose.model = *(DWORD*)(actor + ACTOR_MODEL);
        pose.transform_type = *(WORD*)(actor + ACTOR_TRANSFORM_TYPE);
        pose.type = actor[ACTOR_TYPE];
        pose.moved = -1.0f;
        memcpy(&pose.transform, actor + ACTOR_TRANSFORM, sizeof(TRANSFORM));

        TRANSFORM middle = pose.transform;
        bool good = false;
        auto found = scene.valid ? scene.last_index.find(actor) : scene.last_index.end();
        if (found != scene.last_index.end()) {
            const POSE& last = scene.last[found->second];
            if (last.parent == pose.parent && last.model == pose.model && last.type == pose.type && last.transform_type == pose.transform_type) {
                const bool is_camera = actor == arg_camera;
                good = Blend(pose.transform_type, last.transform, pose.transform, is_camera ? 0.9f : 0.5f, middle);
                if (pose.transform_type != TRANSFORM_IDENTITY) {
                    pose.moved = Distance(last.transform, pose.transform);
                    // A sudden jump is a new position, not movement.
                    if (last.moved >= 0.0f && !(pose.moved <= last.moved * 3.0f + 0.001f))
                        good = false;
                }
                else
                    pose.moved = 0.0f;
            }
        }
        index[actor] = poses.size();
        poses.push_back(pose);
        blended.push_back(middle);
        usable.push_back(good);
    };
    For_Each_Actor(world, count, use);

    // If the camera or anything carrying it jumped, there is no sensible half way view.
    bool can_blend = scene.valid && !copy_rest && count <= MAX_ACTORS;
    int depth = 0;
    for (BYTE* actor = arg_camera; can_blend && actor && actor != world; actor = *(BYTE**)(actor + ACTOR_PARENT)) {
        auto found = index.find(actor);
        if (found == index.end() || !usable[found->second] || ++depth > 16)
            can_blend = false;
    }

    if (can_blend) {
        std::vector<std::pair<BYTE*, BYTE>>& begin_types = types_at_begin;

        for (size_t i = 0; i < poses.size(); i++)
            if (usable[i])
                memcpy(poses[i].actor + ACTOR_TRANSFORM, &blended[i], sizeof(TRANSFORM));

        BYTE* colour_pixels = *p_colour_pixels;
        WORD* depth_pixels = *p_depth_pixels;
        DWORD bounds_callback = *p_bounds_callback;
        *p_colour_pixels = smooth_colour;
        *p_depth_pixels = smooth_depth;
        *p_bounds_callback = 0;

        for (auto& entry : begin_types)
            entry.first[ACTOR_TYPE] = entry.second;
        Wide_3D_Scene_Begin(is_main, true);
        Scene_Begin(world, arg_camera, arg_colour, arg_depth);
        for (POSE& pose : poses)
            pose.actor[ACTOR_TYPE] = pose.type;
        Scene_Add(world);
        Scene_End();
        Wide_3D_Scene_End(true);

        for (size_t i = 0; i < poses.size(); i++)
            if (usable[i])
                memcpy(poses[i].actor + ACTOR_TRANSFORM, &poses[i].transform, sizeof(TRANSFORM));
        *p_colour_pixels = colour_pixels;
        *p_depth_pixels = depth_pixels;
        *p_bounds_callback = bounds_callback;

        // Leave BRender's camera matrices as the game's own pass left them.
        for (auto& entry : begin_types)
            entry.first[ACTOR_TYPE] = entry.second;
        Scene_Begin(world, arg_camera, arg_colour, arg_depth);
        for (POSE& pose : poses)
            pose.actor[ACTOR_TYPE] = pose.type;
        Scene_End();
    }
    else {
        memcpy(smooth_colour, scene_colour, smooth_width * smooth_height);
        Wide_3D_Copy_To_In_Between();
        copy_rest = true;
    }

    scene.last.swap(poses);
    scene.last_index.swap(index);
    scene.valid = count <= MAX_ACTORS;

    double extra = Elapsed_Ms(extra_start);
    stat_extra += extra;
    extra_this_update += extra;

    if (!is_main)
        return;

    frame_ready = true;
    main_blended = can_blend;
    if (extra_this_update > stat_extra_max)
        stat_extra_max = extra_this_update;
    if (copy_rest)
        stat_copied++;
    copy_rest = false;
    if (++stat_updates >= STATS_UPDATES) {
        Debug_Info("Smooth: %u updates, normal scene %.2f ms, in-between %.2f ms (max %.2f), not blended %u, late %u of %u frames, %u actors, stars/dust/markers %.2f ms, merging %.2f ms",
            stat_updates, stat_scene / stat_updates, stat_extra / stat_updates, stat_extra_max, stat_copied, stat_late, stat_waits, count,
            stat_replay / stat_updates, stat_compose / stat_updates);
        if (Wide_3D_Is_On())
            Debug_Info("%s", Space3D_Stats());
        stat_replay = stat_compose = 0.0;
        stat_updates = stat_copied = stat_waits = stat_late = 0;
        stat_scene = stat_extra = stat_extra_max = 0.0;
    }
}


// Puts the actors of the main scene at their half way positions, or back again.
//____________________________________________
static void Place_Main_Actors(bool half_way) {
    std::vector<POSE>& poses = scenes[1].last;
    for (size_t i = 0; i < poses.size(); i++)
        if (usable[i])
            memcpy(poses[i].actor + ACTOR_TRANSFORM, half_way ? &blended[i] : &poses[i].transform, sizeof(TRANSFORM));
}


// Stars and dust are drawn before the scenes, from the transform of the ship holding the view.
//________________________________________
static void Update_View(BYTE* space) {

    view_usable = false;
    int ship = *(int*)(space + SPACE_VIEW_SHIP);
    if (ship < 0 || ship >= SPACE_SHIP_COUNT) {
        view_valid = false;
        return;
    }
    BYTE* actor = *(BYTE**)(space + ship * SPACE_SHIP_SIZE + SPACE_SHIP_ACTOR);
    WORD type = *(WORD*)(actor + ACTOR_TRANSFORM_TYPE);
    TRANSFORM now;
    memcpy(&now, actor + ACTOR_TRANSFORM, sizeof(TRANSFORM));

    float moved = -1.0f;
    if (view_valid && actor == view_actor && type == view_type) {
        moved = Distance(view_last, now);
        view_usable = Blend(type, view_last, now, 0.9f, view_middle);
        if (view_moved >= 0.0f && !(moved <= view_moved * 3.0f + 0.001f))
            view_usable = false;
    }
    view_actor = actor;
    view_type = type;
    view_last = now;
    view_moved = moved;
    view_valid = true;
}


//______________________________________________________
void Smooth_Before_Draw(LAYER_KIND kind, BYTE* space) {

    if (kind == LAYER_STARS) {
        Update_View(space);
        flares_valid = false;
        memcpy(flares_before, space + SPACE_FLARES, SPACE_FLARES_SIZE);
    }
    else if (kind == LAYER_MARKERS) {
        int* origin = (int*)(space + SPACE_ORIGIN);
        for (int i = 0; i < 3; i++) {
            origin_middle[i] = origin_valid ? origin_last[i] + (origin[i] - origin_last[i]) / 2 : origin[i];
            origin_last[i] = origin[i];
        }
        origin_valid = true;
        if (main_blended) {
            memcpy(space_before, space, SPACE_SIZE);
            aim_flag_before = *p_aim_flag;
        }
    }
}


//_______________________________________________________
bool Smooth_Replay_Begin(LAYER_KIND kind, BYTE* space) {

    QueryPerformanceCounter(&replay_start);

    switch (kind) {
    case LAYER_STARS:
        // Drawing the stars also lists the lens flares, so make a second list.
        if (!view_usable)
            return false;
        memcpy(flares_after, space + SPACE_FLARES, SPACE_FLARES_SIZE);
        memcpy(space + SPACE_FLARES, flares_before, SPACE_FLARES_SIZE);
        [[fallthrough]];
    case LAYER_DUST:
        if (!view_usable)
            return false;
        memcpy(&view_restore, view_actor + ACTOR_TRANSFORM, sizeof(TRANSFORM));
        memcpy(view_actor + ACTOR_TRANSFORM, &view_middle, sizeof(TRANSFORM));
        return true;
    case LAYER_MARKERS:
        // This also counts down the lock on and stores the target position, so everything it changes is put back.
        if (!main_blended)
            return false;
        memcpy(space_after, space, SPACE_SIZE);
        aim_flag_after = *p_aim_flag;
        memcpy(space, space_before, SPACE_SIZE);
        *p_aim_flag = aim_flag_before;
        memcpy(space + SPACE_ORIGIN, origin_middle, sizeof(origin_middle));
        Place_Main_Actors(true);
        replaying = TRUE;
        return true;
    case LAYER_FLARES:
        if (!main_blended || !flares_valid)
            return false;
        memcpy(flares_after, space + SPACE_FLARES, SPACE_FLARES_SIZE);
        memcpy(space + SPACE_FLARES, flares_middle, SPACE_FLARES_SIZE);
        return true;
    }
    return false;
}


//____________________________________________________
void Smooth_Replay_End(LAYER_KIND kind, BYTE* space) {

    switch (kind) {
    case LAYER_STARS:
        memcpy(flares_middle, space + SPACE_FLARES, SPACE_FLARES_SIZE);
        memcpy(space + SPACE_FLARES, flares_after, SPACE_FLARES_SIZE);
        flares_valid = true;
        [[fallthrough]];
    case LAYER_DUST:
        memcpy(view_actor + ACTOR_TRANSFORM, &view_restore, sizeof(TRANSFORM));
        break;
    case LAYER_MARKERS:
        replaying = FALSE;
        Place_Main_Actors(false);
        memcpy(space, space_after, SPACE_SIZE);
        *p_aim_flag = aim_flag_after;
        break;
    case LAYER_FLARES:
        memcpy(space + SPACE_FLARES, flares_after, SPACE_FLARES_SIZE);
        break;
    }
    stat_replay += Elapsed_Ms(replay_start);
}


//____________________
double Smooth_Now_Ms() {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (double)now.QuadPart * 1000.0 / timer_frequency.QuadPart;
}


//__________________________________
void Smooth_Stat_Compose(double ms) {
    stat_compose += ms;
}


// The markers flicker at random when the display is damaged. Use the same result for both pictures.
//___________________________________________________
static void __declspec(naked) marker_rand_hook(void) {
    __asm {
        cmp replaying, 0
        jne same_again
        call p_rand
        mov last_rand, eax
        ret
        same_again:
        mov eax, last_rand
        ret
    }
}


// The lock on sound, only wanted once.
//____________________________________________________
static void __declspec(naked) marker_sound_hook(void) {
    __asm {
        cmp replaying, 0
        jne skip_sound
        jmp p_play_sound
        skip_sound:
        ret
    }
}


//_____________________________________________________
static void __declspec(naked) scene_begin_hook(void) {
    __asm {
        pushad
        push ecx
        push ebx
        push edx
        push eax
        call Smooth_Scene_Before
        add esp, 0x10
        popad
        jmp p_scene_begin
    }
}


//___________________________________________________
static void __declspec(naked) scene_end_hook(void) {
    __asm {
        call p_scene_end
        pushad
        call Smooth_Scene_After
        popad
        ret
    }
}


// The hooks do nothing until Smooth_Begin is called.
//__________________________
void Modifications_Smooth() {

    QueryPerformanceFrequency(&timer_frequency);

    FuncReplace32(0x453B56, 0x018F02, (DWORD)&marker_rand_hook);
    FuncReplace32(0x453EAF, 0xFFFE87F4, (DWORD)&marker_sound_hook);

    FuncReplace32(0x439A58, 0x033ABB, (DWORD)&scene_begin_hook);
    FuncReplace32(0x439AA5, 0x033A6E, (DWORD)&scene_begin_hook);
    FuncReplace32(0x43BC0F, 0x031904, (DWORD)&scene_begin_hook);
    FuncReplace32(0x43BC5C, 0x0318B7, (DWORD)&scene_begin_hook);
    FuncReplace32(0x439A67, 0x033CA0, (DWORD)&scene_end_hook);
    FuncReplace32(0x439ABC, 0x033C4B, (DWORD)&scene_end_hook);
    FuncReplace32(0x43BC1E, 0x031AE9, (DWORD)&scene_end_hook);
    FuncReplace32(0x43BC6B, 0x031A9C, (DWORD)&scene_end_hook);
}
