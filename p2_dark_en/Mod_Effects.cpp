#include "pch.h"

#ifndef EFFECTS_BUILD
#define EFFECTS_BUILD 51
#endif

#include <cmath>
#include <vector>
#include <unordered_map>

#include "Mod_Effects.h"
#include <atomic>
#include "Mod_Guns.h"
#include "Mod_Smooth.h"
#include "Mod_Wide.h"
#include "Space3D.h"
#include "Blast.h"
#include <algorithm>
#include "configTools.h"
#include "memwrite.h"
#include "modifications.h"

// The game shows an explosion by copying a small picture to the place on its 640x480 screen where the exploding object
// is. In a larger view that place is usually outside those 640x480 pixels, so the explosion was not seen. Here the
// same pictures are put in the 3D scene instead, with a size that depends on the distance.
// The same is used for hits on a ship's hull and for sparks, smoke and fire on damaged ships.

#include "engines.h"

#define SHIP_COUNT 0x95
#define SHIP_SIZE 0x3A0
#define SHIP_RECORD 0x11E8          // start of the first ship's record in the space structure
#define SPACE_ORIGIN 0x278A4
#define SPACE_PLAYER 0x2785C
#define SPACE_VIEW_SHIP 0x27858
#define SPACE_NO_MARKERS 0x278D0

// in a ship's record
#define REC_TYPE 0x00
#define REC_ACTOR 0x28
#define REC_TARGET 0x30
#define REC_POSITION 0x94
#define REC_WANTED_SPEED 0xB0
#define REC_BURNER 0xE8             // the player's afterburner is on
#define REC_SPEED 0xCC              // forward speed
#define REC_SCREEN_X 0xEA
#define REC_SCREEN_Y 0xEC
#define REC_FRAME 0xEE
#define REC_SHIELDS 0xF6
#define REC_HULL 0xFE
#define REC_STATE 0x106
#define STATE_DYING 0x20
#define STATE_NO_GUNS 0x04
#define REC_GUNS 0x188              // 8 kinds of shot, 8 bytes apart, -1 after the last
#define REC_ON_SCREEN 0x398

#define ACTOR_PARENT 0x0C
#define ACTOR_VISIBLE 0x12
#define ACTOR_MODEL 0x18
#define ACTOR_MATRIX 0x2C           // rows right, up, back, position
#define MODEL_RADIUS 0x28
#define MODEL_BOUNDS 0x2C           // smallest x, y, z then largest
#define MODEL_VERTEX_COUNT 0x44
#define MODEL_VERTICES 0x4C
#define VERTEX_SIZE 0x28

#define TYPE_EXPLOSION 0x42
#define TYPE_WARP 0x43              // the flash when a ship jumps away

#define SHOT_SIZE 0x1C
#define PLAYER_SHOTS 0x42
#define SHOTS 0x22E08
#define SHOT_COUNT 200
#define FIRST_BOLT 0x39             // the kinds of shot are types too
#define FIRST_MISSILE 0x2B
#define LAST_MISSILE 0x33

#define MODEL_TYPES 0x80
#define MAX_PARTICLES 1200

static void* p_draw_shape = (void*)0x41305A;
static void* p_add_effect = (void*)0x4401C4;
static void* p_fire_shot = (void*)0x44CBB8;
static void* p_shot_fired = (void*)0x46A280;
static void* p_move_ship = (void*)0x452E20;
static void* p_free_effects = (void*)0x43EC80;
static void* p_after_model = (void*)0x44BEE6;

static bool damage_on = true;
static int aim_level = AIM_OFF;
static bool range_mark_on = true;
static bool threat_mark_on = true;
static bool engines_on = true;
static bool weapons_on = true;
static std::atomic<bool> weapon_pack_on{ true };
void Effects_Set_Weapon_Pack(bool on) { weapon_pack_on.store(on, std::memory_order_relaxed); }
static bool Weapons_On() { return weapons_on && weapon_pack_on.load(std::memory_order_relaxed); }
static bool dust_on = true;
static bool blasts_on = true;

// The game's own series of pictures: first picture, how many.
struct SERIES { int first; int count; };
static const SERIES FIRE[]{ { 537, 17 }, { 491, 19 }, { 455, 16 } };
static const SERIES SPARKS{ 472, 18 };
static const SERIES SMALL_SPARKS{ 421, 13 };
static const SERIES SMOKE[]{ { 528, 8 }, { 443, 8 } };
static const SERIES FLASH{ 435, 19 };

// Width of the sparks of a hit on bare hull and of a damaged side, as part of the ship's size.
#if EFFECTS_BUILD >= 19
static const float HIT_SPARKS = 0.3f, HIT_SMALL_SPARKS = 0.45f, STRAY_SPARKS = 0.2f;
#else
static const float HIT_SPARKS = 0.9f, HIT_SMALL_SPARKS = 1.3f, STRAY_SPARKS = 0.4f;
#endif

struct VEC { float x, y, z; };
static VEC operator+(VEC a, VEC b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
static VEC operator-(VEC a, VEC b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
static VEC operator*(VEC a, float s) { return { a.x * s, a.y * s, a.z * s }; }
static float Dot(VEC a, VEC b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static float Length(VEC a) { return sqrtf(Dot(a, a)); }
static VEC Cross(VEC a, VEC b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }

struct PARTICLE {
    int ship;
    bool on_hull;           // place is in the ship's own axes, else in world axes from the ship's position
    VEC place;
    VEC speed;              // per update
    SERIES series;
    int age;                // below 0: not started
    int updates_per_picture;
    float pixel_size;       // size of one picture pixel in the world
    float growth;           // per update
    float angle;
};

struct SHIP_STATE {
    WORD type;
    float radius;
    float blast_radius;     // for explosions
    VEC position;
    VEC movement;
    short hull[4];
    bool has_mark[4];
    VEC mark[4];            // the last place hit on each side
    int since_smoke[4];
};

static SHIP_STATE ships[SHIP_COUNT];
static std::vector<PARTICLE> particles;

// Where a ship was at one update.
struct POSE {
    VEC position;
    VEC right, up, back;
    float strength;
};

#define TRAIL_POSES 22

// A longer move in one update is a new place. On arrival the game puts the player at the new point and one update later
// 200 units back, less its speed.
#if EFFECTS_BUILD >= 31
#define JUMP_LENGTH 100.0f
#else
#define JUMP_LENGTH 200.0f
#endif

struct ENGINE_STATE {
    const ENGINE_SHIP* engines;     // null for what has none
    float thrust;
    float burner;
    int pose_count;
    POSE poses[TRAIL_POSES];        // the newest first
};
static ENGINE_STATE engine_states[SHIP_COUNT];
static const float FLAME_TINT[3]{ 1.0f, 0.40f, 0.10f };
static const BYTE* current_space = nullptr;

// By kind of shot. Looks, sizes and colours by the ship-model session, the colours those of the original pictures.
static const SPACE3D_BOLT BOLTS[]{
    { 0.026f, 1.86f, 0.0f, 0.0f, { 0.85f, 0.35f, 1.00f } },
    { 0.026f, 1.86f, 0.0f, 0.0f, { 0.10f, 0.85f, 0.95f } },
    { 0.030f, 1.86f, 0.0f, 1.0f, { 0.25f, 0.55f, 1.00f } },
    { 0.045f, 1.86f, 0.0f, 0.0f, { 0.20f, 1.00f, 0.25f } },
    { 0.045f, 1.86f, 0.0f, 0.0f, { 0.18f, 0.50f, 1.00f } },
    { 0.060f, 1.10f, 0.0f, 0.0f, { 1.00f, 0.16f, 0.12f } },
    { 0.110f, 1.30f, 0.0f, 2.0f, { 1.00f, 0.42f, 0.08f } },
    { 0.055f, 1.86f, 0.85f, 0.0f, { 1.00f, 0.75f, 0.12f } },
    { 0.055f, 1.86f, 0.85f, 0.0f, { 1.00f, 0.16f, 0.12f } },
};
#define BOLT_KINDS (int)(sizeof(BOLTS) / sizeof(BOLTS[0]))

struct SHOT { const BYTE* actor; int kind; bool gives_light; };
static SHOT shots[SHOT_COUNT];

struct HIT_FLASH { int ship; VEC place, out; float radius; int age, life; SPACE3D_FLASH_STYLE style; float seed; };
static std::vector<HIT_FLASH> flashes;
#define MAX_FLASHES 200

// The smoke behind one missile. It stays for a while when the missile is gone.
#define SMOKE_UPDATES 45
struct PUFF { VEC position; float along; int age; };
struct SMOKE_TRAIL { int ship; float seed; int count; PUFF puffs[SMOKE_UPDATES]; };   // the newest first
static std::vector<SMOKE_TRAIL> smokes;

// How the camera sees points given in the axes of the ship it is on.
struct CAMERA { bool is_known; float lens[4]; bool is_new; int ship; float to_screen[16]; float eye[3]; };
static CAMERA smoke_camera;

// Dust stands still in space: some places in a cube, repeated all around the camera.
#define DUST_COUNT 24
#define DUST_CUBE 32.0f
struct DUST { int ship; VEC last; VEC movement; VEC offset; float speed; };   // "offset" is how far the zero point has moved
static DUST dust;
static int last_origin[3];
static DWORD random_state = 0x2F6E2B1;

struct WRECK { VEC position; float radius; int age; VEC movement; bool is_missile; };
static std::vector<WRECK> wrecks;

// These go on when the game's own explosion has ended.
struct BLAST { VEC position; VEC movement; float radius; int age; float seed; bool is_missile; };
static std::vector<BLAST> blasts;

// Jumps: ships which went, and the player's own arrival.
#define ARRIVAL_SECONDS 0.7f
struct JUMP { VEC position; VEC along; float radius; int age; float seed; };
static std::vector<JUMP> jumps;
static int arrival_age = -1;            // updates since the player arrived, or -1
static int player_point = -1;           // navigation point at the last update
static int effect_updates = 0;          // since the start, for things which keep moving
#define MAX_BLASTS 24
#define UPDATES_PER_SECOND 30.0f

struct PICTURE {
    std::vector<BYTE> pixels;
    int width, height, left, top;
};
static std::unordered_map<int, PICTURE> pictures_by_number;
static const BYTE* pictures_from = nullptr;


//____________________________________________________________
template <typename T> static T Read(const void* from, int offset) {
    T value;
    memcpy(&value, (const BYTE*)from + offset, sizeof(T));
    return value;
}


//_____________________
static float Random() {
    random_state = random_state * 1664525u + 1013904223u;
    return (random_state >> 8) / 16777216.0f;
}


//_____________________________________________________
static VEC Random_Vec(float size) {
    return VEC{ Random() - 0.5f, Random() - 0.5f, Random() - 0.5f } * (size * 2.0f);
}


//____________________________________________________________
static int Max_Hull(WORD type) {
    return type < 0x8F && *(BYTE*)(0x4C6919 + type * 0x48) ? *(short*)(0x4C6952 + type * 0x48) : 0;
}


//____________________________________________________________
static const BYTE* Actor_Model(const BYTE* record) {
    const BYTE* actor = Read<const BYTE*>(record, REC_ACTOR);
    return actor ? Read<const BYTE*>(actor, ACTOR_MODEL) : nullptr;
}


// Unpacks one of the game's pictures. Colour 0 is see-through. One empty pixel is kept on each edge.
//____________________________________________________________
static const PICTURE* Get_Picture(int number) {

    const BYTE* shapes = *(const BYTE**)0x51F9F4;
    if (!shapes || number < 0 || number >= Read<int>(shapes, 4))
        return nullptr;
    if (shapes != pictures_from) {
        pictures_by_number.clear();
        pictures_from = shapes;
    }
    auto found = pictures_by_number.find(number);
    if (found != pictures_by_number.end())
        return found->second.pixels.empty() ? nullptr : &found->second;

    PICTURE& picture = pictures_by_number[number];
    const BYTE* shape = shapes + Read<int>(shapes, 8 + number * 8);
    const int left = Read<int>(shape, 8), top = Read<int>(shape, 12), right = Read<int>(shape, 16), bottom = Read<int>(shape, 20);
    picture.width = right - left + 3;
    picture.height = bottom - top + 3;
    picture.left = left - 1;
    picture.top = top - 1;
    if (picture.width < 3 || picture.height < 3 || picture.width > 1024 || picture.height > 1024)
        return nullptr;
    picture.pixels.assign(picture.width * picture.height, 0);

    struct { BYTE* pixels; int right; int bottom; int more[4]; } image{ picture.pixels.data(), picture.width - 1, picture.height - 1 };
    struct { void* image; int left; int top; int right; int bottom; } rect{ &image, 0, 0, picture.width - 1, picture.height - 1 };
    // Without noting the area as changed on the screen.
    const DWORD note_areas = *(DWORD*)0x4B60F0;
    *(DWORD*)0x4B60F0 = 0;
    ((int(__cdecl*)(void*, const void*, int, int, int))p_draw_shape)(&rect, shapes, number, 1 - left, 1 - top);
    *(DWORD*)0x4B60F0 = note_areas;
    return &picture;
}


// Where a point in a model's own axes is on the screen, from BRender's matrix for that model.
struct PLACE {
    float x, y, z, w;
    float scale_x, scale_y, scale_z;
};

//____________________________________________________________
static PLACE Project(VEC point) {

    const float* m = (const float*)0x55D668;
    PLACE place;
    place.x = point.x * m[0] + point.y * m[4] + point.z * m[8] + m[12];
    place.y = point.x * m[1] + point.y * m[5] + point.z * m[9] + m[13];
    place.z = point.x * m[2] + point.y * m[6] + point.z * m[10] + m[14];
    place.w = point.x * m[3] + point.y * m[7] + point.z * m[11] + m[15];
    const VEC column_x{ m[0], m[4], m[8] }, column_y{ m[1], m[5], m[9] }, column_z{ m[2], m[6], m[10] }, column_w{ m[3], m[7], m[11] };
    const float depth = max(Dot(column_w, column_w), 1e-12f);
    place.scale_x = sqrtf(Dot(column_x, column_x) / depth);
    place.scale_y = sqrtf(Dot(column_y, column_y) / depth);
    place.scale_z = Dot(column_z, column_w) / depth;
    return place;
}


// Copies a picture into the game's own 8-bit view, for the original 3D graphics.
//____________________________________________________________
static void Copy_Picture(const PICTURE& picture, const PLACE& place, float pixel_size) {

    BYTE* pixels = *(BYTE**)0x51F9D4;
    const int row_bytes = *(WORD*)0x51F9E0, width = *(WORD*)0x51F9E8, height = *(WORD*)0x51F9EA;
    if (!pixels || !width || !height)
        return;
    const float x = (place.x / place.w * 0.5f + 0.5f) * width, y = (0.5f - place.y / place.w * 0.5f) * height;
    const float scale_x = pixel_size * place.scale_x / place.w * width * 0.5f, scale_y = pixel_size * place.scale_y / place.w * height * 0.5f;
    if (!(scale_x > 0.0f && scale_y > 0.0f && fabsf(x) < 1e6f && fabsf(y) < 1e6f && scale_x < 1e3f && scale_y < 1e3f))
        return;
    const int left = max((int)floorf(x + picture.left * scale_x), 0), right = min((int)ceilf(x + (picture.left + picture.width) * scale_x), width);
    const int top = max((int)floorf(y + picture.top * scale_y), 0), bottom = min((int)ceilf(y + (picture.top + picture.height) * scale_y), height);
    if (left >= right || top >= bottom)
        return;
    for (int to_y = top; to_y < bottom; to_y++) {
        const int from_y = (int)floorf((to_y + 0.5f - y) / scale_y) - picture.top;
        if (from_y < 0 || from_y >= picture.height)
            continue;
        for (int to_x = left; to_x < right; to_x++) {
            const int from_x = (int)floorf((to_x + 0.5f - x) / scale_x) - picture.left;
            if (from_x < 0 || from_x >= picture.width)
                continue;
            const BYTE pixel = picture.pixels[from_y * picture.width + from_x];
            if (pixel)
                pixels[to_y * row_bytes + to_x] = pixel;
        }
    }
    // Without the wide view, the game only clears the areas it knows have changed.
    int& count = *(int*)0x4B60FC;
    if (!Wide_Is_Active() && *(DWORD*)0x4B60F0 && count < 0x320) {
        const int area[4]{ left, top, right - 1, bottom - 1 };
        memcpy(*(BYTE**)0x4B9300 + count * 16, area, sizeof(area));
        count++;
    }
}


//____________________________________________________________
static bool Is_Smoke(int number) {
    for (const SERIES& series : SMOKE)
        if (number >= series.first && number < series.first + series.count)
            return true;
    return false;
}


// smallest: no smaller on the screen than this part of the picture's own size at 640x480.
//____________________________________________________________
static void Draw_Picture(int number, VEC point, float pixel_size, float angle, float smallest) {

    const PLACE place = Project(point);
    if (!(place.w > 0.4f) || !(place.scale_y > 0.0f))
        return;
    const PICTURE* picture = Get_Picture(number);
    if (!picture)
        return;
    pixel_size = max(pixel_size, smallest * place.w * 2.0f / (480.0f * place.scale_y));

    if (!Wide_3D_Is_On()) {
        Copy_Picture(*picture, place, pixel_size);
        return;
    }
    // Nearer than the point itself by part of its size, so that it is not half inside the ship.
    const float nearer = min(pixel_size * picture->width * 0.4f, place.w * 0.7f);
    const float near_w = place.w - nearer;
    const float near_z = place.z - nearer * place.scale_z;
    const float c = cosf(angle) * pixel_size, s = sinf(angle) * pixel_size;
    const float to_screen[16]{
        c * place.scale_x, s * place.scale_y, 0.0f, 0.0f,
        -s * place.scale_x, c * place.scale_y, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f,
        place.x, place.y, near_z / near_w * place.w, place.w };
    Space3D_Add_Sprite(number, picture->pixels.data(), picture->width, picture->height, (float)picture->left, (float)-picture->top, to_screen, Is_Smoke(number) ? 0.0f : 1.0f);
}


// The engines of a ship, by the name of its model without the "_d1" for its detail.
//____________________________________________________________
static const ENGINE_SHIP* Find_Engines(const BYTE* model) {

    const char* name = model ? Read<const char*>(model, 0) : nullptr;
    if (!name)
        return nullptr;
    for (const ENGINE_SHIP& ship : ENGINE_SHIPS) {
        const size_t length = strlen(ship.model);
        if (!_strnicmp(name, ship.model, length) && (!name[length] || name[length] == '_' || name[length] == '.'))
            return &ship;
    }
    return nullptr;
}


//____________________________________________________________
static bool Is_Missile(int type) {
    return type >= FIRST_MISSILE && type <= LAST_MISSILE;
}


//____________________________________________________________
static void Add_Flash(int ship, VEC place, VEC out, float radius, int life, SPACE3D_FLASH_STYLE style, int age) {
    if (flashes.size() < MAX_FLASHES)
        flashes.push_back({ ship, place, Length(out) > 0.0f ? out : VEC{ 0.0f, 0.0f, 1.0f }, radius, age, life, style, Random() });
}


// Where a missile's engine is.
//____________________________________________________________
static VEC Missile_Tail(int index, const BYTE* actor) {
    const VEC* m = (const VEC*)(actor + ACTOR_MATRIX);
    const ENGINE_SHIP* engines = engine_states[index].engines;
    return m[3] + m[2] * (engines ? ENGINES[engines->first].place[2] : 0.6f);
}


//____________________________________________________________
static void Update_Shots(const BYTE* space) {

    for (int i = 0; i < SHOT_COUNT; i++) {
        const BYTE* record = space + SHOTS + i * SHOT_SIZE;
        SHOT& shot = shots[i];
        shot = { Read<const BYTE*>(record, 4), Read<short>(record, 0) - FIRST_BOLT, false };
        const VEC* position = Read<const VEC*>(record, 0x0C);
        if (shot.kind < 0 || shot.kind >= BOLT_KINDS || !shot.actor || !position) {
            shot.actor = nullptr;
            continue;
        }
        for (int k = 0; k < SHIP_COUNT && !shot.gives_light; k++)
            shot.gives_light = ships[k].type && ships[k].radius > 0.0f && Length(ships[k].position - *position) < ships[k].radius + 3.0f;
    }
}


//____________________________________________________________
static void Update_Smoke(const BYTE* space, const bool* jumped, VEC shift) {

    for (SMOKE_TRAIL& smoke : smokes) {
        for (int i = 0; i < smoke.count; i++) {
            smoke.puffs[i].position = smoke.puffs[i].position - shift;
            smoke.puffs[i].age++;
        }
        while (smoke.count && smoke.puffs[smoke.count - 1].age >= SMOKE_UPDATES)
            smoke.count--;
        if (smoke.ship >= 0 && (jumped[smoke.ship] || !Is_Missile(ships[smoke.ship].type)))
            smoke.ship = -1;
    }
    for (size_t i = 0; i < smokes.size();) {
        if (smokes[i].ship < 0 && !smokes[i].count) {
            smokes[i] = smokes.back();
            smokes.pop_back();
        }
        else
            i++;
    }
    for (int i = 0; i < SHIP_COUNT; i++) {
        const BYTE* record = space + SHIP_RECORD + i * SHIP_SIZE;
        if (!Is_Missile(ships[i].type) || !Read<const BYTE*>(record, REC_ACTOR) || !Read<const VEC*>(record, REC_POSITION))
            continue;
        SMOKE_TRAIL* smoke = nullptr;
        for (SMOKE_TRAIL& one : smokes)
            if (one.ship == i)
                smoke = &one;
        if (!smoke) {
            smokes.push_back({ i, Random() });
            smoke = &smokes.back();
        }
        const VEC tail = Missile_Tail(i, Read<const BYTE*>(record, REC_ACTOR));
        const float along = smoke->count ? smoke->puffs[0].along + Length(tail - smoke->puffs[0].position) : 0.0f;
        smoke->count = min(smoke->count, SMOKE_UPDATES - 1);
        memmove(smoke->puffs + 1, smoke->puffs, smoke->count * sizeof(PUFF));
        smoke->puffs[0] = { tail, along, 0 };
        smoke->count++;
    }
}


// The matrices are those of the object "actor".
//____________________________________________________________
static void Find_Camera(const BYTE* actor) {

    const int ship = Read<int>(current_space, SPACE_VIEW_SHIP);
    const BYTE* from = ship >= 0 && ship < SHIP_COUNT ? Read<const BYTE*>(current_space + SHIP_RECORD + ship * SHIP_SIZE, REC_ACTOR) : nullptr;
    if (!from)
        return;
    const VEC* m = (const VEC*)(actor + ACTOR_MATRIX);
    const VEC* v = (const VEC*)(from + ACTOR_MATRIX);
    const float* s = (const float*)0x55D668;
    for (int row = 0; row < 4; row++) {
        const VEC to = row < 3 ? v[row] : v[3] - m[3];
        for (int k = 0; k < 4; k++)
            smoke_camera.to_screen[row * 4 + k] = Dot(to, m[0]) * s[k] + Dot(to, m[1]) * s[4 + k] + Dot(to, m[2]) * s[8 + k] + (row == 3 ? s[12 + k] : 0.0f);
    }
    // What the camera does with depth and size, the same for every object: the screen matrix without the view.
    const float* seen = (const float*)0x55D6E8;
    for (int k = 0; k < 3; k++) {
        float sum = 0.0f, size = 0.0f;
        for (int row = 0; row < 3; row++) {
            sum += seen[row * 3 + k] * s[row * 4 + k];
            size += seen[row * 3 + k] * seen[row * 3 + k];
        }
        smoke_camera.lens[k] = size > 0.0f ? sum / size : 0.0f;
    }
    smoke_camera.lens[3] = s[14] - smoke_camera.lens[2] * seen[11];
    float eye[3];
    Space3D_Eye((const float*)0x55D6E8, eye);
    const VEC place = m[0] * eye[0] + m[1] * eye[1] + m[2] * eye[2] + m[3] - v[3];
    for (int k = 0; k < 3; k++)
        smoke_camera.eye[k] = Dot(place, v[k]);
    smoke_camera.ship = ship;
    smoke_camera.is_known = smoke_camera.is_new = true;
}


//____________________________________________________________
static void Update_Dust(const BYTE* space, VEC shift) {

    const int ship = Read<int>(space, SPACE_VIEW_SHIP);
    const VEC* position = ship >= 0 && ship < SHIP_COUNT ? Read<const VEC*>(space + SHIP_RECORD + ship * SHIP_SIZE, REC_POSITION) : nullptr;
    dust.offset = dust.offset + shift;
    for (float* part : { &dust.offset.x, &dust.offset.y, &dust.offset.z })
        *part = fmodf(*part, DUST_CUBE);
    if (!position)
        return;
    dust.movement = *position - (dust.last - shift);
    if (ship != dust.ship || !(Length(dust.movement) < JUMP_LENGTH))
        dust.movement = {};
    dust.ship = ship;
    dust.last = *position;
    const int player = Read<int>(space, SPACE_PLAYER);
    const float top_speed = player >= 0 && player < SHIP_COUNT ? *(float*)(0x4C6924 + Read<WORD>(space + SHIP_RECORD + player * SHIP_SIZE, REC_TYPE) * 0x48) : 0.0f;
    dust.speed = top_speed > 0.0f ? min(Length(dust.movement) / top_speed, 1.0f) : 0.0f;
}


//____________________________________________________________
static float Smooth_Step(float from, float to, float x) {
    x = max(0.0f, min((x - from) / (to - from), 1.0f));
    return x * x * (3.0f - 2.0f * x);
}


// From the middle of a cube, whichever copy is near.
//____________________________________________________________
static float Wrap_Dust(float x) {
    x = fmodf(x, DUST_CUBE);
    return (x < 0.0f ? x + DUST_CUBE : x) - DUST_CUBE * 0.5f;
}


// v: matrix of the ship the camera is on.
//____________________________________________________________
static void Draw_Dust(const VEC* v) {

    static struct { VEC place; float strength; bool is_warm; } spots[DUST_COUNT];
    static bool is_made = false;
    if (!is_made) {
        is_made = true;
        DWORD state = 7;
        const auto next = [&state] { state = state * 1664525 + 1013904223; return (state >> 8) / 16777216.0f; };
        for (int i = 0; i < DUST_COUNT; i++) {
            auto& spot = spots[i];
            // One in each of 3 x 2 x 4 parts, so that no side of the cube is empty.
            spot.place = { (i % 3 + next()) / 3.0f * DUST_CUBE, (i / 3 % 2 + next()) / 2.0f * DUST_CUBE, (i / 6 + next()) / 4.0f * DUST_CUBE };
            spot.is_warm = next() >= 0.72f;
            spot.strength = 0.45f + 0.55f * next();
        }
    }
    const float* eye = smoke_camera.eye;
    const VEC camera = v[3] + v[0] * eye[0] + v[1] * eye[1] + v[2] * eye[2] + dust.offset;
    static SPACE3D_SPECK specks[DUST_COUNT * 27];
    int count = 0;
    for (const auto& spot : spots) {
        const VEC nearest{ Wrap_Dust(spot.place.x - camera.x), Wrap_Dust(spot.place.y - camera.y), Wrap_Dust(spot.place.z - camera.z) };
        for (int cell = 0; cell < 27; cell++) {
            const VEC way = nearest + VEC{ cell % 3 - 1.0f, cell / 3 % 3 - 1.0f, cell / 9 - 1.0f } * DUST_CUBE;
            const float distance = Length(way);
            const float strength = spot.strength * (0.45f + 0.75f * dust.speed) * Smooth_Step(1.2f, 4.0f, distance) * (1.0f - Smooth_Step(30.0f, 47.0f, distance));
            if (strength < 0.01f)
                continue;
            SPACE3D_SPECK& speck = specks[count++];
            for (int k = 0; k < 3; k++)
                speck.place[k] = eye[k] + Dot(way, v[k]);
            speck.strength = strength;
            static const float tints[2][3]{ { 0.62f, 0.72f, 0.88f }, { 0.90f, 0.76f, 0.58f } };
            memcpy(speck.tint, tints[spot.is_warm], sizeof(speck.tint));
        }
    }
    const float length = Length(dust.movement);
    const VEC way = length > 0.001f ? dust.movement * (1.0f / length) : v[2];
    const float direction[3]{ Dot(way, v[0]), Dot(way, v[1]), Dot(way, v[2]) };
    Space3D_Add_Dust(smoke_camera.to_screen, eye, specks, count, direction, length * 0.8f);
}


// The game's own dust is left out while this is drawn. Until the camera is known, the game's own shows.
//____________________________________________________________
bool Effects_Has_Dust() {
    return dust_on && Wide_3D_Is_On() && smoke_camera.is_known;
}


static void Draw_Blasts(const VEC* v, bool in_between);
static void Draw_Far_Base(bool in_between);
static bool Has_New_Blasts();


// Bases and jump gates far away.
//
// The game switches everything off which is more than about 2000 units away, and does not draw past 1024. A base next to a
// navigation point then appears out of nothing. The picture now reaches further, and a base which is switched off is drawn
// here. For the game it stays switched off, because missions wait for ships to come near.
#define TYPE_FIRST_BASE 0x0A
#define TYPE_LAST_BASE 0x12             // jump gates, after the kinds of bases. Navigation points are 0x11.
#define TYPE_NAV_POINT 0x11
#define TYPE_LAB_1 0x7E
#define TYPE_LAB_2 0x7F
#define TYPE_KAPPA_LABS 0x83
#define BASES_REACH 50000.0f         // the closest navigation point to a base, apart from its own, is 56000 away.
#define FURTHEST_DRAWN 4000.0f       // anything beyond is drawn here and smaller, which looks the same.
#define SPACE_CAMERA 0x24428
#define SPACE_MODEL_USERS 0x256C2       // 14 bytes per model number: int16
#define SPACE_MODEL_SLOTS 0x256C8       // int16
#define SPACE_MODELS 0x24430
#define REC_MAP_PLACE 0x9C              // 3 int, in 16 units
#define REC_PRESENT 0x92
#define REC_POINT 0x1CA                 // int16, navigation point
static int far_base = -1;               // the ship record of the one which is drawn here
static int far_model = -1;              // its model number, kept loaded for that long


// Everything loaded is thrown away between flights.
//____________________________________________________________
void Effects_New_Flight() {
    far_base = far_model = -1;
    player_point = arrival_age = -1;
    jumps.clear();
}


//____________________________________________________________
static void Use_Model(BYTE* space, int number, bool is_used) {
    if (is_used)
        __asm {
            pushad
            mov eax, space
            mov edx, number
            mov ecx, 0x449548
            call ecx
            popad
        }
    else
        __asm {
            pushad
            mov eax, space
            mov edx, number
            xor ebx, ebx
            mov ecx, 0x449734
            call ecx
            popad
        }
}


//____________________________________________________________
static VEC Base_Place(const BYTE* space, const BYTE* record) {
    const int* place = (const int*)(record + REC_MAP_PLACE);
    const int* origin = (const int*)(space + SPACE_ORIGIN);
    return { (place[0] - origin[0]) * 16.0f, (place[1] - origin[1]) * 16.0f, (place[2] - origin[2]) * 16.0f };
}


static float Effect_Time(bool in_between) {
    return (effect_updates - (in_between ? 1.0f - Smooth_Part() : 0.0f)) / UPDATES_PER_SECOND;
}


// The game has a plain grey square inside the ring of a gate. 12 parts make the ring.
#define MODEL_GATE_PART 57
#define MODEL_GATE_MIDDLE 58
#define GATE_RADIUS 30.0f
#define GATE_PARTS 12
//____________________________________________________________
static const BYTE* Loaded_Space_Model(int number) {
    const short slot = current_space && Read<short>(current_space, SPACE_MODEL_USERS + number * 14) >= 0 ? Read<short>(current_space, SPACE_MODEL_SLOTS + number * 14) : -1;
    return slot >= 0 ? Read<const BYTE*>(current_space, SPACE_MODELS + slot * 4) : nullptr;
}


//____________________________________________________________
bool Effects_Draw_Gate(const BYTE* model, const SPACE3D_VIEW& view, bool in_between) {
    if (EFFECTS_BUILD < 41 || !Has_New_Blasts() || !model || model != Loaded_Space_Model(MODEL_GATE_MIDDLE))
        return false;
    Space3D_Add_Gate(view, GATE_RADIUS - 1.6f, (float)fmod(Effect_Time(in_between), 3600.0));
    return true;
}


//____________________________________________________________
static bool Is_Base(WORD type) {
    return (type >= TYPE_FIRST_BASE && type <= TYPE_LAST_BASE && type != TYPE_NAV_POINT) || type == TYPE_LAB_1 || type == TYPE_LAB_2 || type == TYPE_KAPPA_LABS;
}


// Which base to draw, at most one: they are much further apart than this reaches.
//____________________________________________________________
static void Update_Far_Base(BYTE* space) {

    int found = -1;
    float nearest = BASES_REACH;
    const int player = Read<int>(space, SPACE_PLAYER);
    const VEC* from = player >= 0 && player < SHIP_COUNT ? Read<const VEC*>(space + SHIP_RECORD + player * SHIP_SIZE, REC_POSITION) : nullptr;
    for (int i = 0; from && Wide_3D_Is_On() && EFFECTS_BUILD >= 39 && i < SHIP_COUNT; i++) {
        const BYTE* record = space + SHIP_RECORD + i * SHIP_SIZE;
        const WORD type = Read<WORD>(record, REC_TYPE);
        if (!Is_Base(type) || record[REC_PRESENT] || !Read<const BYTE*>(record, REC_ACTOR))
            continue;
        const float distance = Length(Base_Place(space, record) - *from);
        if (distance < nearest)
            nearest = distance, found = i;
    }
    const int number = found >= 0 ? *(const short*)(0x4C6912 + Read<WORD>(space + SHIP_RECORD + found * SHIP_SIZE, REC_TYPE) * 0x48) : -1;
    if (number != far_model) {
        const int wanted = number;
        const short users = wanted >= 0 ? Read<short>(space, SPACE_MODEL_USERS + wanted * 14) : 0;
        if (wanted >= 0)
            Use_Model(space, wanted, true);
        // Without a free place the game does not load it, and there is nothing to give back later.
        const bool is_loaded = wanted >= 0 && Read<short>(space, SPACE_MODEL_USERS + wanted * 14) > users;
        if (far_model >= 0 && Read<short>(space, SPACE_MODEL_USERS + far_model * 14) > 0)
            Use_Model(space, far_model, false);
        far_model = is_loaded ? wanted : -1;
    }
    far_base = far_model >= 0 ? found : -1;
}


// The camera is worked out from its place in the scene, since there may be nothing else in the picture.
//____________________________________________________________
static void Draw_Far_Base(bool in_between) {

    if (far_base < 0 || far_model < 0 || !smoke_camera.is_known)
        return;
    const BYTE* record = current_space + SHIP_RECORD + far_base * SHIP_SIZE;
    const BYTE* actor = Read<const BYTE*>(record, REC_ACTOR);
    const BYTE* camera = Read<const BYTE*>(current_space, SPACE_CAMERA);
    const short slot = Read<short>(current_space, SPACE_MODEL_SLOTS + far_model * 14);
    const BYTE* model = slot >= 0 ? Read<const BYTE*>(current_space, SPACE_MODELS + slot * 4) : nullptr;
    if (record[REC_PRESENT] || !actor || !camera || !model)
        return;

    VEC eye[4];
    memcpy(eye, camera + ACTOR_MATRIX, sizeof(eye));
    for (const BYTE* on = Read<const BYTE*>(camera, ACTOR_PARENT); on && Read<const BYTE*>(on, ACTOR_PARENT); on = Read<const BYTE*>(on, ACTOR_PARENT)) {
        const VEC* m = (const VEC*)(on + ACTOR_MATRIX);
        for (int row = 0; row < 4; row++)
            eye[row] = m[0] * eye[row].x + m[1] * eye[row].y + m[2] * eye[row].z + (row == 3 ? m[3] : VEC{});
    }
    const VEC* m = (const VEC*)(actor + ACTOR_MATRIX);
    const VEC away = Base_Place(current_space, record) - eye[3];
    const float size = min(1.0f, FURTHEST_DRAWN / max(Length(away), 1.0f));
    float to_view[12], to_screen[16];
    for (int row = 0; row < 4; row++) {
        const VEC to = (row < 3 ? m[row] : away) * size;
        for (int k = 0; k < 3; k++) {
            to_view[row * 3 + k] = Dot(to, eye[k]);
            to_screen[row * 4 + k] = to_view[row * 3 + k] * smoke_camera.lens[k];
        }
        to_screen[row * 4 + 2] += row == 3 ? smoke_camera.lens[3] : 0.0f;
        to_screen[row * 4 + 3] = -to_view[row * 3 + 2];
    }
    SPACE3D_VIEW view;
    Wide_3D_Get_View(view);
    view.model_to_view = to_view;
    view.model_to_screen = to_screen;
    if (!Effects_Draw_Gate(model, view, in_between))
        Space3D_Add_Model(model, nullptr, view);

    const BYTE* part = Read<WORD>(record, REC_TYPE) == TYPE_LAST_BASE ? Loaded_Space_Model(MODEL_GATE_PART) : nullptr;
    for (int i = 0; part && i < GATE_PARTS; i++) {
        const float turn = i * 6.2831853f / GATE_PARTS, c = cosf(turn), s = sinf(turn);
        const float place[4][3]{ { c, s, 0.0f }, { -s, c, 0.0f }, { 0.0f, 0.0f, 1.0f }, { -s * GATE_RADIUS, c * GATE_RADIUS, 0.0f } };
        float part_view[12]{}, part_screen[16]{};
        for (int row = 0; row < 4; row++)
            for (int j = 0; j < 4; j++) {
                const float by = j < 3 ? place[row][j] : row == 3 ? 1.0f : 0.0f;
                for (int k = 0; k < 3; k++)
                    part_view[row * 3 + k] += by * to_view[j * 3 + k];
                for (int k = 0; k < 4; k++)
                    part_screen[row * 4 + k] += by * to_screen[j * 4 + k];
            }
        view.model_to_view = part_view;
        view.model_to_screen = part_screen;
        Space3D_Add_Model(part, nullptr, view);
    }
}


// Drawn apart from the missiles, so smoke stays when its missile is out of the picture or gone.
//____________________________________________________________
void Effects_Scene_End(bool in_between) {

    const bool is_main = Space3D_Is_Main();
    const int ship = is_main && current_space ? Read<int>(current_space, SPACE_VIEW_SHIP) : -1;
    if (ship >= 0 && ship < SHIP_COUNT && smoke_camera.is_known) {
        const BYTE* from = Read<const BYTE*>(current_space + SHIP_RECORD + ship * SHIP_SIZE, REC_ACTOR);
        const VEC* v = from ? (const VEC*)(from + ACTOR_MATRIX) : nullptr;
        Draw_Far_Base(in_between);
        if (v && dust_on)
            Draw_Dust(v);
        if (v && blasts_on)
            Draw_Blasts(v, in_between);
        for (const SMOKE_TRAIL& smoke : smokes) {
            if (!v)
                break;
            SPACE3D_TRAIL_POINT points[SMOKE_UPDATES];
            for (int i = 0; i < smoke.count; i++) {
                const PUFF& puff = smoke.puffs[i];
                VEC position = puff.position;
                // In the picture between two updates the missile is not there yet.
                if (!i && smoke.ship >= 0)
                    if (const BYTE* actor = Read<const BYTE*>(current_space + SHIP_RECORD + smoke.ship * SHIP_SIZE, REC_ACTOR))
                        position = Missile_Tail(smoke.ship, actor);
                position = position - v[3];
                const float age = puff.age / (float)SMOKE_UPDATES;
                points[i] = { { Dot(position, v[0]), Dot(position, v[1]), Dot(position, v[2]) }, 2.0f * (0.07f + 0.35f * sqrtf(age)), powf(1.0f - age, 1.3f), puff.along, age };
            }
            Space3D_Add_Smoke(smoke_camera.to_screen, smoke_camera.eye, points, smoke.count, smoke.seed);
        }
    }
    if (is_main)
        smoke_camera.is_new = false;
}


// Called for every model of the main scene. True if it is a shot, which is then drawn here.
//____________________________________________________________
bool Effects_Draw_Shot(const BYTE* actor) {

    if (!Weapons_On() || !actor || !Space3D_Is_Main())
        return false;
    for (int i = 0; i < SHOT_COUNT; i++)
        if (shots[i].actor == actor) {
            float eye[3];
            Space3D_Eye((const float*)0x55D6E8, eye);
            Space3D_Add_Bolt((const float*)0x55D668, eye, BOLTS[shots[i].kind], (i * 37 % 100) / 100.0f, shots[i].gives_light);
            return true;
        }
    return false;
}


//____________________________________________________________
static void Draw_Flashes(int index) {

    float eye[3];
    Space3D_Eye((const float*)0x55D6E8, eye);
    for (const HIT_FLASH& flash : flashes) {
        if (flash.ship != index)
            continue;
        SPACE3D_FLASH to{ { flash.place.x, flash.place.y, flash.place.z }, { flash.out.x, flash.out.y, flash.out.z }, flash.radius, flash.age / (float)flash.life,
            flash.style, { 1.0f, 0.50f, 0.16f }, flash.seed };
        if (flash.style == SPACE3D_FLASH_SHIELD) {
            to.tint[0] = 0.25f;
            to.tint[1] = 0.55f;
            to.tint[2] = 1.0f;
        }
        Space3D_Add_Flash((const float*)0x55D668, eye, to);
    }
}


// The game's own afterburner flames, on the player's ship only.
//____________________________________________________________
static void Show_Old_Flames(bool on) {

    for (int i = 0; i < 0x50; i++) {
        const BYTE* effect = (const BYTE*)0x522608 + i * 0x18;
        BYTE* actor = Read<BYTE*>(effect, 0x10);
        if (effect[0] && effect[6] == 2 && actor)
            actor[ACTOR_VISIBLE] = on;
    }
}


//____________________________________________________________
static void Update_Engines(const BYTE* record, const SHIP_STATE& ship, ENGINE_STATE& state, bool is_player, bool starts_anew, VEC shift) {

    const BYTE* actor = Read<const BYTE*>(record, REC_ACTOR);
    const bool is_missile = Is_Missile(ship.type);
    state.engines = actor && Max_Hull(ship.type) && (Weapons_On() || !is_missile) ? Find_Engines(Actor_Model(record)) : nullptr;
    if (!state.engines || starts_anew)
        state.pose_count = 0;
    if (!state.engines)
        return;

    const float top_speed = *(float*)(0x4C6924 + ship.type * 0x48);
    const float part = top_speed > 0.0f ? Read<float>(record, REC_WANTED_SPEED) / top_speed : 0.0f;
    const bool is_burning = (is_player && Read<short>(record, REC_BURNER)) || part > 1.2f;
    const float thrust = is_burning ? 1.0f : part > 0.0f ? min(part, 1.0f) : 0.0f;
    if (starts_anew) {
        state.thrust = thrust;
        state.burner = is_burning ? 1.0f : 0.0f;
    }
    if (is_missile) {
        state.thrust = 0.9f;
        state.burner = 0.35f;
        return;
    }
    state.thrust += (thrust - state.thrust) * 0.12f;
    state.burner += is_burning ? (1.0f - state.burner) * 0.3f : -state.burner * 0.12f;

    if (state.pose_count == TRAIL_POSES)
        state.pose_count--;
    memmove(state.poses + 1, state.poses, state.pose_count * sizeof(POSE));
    state.pose_count++;
    for (int i = 1; i < state.pose_count; i++)
        state.poses[i].position = state.poses[i].position - shift;
    const float* m = (const float*)(actor + ACTOR_MATRIX);
    state.poses[0] = { ship.position, { m[0], m[1], m[2] }, { m[3], m[4], m[5] }, { m[6], m[7], m[8] }, 0.32f * state.thrust + 0.33f * state.burner };
}


// BRender's matrices are for this ship.
//____________________________________________________________
static void Draw_Engines(int index, const BYTE* actor) {

    const ENGINE_STATE& state = engine_states[index];
    if (!state.engines)
        return;
    const float* to_screen = (const float*)0x55D668;
    float eye[3];
    Space3D_Eye((const float*)0x55D6E8, eye);

    const float* m = (const float*)(actor + ACTOR_MATRIX);
    const VEC right{ m[0], m[1], m[2] }, up{ m[3], m[4], m[5] }, back{ m[6], m[7], m[8] }, position{ m[9], m[10], m[11] };
    for (int e = 0; e < state.engines->count; e++) {
        const ENGINE& engine = ENGINES[state.engines->first + e];
        if (engine.has_trail && state.pose_count) {
            SPACE3D_TRAIL_POINT points[TRAIL_POSES];
            const float width = sqrtf(engine.size[0] * engine.size[1]);
            int count = 0;
            for (int i = 0; i < state.pose_count; i++) {
                const POSE& pose = state.poses[i];
                const float age = i / (float)(TRAIL_POSES - 1);
                SPACE3D_TRAIL_POINT& point = points[count];
                if (i) {
                    const VEC from_ship = pose.position + pose.right * engine.place[0] + pose.up * engine.place[1] + pose.back * engine.place[2] - position;
                    point.place[0] = Dot(from_ship, right);
                    point.place[1] = Dot(from_ship, up);
                    point.place[2] = Dot(from_ship, back);
                }
                else
                    memcpy(point.place, engine.place, sizeof(point.place));     // on the engine, also in the picture between two updates
                point.width = width * (0.9f - 0.5f * age);
                point.strength = pose.strength * (1.0f - age) * (1.0f - age);
                count++;
            }
            Space3D_Add_Trail(to_screen, eye, points, count, FLAME_TINT);
        }
        SPACE3D_FLAME flame{ to_screen, { eye[0], eye[1], eye[2] }, { engine.place[0], engine.place[1], engine.place[2] }, { engine.size[0], engine.size[1] },
            engine.has_trail ? state.thrust : state.thrust * 0.5f, engine.has_trail ? state.burner : 0.0f, (index * 7 + e * 3) % 16 / 16.0f, { FLAME_TINT[0], FLAME_TINT[1], FLAME_TINT[2] }, engine.has_trail };
        Space3D_Add_Flame(flame);
    }
}


//____________________________________________________________
static bool Has_New_Blasts() {
    return blasts_on && Wide_3D_Is_On();
}


// v: matrix of the ship the camera is on.
//____________________________________________________________
static void Draw_Blasts(const VEC* v, bool in_between) {

    // From the ship's place, but along the axes of the world.
    float to_screen[16];
    const float* s = smoke_camera.to_screen;
    for (int k = 0; k < 4; k++) {
        const VEC column = v[0] * s[k] + v[1] * s[4 + k] + v[2] * s[8 + k];
        to_screen[k] = column.x;
        to_screen[4 + k] = column.y;
        to_screen[8 + k] = column.z;
        to_screen[12 + k] = s[12 + k];
    }
    const VEC eye = v[0] * smoke_camera.eye[0] + v[1] * smoke_camera.eye[1] + v[2] * smoke_camera.eye[2];
    const BYTE* light = Read<const BYTE*>(current_space, 0x2442C);
    const VEC sun = light ? Read<VEC>(light, ACTOR_MATRIX + 24) : VEC{ 0.0f, 1.0f, 0.0f };

    std::vector<std::pair<float, SPACE3D_BLAST>> order;
    for (const BLAST& blast : blasts) {
        // In a picture between two updates it has not come as far.
        const float behind = in_between ? 1.0f - Smooth_Part() : 0.0f;
        const VEC place = blast.position - (blast.age ? blast.movement * behind : VEC{}) - v[3];
        const float age = max(blast.age - behind, 0.0f) / UPDATES_PER_SECOND;
        order.push_back({ Length(place - eye), { { place.x, place.y, place.z }, blast.radius, age, blast.seed, blast.is_missile, { sun.x, sun.y, sun.z } } });
    }
    std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (const auto& blast : order)
        Space3D_Add_Blast(to_screen, &eye.x, blast.second);

    const float behind = in_between ? 1.0f - Smooth_Part() : 0.0f;
    for (const JUMP& jump : jumps) {
        const VEC place = jump.position - v[3];
        Space3D_Add_Warp(to_screen, &eye.x, { { place.x, place.y, place.z }, jump.radius, max(jump.age - behind, 0.0f) / UPDATES_PER_SECOND, jump.seed, { jump.along.x, jump.along.y, jump.along.z } });
    }
    if (arrival_age >= 0) {
        const float left = 1.0f - max(arrival_age - behind, 0.0f) / (ARRIVAL_SECONDS * UPDATES_PER_SECOND);
        Space3D_Set_Arrival(max(left, 0.0f) * max(left, 0.0f));
    }
}


// Called for every ship, wreck, explosion or other object the game draws, after its model. BRender's matrices are for that object.
//____________________________________________________________
static void __cdecl Effects_Draw_Object(const BYTE* actor) {

    const BYTE* record = Read<const BYTE*>(actor, 0x5C);
    if (!current_space || !record)
        return;
    const size_t offset = record - (current_space + SHIP_RECORD);
    if (offset >= SHIP_COUNT * SHIP_SIZE || offset % SHIP_SIZE)
        return;
    const int index = (int)(offset / SHIP_SIZE);
    const SHIP_STATE& ship = ships[index];
    const WORD type = Read<WORD>(record, REC_TYPE);

    if (Wide_3D_Is_On()) {
        // First, to share the ship's shadow.
        Guns_Draw(current_space, index);
        if (engines_on || (Weapons_On() && Is_Missile(type)))
            Draw_Engines(index, actor);
        if (Weapons_On())
            Draw_Flashes(index);
        if (!smoke_camera.is_new)
            Find_Camera(actor);
    }

    const int frame = Read<short>(record, REC_FRAME);
    if (frame != -1 && Wide_Is_Active()) {
        const bool is_explosion = type == TYPE_EXPLOSION || type == TYPE_WARP;
        if (!Has_New_Blasts() || (type != TYPE_EXPLOSION && (EFFECTS_BUILD < 41 || type != TYPE_WARP)))
            Draw_Picture(frame, {}, (is_explosion ? max(ship.blast_radius, 3.0f) : 4.0f) * 3.4f / 96.0f, 0.0f, 0.35f);
    }

    const float* m = (const float*)(actor + ACTOR_MATRIX);
    const VEC right{ m[0], m[1], m[2] }, up{ m[3], m[4], m[5] }, back{ m[6], m[7], m[8] }, position{ m[9], m[10], m[11] };
    for (const PARTICLE& particle : particles) {
        if (particle.ship != index || particle.age < 0)
            continue;
        VEC place = particle.place;
        if (!particle.on_hull) {
            // In the picture between two updates the ship is half way back, and this is not.
            const VEC from_ship = place + ship.position - position;
            place = { Dot(from_ship, right), Dot(from_ship, up), Dot(from_ship, back) };
        }
        const int number = particle.series.first + min(particle.age / particle.updates_per_picture, particle.series.count - 1);
        Draw_Picture(number, place, particle.pixel_size + particle.growth * particle.age, particle.angle, 0.1f);
    }
}


//____________________________________________________________
static void Add_Particle(int ship, bool on_hull, VEC place, VEC speed, SERIES series, int updates_per_picture, float width, float growth, int delay) {
    if (particles.size() >= MAX_PARTICLES)
        return;
    particles.push_back({ ship, on_hull, place, speed, series, -delay, updates_per_picture, width / 90.0f, width / 90.0f * growth, Random() * 6.2831853f });
}


// The size to use for effects. Large ships get larger ones, but not in proportion.
//____________________________________________________________
static float Effect_Size(float radius) {
    return radius < 5.0f ? max(radius, 1.0f) : 5.0f + (min(radius, 100.0f) - 5.0f) * 0.25f;
}


// The game tests hits against a box around the ship. Move the point to the nearest corner of the model.
//____________________________________________________________
static VEC On_Model(const BYTE* model, VEC point) {

    const BYTE* vertex = Read<const BYTE*>(model, MODEL_VERTICES);
    const int count = Read<WORD>(model, MODEL_VERTEX_COUNT);
    VEC best = point;
    float best_distance = 1e30f;
    for (int i = 0; vertex && i < count; i++, vertex += VERTEX_SIZE) {
        const VEC corner = Read<VEC>(vertex, 0);
        const VEC between = corner - point;
        const float distance = Dot(between, between);
        if (distance < best_distance) {
            best_distance = distance;
            best = corner;
        }
    }
    return best;
}


// The game's own rule for which side was hit: 0 front, 1 left, 2 back, 3 right.
//____________________________________________________________
static int Side_Of(VEC point) {
    if (point.x <= point.z)
        return -point.x <= point.z ? 2 : 1;
    return -point.x <= point.z ? 3 : 0;
}


// A shot hit something. Returns TRUE if it hit bare hull, where the game's blue shield flash is wrong.
//____________________________________________________________
static BOOL __cdecl Shot_Hit(BYTE* space, int index, const VEC* point) {

    // On the ship the camera is in nothing is drawn, so the game shows its own.
    const bool new_flash = Weapons_On() && Wide_3D_Is_On() && index != Read<int>(space, SPACE_VIEW_SHIP);
    if ((!damage_on && !new_flash) || index < 0 || index >= SHIP_COUNT)
        return FALSE;
    const BYTE* record = space + SHIP_RECORD + index * SHIP_SIZE;
    const BYTE* model = Actor_Model(record);
    const int side = Side_Of(*point);
    if (!model || !Max_Hull(Read<WORD>(record, REC_TYPE)))
        return FALSE;
    if (Read<short>(record, REC_SHIELDS + side * 2) > 0) {
        if (new_flash)
            Add_Flash(index, *point, *point, 1.3f, 17, SPACE3D_FLASH_SHIELD, 0);
        return new_flash;
    }

    const VEC place = On_Model(model, *point);
    if (new_flash)
        Add_Flash(index, place, place, 0.9f, 14, SPACE3D_FLASH_HULL, 0);
    if (!damage_on)
        return TRUE;
    const float size = Effect_Size(Read<float>(model, MODEL_RADIUS));
    ships[index].mark[side] = place;
    ships[index].has_mark[side] = true;
    if (new_flash)
        return TRUE;
    Add_Particle(index, true, place, {}, SPARKS, 1, size * HIT_SPARKS, 0.02f, 0);
    Add_Particle(index, true, place, Random_Vec(size * 0.02f), SMALL_SPARKS, 1, size * HIT_SMALL_SPARKS, 0.03f, 2);
    return TRUE;
}


// Sparks, then smoke, then fire on each damaged side.
//____________________________________________________________
static void Show_Damage(int index, const BYTE* record, SHIP_STATE& ship) {

    const int most = Max_Hull(ship.type);
    const BYTE* model = Actor_Model(record);
    if (most <= 0 || !model || !ship.radius)
        return;
    const bool is_dying = (record[REC_STATE] & STATE_DYING) != 0;
    const float* m = (const float*)(Read<const BYTE*>(record, REC_ACTOR) + ACTOR_MATRIX);
    const float size = Effect_Size(ship.radius);

    for (int side = 0; side < 4; side++) {
        const short hull = Read<short>(record, REC_HULL + side * 2);
        if (hull >= most) {
            ship.has_mark[side] = false;
            continue;
        }
        if (!ship.has_mark[side]) {
            // Damaged by something other than a shot: use the middle of that side.
            const VEC low = Read<VEC>(model, MODEL_BOUNDS), high = Read<VEC>(model, MODEL_BOUNDS + 12);
            VEC middle = (low + high) * 0.5f;
            if (side == 0) middle.z = low.z;
            if (side == 1) middle.x = low.x;
            if (side == 2) middle.z = high.z;
            if (side == 3) middle.x = high.x;
            ship.mark[side] = On_Model(model, middle);
            ship.has_mark[side] = true;
        }
        const VEC mark = ship.mark[side];
        const float left = is_dying ? 0.0f : max((float)hull, 0.0f) / most;

        if (left < 0.8f && Random() < 0.03f + (0.8f - left) * 0.1f)
            Add_Particle(index, true, mark, Random_Vec(size * 0.015f), Random() < 0.5f ? SPARKS : SMALL_SPARKS, 1, size * STRAY_SPARKS * (1.0f + Random()), 0.03f, 0);

        const int smoke_every = left < 0.25f ? 3 : 5;
        if (left < 0.55f && ++ship.since_smoke[side] >= smoke_every) {
            ship.since_smoke[side] = 0;
            const VEC place{ mark.x * m[0] + mark.y * m[3] + mark.z * m[6], mark.x * m[1] + mark.y * m[4] + mark.z * m[7], mark.x * m[2] + mark.y * m[5] + mark.z * m[8] };
            Add_Particle(index, false, place, ship.movement * 0.6f + Random_Vec(size * 0.01f), SMOKE[Random() < 0.5f], 3, size * (0.4f + (0.55f - left) * 0.5f), 0.06f, 0);
        }
        if (left < 0.3f && Random() < 0.35f)
            Add_Particle(index, true, mark + Random_Vec(size * 0.08f), VEC{ 0.0f, 0.0f, size * 0.02f }, FIRE[(int)(Random() * 2.99f)], 1, size * (0.5f + (0.3f - left) * 1.5f), 0.02f, 0);
    }
}


//____________________________________________________________
static void Add_Blast(VEC position, float radius, VEC movement, bool is_missile) {

    if (is_missile) {
        // It goes along with what was hit.
        movement = {};
        float nearest = 1e30f;
        for (const SHIP_STATE& ship : ships) {
            const float distance = ship.type && ship.type != TYPE_EXPLOSION && ship.type != TYPE_WARP && ship.radius > 0.0f && !Is_Missile(ship.type) ? Length(ship.position - position) : 1e30f;
            if (distance < nearest && distance < ship.radius * 1.5f + 3.0f) {
                nearest = distance;
                movement = ship.movement;
            }
        }
    }
    // The game can make more than one for the same ship.
    for (const BLAST& blast : blasts)
        if (!is_missile && !blast.is_missile && blast.age < 3 && Length(blast.position - position) < radius && blast.radius >= radius * 0.9f)
            return;
    if (blasts.size() >= MAX_BLASTS)
        blasts.erase(blasts.begin());
    blasts.push_back({ position, movement, radius, 0, Random(), is_missile });
}


//____________________________________________________________
static void Update_Jumps(const BYTE* space, VEC shift, const bool* jumped) {
    effect_updates++;
    for (size_t i = 0; i < jumps.size();) {
        jumps[i].position = jumps[i].position - shift;
        if (++jumps[i].age > SPACE3D_WARP_LIFE * UPDATES_PER_SECOND)
            jumps.erase(jumps.begin() + i);
        else
            i++;
    }
    if (arrival_age >= 0 && ++arrival_age > ARRIVAL_SECONDS * UPDATES_PER_SECOND)
        arrival_age = -1;
    const int player = Read<int>(space, SPACE_PLAYER);
    const int point = player >= 0 && player < SHIP_COUNT ? Read<short>(space + SHIP_RECORD + player * SHIP_SIZE, REC_POINT) : -1;
    if (point >= 0 && player_point >= 0 && point != player_point && jumped[player])
        arrival_age = 0;
    if (point < 0 || point == player_point || player_point < 0 || arrival_age == 0)
        player_point = point;
}


//____________________________________________________________
static void Update_Blasts(VEC shift) {
    for (size_t i = 0; i < blasts.size();) {
        BLAST& blast = blasts[i];
        blast.position = blast.position - shift + blast.movement;
        blast.age++;
        float life = 0.0f;
        for (const Blast::Part& part : Blast::Parts(blast.radius, blast.is_missile, blast.seed))
            life = max(life, part.start + Blast::Life(part.radius, blast.is_missile));
        if (blast.age > life * UPDATES_PER_SECOND)
            blasts.erase(blasts.begin() + i);
        else
            i++;
    }
}


//____________________________________________________________
static void Start_Explosion(int index, SHIP_STATE& ship, WORD previous_type, VEC movement) {

    if (ship.type == TYPE_WARP) {
        // It is made where the ship is, and the ship itself stays in the list. No fire: nothing blew up.
        ship.blast_radius = 4.0f;
        float nearest = 60.0f;
        const VEC* axes = nullptr;
        for (int i = 0; i < SHIP_COUNT; i++) {
            const float distance = i != index && ships[i].type && ships[i].type != TYPE_WARP && ships[i].radius > 0.0f ? Length(ships[i].position - ship.position) : nearest;
            if (distance >= nearest)
                continue;
            nearest = distance;
            ship.blast_radius = min(ships[i].radius * 1.5f, 80.0f);
            const BYTE* actor = Read<const BYTE*>(current_space + SHIP_RECORD + i * SHIP_SIZE, REC_ACTOR);
            axes = actor ? (const VEC*)(actor + ACTOR_MATRIX) : nullptr;
        }
        if (Has_New_Blasts() && jumps.size() < MAX_BLASTS) {
            // Ships fly towards -z.
            const VEC along = axes && Length(axes[2]) > 0.0f ? axes[2] * (-1.0f / Length(axes[2])) : VEC{ 0.0f, 0.0f, -1.0f };
            jumps.push_back({ ship.position, along, max(ship.blast_radius / 1.5f, 1.0f), 0, Random() });
        }
        return;
    }
    bool is_missile = Is_Missile(previous_type);
    if (previous_type && ship.radius > 0.0f)
        ship.blast_radius = ship.radius;
    else {
        // The ship is already gone from the list. A missile which hit it may have ended at the same moment.
        ship.blast_radius = 4.0f;
        float nearest = 1e30f;
        for (const WRECK& wreck : wrecks) {
            const float distance = Length(wreck.position - ship.position) + (wreck.is_missile ? 1000.0f : 0.0f);
            if (distance < nearest && distance < wreck.radius * 4.0f + (wreck.is_missile ? 1010.0f : 10.0f)) {
                nearest = distance;
                ship.blast_radius = wreck.radius;
                movement = wreck.movement;
                is_missile = wreck.is_missile;
            }
        }
    }
    ship.blast_radius = min(ship.blast_radius, 80.0f);
    if (Has_New_Blasts()) {
        Add_Blast(ship.position, is_missile ? 1.5f : max(ship.blast_radius, 1.0f), movement, is_missile);
        return;
    }
    if (!damage_on || ship.blast_radius < 2.0f)
        return;
    // More bursts around the first.
    const int bursts = ship.blast_radius > 12.0f ? 14 : 6;
    for (int i = 0; i < bursts; i++)
        Add_Particle(index, false, Random_Vec(ship.blast_radius * 0.9f), Random_Vec(ship.blast_radius * 0.02f), i % 3 == 2 ? FLASH : FIRE[i % 3], 1,
            ship.blast_radius * (0.9f + Random() * 0.9f), 0.02f, i * 14 / bursts);
    Add_Particle(index, false, {}, {}, SPARKS, 1, ship.blast_radius * 4.0f, 0.04f, 2);
}


// Ships change to simpler models at 80 and 160 units, which a graphics card has no need for. The change is easy to see, and
// the picture in between cannot be made for it.
//____________________________________________________________
static void Keep_Full_Detail(bool is_on) {

    static bool current = false;
    static float original[MODEL_TYPES][2];
    if (is_on == current)
        return;
    current = is_on;
    for (int i = 0; i < MODEL_TYPES; i++) {
        BYTE* type = (BYTE*)0x4CAC2C + i * 0x20;
        float* distances = (float*)(type + 0x10);
        // 1 is the kind used for ships and other solid objects.
        if (Read<int>(type, 0x18) < 2 || Read<int>(type, 0x1C) != 1)
            continue;
        if (is_on)
            memcpy(original[i], distances, sizeof(original[i]));
        for (int d = 0; d < 2; d++)
            distances[d] = is_on ? original[i][d] * 100.0f : original[i][d];
    }
}


//____________________________________________________________
void Effects_Update(BYTE* space) {

#if EFFECTS_BUILD >= 11
    Keep_Full_Detail(Wide_3D_Is_On());
#endif

    const int* origin = (const int*)(space + SPACE_ORIGIN);
    if (space != current_space) {
        current_space = space;
        memset(ships, 0, sizeof(ships));
        particles.clear();
        flashes.clear();
        smokes.clear();
        smoke_camera = {};
        dust = {};
        dust.ship = -1;
        memset(engine_states, 0, sizeof(engine_states));
        wrecks.clear();
        blasts.clear();
        jumps.clear();
        memcpy(last_origin, origin, sizeof(last_origin));
    }
    Update_Far_Base(space);

    // The game moves its zero point along with the player.
    const VEC shift{ (origin[0] - last_origin[0]) * 16.0f, (origin[1] - last_origin[1]) * 16.0f, (origin[2] - last_origin[2]) * 16.0f };
    memcpy(last_origin, origin, sizeof(last_origin));

    for (size_t i = 0; i < wrecks.size();) {
        wrecks[i].position = wrecks[i].position - shift;
        if (++wrecks[i].age > 3)
            wrecks.erase(wrecks.begin() + i);
        else
            i++;
    }

    bool is_new[SHIP_COUNT]{};
    WORD previous_types[SHIP_COUNT]{};
    VEC previous_movement[SHIP_COUNT];
    bool jumped[SHIP_COUNT]{};
    for (int i = 0; i < SHIP_COUNT; i++) {
        const BYTE* record = space + SHIP_RECORD + i * SHIP_SIZE;
        SHIP_STATE& ship = ships[i];
        const WORD type = Read<WORD>(record, REC_TYPE);
        const VEC* position = Read<const VEC*>(record, REC_POSITION);
        const VEC previous = ship.position - shift;
        previous_types[i] = ship.type;
        previous_movement[i] = ship.movement;
        is_new[i] = type != ship.type;
        if (is_new[i]) {
            if (ship.type && ship.radius > 0.0f)
                wrecks.push_back({ previous, ship.radius, 0, ship.movement, Is_Missile(ship.type) });
            ship.type = type;
            memset(ship.has_mark, 0, sizeof(ship.has_mark));
        }
        if (!type || !position)
            continue;
        ship.movement = *position - previous;
        ship.position = *position;
        jumped[i] = is_new[i] || !(Length(ship.movement) < JUMP_LENGTH);
        if (jumped[i])
            ship.movement = {};
    }

    if (engines_on || Weapons_On()) {
        const int player = Read<int>(space, SPACE_PLAYER);
        for (int i = 0; i < SHIP_COUNT; i++)
            if (engines_on || Is_Missile(ships[i].type))
                Update_Engines(space + SHIP_RECORD + i * SHIP_SIZE, ships[i], engine_states[i], i == player, jumped[i], shift);
            else
                engine_states[i].engines = nullptr;
        const bool is_ship = player >= 0 && player < SHIP_COUNT;
        Show_Old_Flames(!Wide_3D_Is_On() || !is_ship || !engine_states[player].engines);
    }

    Update_Dust(space, shift);
    Update_Blasts(shift);
    Update_Jumps(space, shift, jumped);
    if (Weapons_On()) {
        for (size_t i = 0; i < flashes.size();) {
            HIT_FLASH& flash = flashes[i];
            if (++flash.age >= flash.life || !ships[flash.ship].type || jumped[flash.ship]) {
                flash = flashes.back();
                flashes.pop_back();
            }
            else
                i++;
        }
        Update_Shots(space);
        Update_Smoke(space, jumped, shift);
    }

    for (size_t i = 0; i < particles.size();) {
        PARTICLE& particle = particles[i];
        const SHIP_STATE& ship = ships[particle.ship];
        particle.age++;
        if (!ship.type || jumped[particle.ship] || particle.age >= particle.series.count * particle.updates_per_picture) {
            particle = particles.back();
            particles.pop_back();
            continue;
        }
        if (particle.age > 0) {
            particle.place = particle.place + particle.speed;
            particle.speed = particle.speed * 0.95f;
        }
        if (!particle.on_hull)
            particle.place = particle.place - ship.movement;
        i++;
    }

    for (int i = 0; i < SHIP_COUNT; i++) {
        SHIP_STATE& ship = ships[i];
        if (!ship.type)
            continue;
        const BYTE* record = space + SHIP_RECORD + i * SHIP_SIZE;
        if (ship.type == TYPE_EXPLOSION || ship.type == TYPE_WARP) {
            if (is_new[i])
                Start_Explosion(i, ship, previous_types[i], previous_movement[i]);
            if (is_new[i] && Weapons_On() && Wide_3D_Is_On() && !blasts_on && Is_Missile(previous_types[i]))
                Add_Flash(i, {}, {}, 4.0f, 27, SPACE3D_FLASH_WARHEAD, 1);
            ship.radius = 0.0f;
            continue;
        }
        const BYTE* model = Actor_Model(record);
        ship.radius = model ? Read<float>(model, MODEL_RADIUS) : 0.0f;
        if (damage_on && i != Read<int>(space, SPACE_PLAYER))
            Show_Damage(i, record, ship);
    }
}


//____________________________________________________________
// Aim assist: a shot from the player's guns which would pass close to the target is turned to hit it.

static int fired_slot = -1;

// The game puts a shot at the gun and only then moves the ship which fires, so the ship flies into its own shots: at full speed
// they came out of the middle of the wings. These are put back in front of the gun once the ship has moved.
#define SHOT_GAP 0.1f                   // between the gun and the end of the shot
struct FIRED { int slot, ship; VEC mount; bool is_turned; VEC velocity, rows[3]; };     // the last two from before aim assist
static FIRED fired[32];
static int fired_count = 0;
static bool shots_from_guns = true;     // off: shots start where the game puts them

static const float AIM_DEGREES[AIM_LEVELS]{ 0.0f, 2.0f, 4.0f, 8.0f };


// The game uses the first free shot.
//____________________________________________________________
static void __cdecl Before_Shot(const BYTE* space, int shooter, const VEC* mount) {
    fired_slot = -1;
    const bool is_player = shooter == Read<int>(space, SPACE_PLAYER);
    for (int i = is_player ? 0 : PLAYER_SHOTS; i < (is_player ? PLAYER_SHOTS : SHOT_COUNT); i++)
        if (!Read<WORD>(space, SHOTS + i * SHOT_SIZE)) {
            if (is_player && aim_level != AIM_OFF)
                fired_slot = i;
#if EFFECTS_BUILD >= 38
            if (shots_from_guns && fired_count < (int)(sizeof(fired) / sizeof(fired[0])))
                fired[fired_count++] = { i, shooter, *mount, false };
#endif
            return;
        }
}


// The direction to shoot in to hit the ship, if its movement stays the same.
//____________________________________________________________
static bool Direction_To(const BYTE* record, VEC from, float shot_speed, float updates, VEC& direction) {

    const BYTE* actor = Read<const BYTE*>(record, REC_ACTOR);
    const VEC* position = Read<const VEC*>(record, REC_POSITION);
    if (!actor || !position || !actor[ACTOR_VISIBLE] || !Actor_Model(record))
        return false;
    const VEC movement = Read<VEC>(actor, ACTOR_MATRIX + 24) * -Read<float>(record, REC_SPEED);
    const VEC between = *position - from;

    // |between + movement * t| = shot_speed * t
    const float a = shot_speed * shot_speed - Dot(movement, movement), b = Dot(between, movement), c = Dot(between, between);
    if (a <= 0.01f || c <= 0.01f)
        return false;
    const float time = (b + sqrtf(b * b + a * c)) / a;
    if (!(time > 0.0f && time <= updates))
        return false;
    direction = between + movement * time;
    direction = direction * (1.0f / Length(direction));
    return true;
}


//____________________________________________________________
static void __cdecl After_Shot(BYTE* space) {

    if (fired_slot < 0)
        return;
    const int slot = fired_slot;
    BYTE* shot = space + SHOTS + slot * SHOT_SIZE;
    fired_slot = -1;
    const int player = Read<int>(space, SPACE_PLAYER);
    BYTE* actor = Read<BYTE*>(shot, 4);
    const VEC* from = Read<const VEC*>(shot, 0x0C);
    VEC* velocity = (VEC*)(shot + 0x10);
    const float speed = Length(*velocity);
    if (!Read<WORD>(shot, 0) || Read<short>(shot, 8) != player || !actor || !from || !(speed > 0.1f))
        return;

    const VEC ahead = *velocity * (1.0f / speed);
    const float limit = cosf(AIM_DEGREES[aim_level] * 3.14159265f / 180.0f);
    const float updates = Read<short>(shot, 0x0A);
    const BYTE* records = space + SHIP_RECORD;

    VEC best{};
    float best_match = limit;
    // The player's own target comes first. Without it in reach, only ships which are after the player.
    const int target = Read<short>(records + player * SHIP_SIZE, REC_TARGET);
    VEC direction;
    if (target >= 0 && target < SHIP_COUNT && target != player && Max_Hull(Read<WORD>(records + target * SHIP_SIZE, REC_TYPE)) &&
        Direction_To(records + target * SHIP_SIZE, *from, speed, updates, direction) && Dot(direction, ahead) > limit)
        best = direction, best_match = 2.0f;
    for (int i = 0; best_match < 1.5f && i < SHIP_COUNT; i++) {
        const BYTE* record = records + i * SHIP_SIZE;
        if (i == player || !Max_Hull(Read<WORD>(record, REC_TYPE)) || Read<short>(record, REC_TARGET) != player)
            continue;
        if (Direction_To(record, *from, speed, updates, direction) && Dot(direction, ahead) > best_match)
            best = direction, best_match = Dot(direction, ahead);
    }
    if (best_match <= limit)
        return;

    VEC* rows = (VEC*)(actor + ACTOR_MATRIX);
    for (int i = 0; i < fired_count; i++)
        if (fired[i].slot == slot && !fired[i].is_turned) {
            fired[i].is_turned = true;
            fired[i].velocity = *velocity;
            memcpy(fired[i].rows, rows, sizeof(fired[i].rows));
        }
    *velocity = best * speed;
    // Turn the picture of the shot as well.
    const VEC back = best * -1.0f;
    VEC right = Cross(rows[1], back);
    const float length = Length(right);
    if (length > 0.01f) {
        rows[0] = right * (1.0f / length);
        rows[2] = back;
        rows[1] = Cross(back, rows[0]);
    }
}


// A ship has moved. Its new shots go in front of the guns, where these are now.
//____________________________________________________________
static void __cdecl Ship_Moved(BYTE* space, int ship) {

    if (!fired_count)
        return;
    const BYTE* record = space + SHIP_RECORD + ship * SHIP_SIZE;
    const BYTE* carrier = Read<const BYTE*>(record, REC_ACTOR);
    const VEC* position = Read<const VEC*>(record, REC_POSITION);
    int left = 0;
    for (int i = 0; i < fired_count; i++) {
        const FIRED shot = fired[i];
        if (shot.ship != ship) {
            fired[left++] = shot;
            continue;
        }
        BYTE* data = space + SHOTS + shot.slot * SHOT_SIZE;
        BYTE* actor = Read<BYTE*>(data, 4);
        VEC* place = Read<VEC*>(data, 0x0C);
        VEC* velocity = (VEC*)(data + 0x10);
        const int kind = Read<short>(data, 0) - FIRST_BOLT;
        if (!carrier || !position || kind < 0 || Read<short>(data, 8) != ship || !actor || !place || !(Length(*velocity) > 0.1f))
            continue;

        const VEC* m = (const VEC*)(carrier + ACTOR_MATRIX);
        const VEC gun = *position + m[0] * shot.mount.x + m[1] * shot.mount.y + m[2] * shot.mount.z;
        if (shot.is_turned) {
            // Aim again, from the new place.
            *velocity = shot.velocity;
            memcpy(actor + ACTOR_MATRIX, shot.rows, sizeof(shot.rows));
            *place = gun;
            fired_slot = shot.slot;
            After_Shot(space);
        }
        const BYTE* model = Read<const BYTE*>(actor, ACTOR_MODEL);
        float half = model ? Read<float>(model, MODEL_RADIUS) : 0.0f;
        if (Weapons_On() && kind < BOLT_KINDS && BOLTS[kind].half > half)
            half = BOLTS[kind].half;
        *place = gun + *velocity * ((half + SHOT_GAP) / Length(*velocity));
    }
    fired_count = left;
}


// The player's guns: 8 places, with the kind of shot and whether it is in use.
//____________________________________________________________
static void Guns_In_Range(const BYTE* target, VEC from, int& guns, int& in_range) {
    guns = in_range = 0;
    for (int i = 0; i < 8; i++) {
        const int kind = *(int*)(0x52E384 + i * 8);
        if (!*(short*)(0x52E3D4 + i * 2) || kind < 0 || kind > 8)
            continue;
        const short* shot = (const short*)(0x4C8F50 + kind * 12);
        VEC direction;
        guns++;
        if (Direction_To(target, from, fabsf((float)shot[1]), shot[2], direction))
            in_range++;
    }
}


// Where the game's markers for a point go. The same sums as the game uses for its lead marker.
//____________________________________________________________
static bool Marker_Place(const BYTE* space, VEC point, int width, float& x, float& y) {

    const int view = Read<int>(space, SPACE_VIEW_SHIP);
    if (view < 0 || view >= SHIP_COUNT)
        return false;
    const BYTE* actor = Read<const BYTE*>(space + SHIP_RECORD + view * SHIP_SIZE, REC_ACTOR);
    if (!actor)
        return false;
    const VEC from_view = point - Read<VEC>(actor, ACTOR_MATRIX + 36);
    const float depth = Dot(from_view, Read<VEC>(actor, ACTOR_MATRIX + 24));
    if (!(depth < -2.0f))
        return false;
    const float scale = *(const float*)0x4A1035 / -depth;
    x = width / 2 + Dot(from_view, Read<VEC>(actor, ACTOR_MATRIX)) * scale;
    y = 240.0f - Dot(from_view, Read<VEC>(actor, ACTOR_MATRIX + 12)) * scale;
    return true;
}


//____________________________________________________________
static BYTE* Player_Target(BYTE* space) {
    const int player = Read<int>(space, SPACE_PLAYER);
    if (player < 0 || player >= SHIP_COUNT)
        return nullptr;
    const int target = Read<short>(space + SHIP_RECORD + player * SHIP_SIZE, REC_TARGET);
    if (target < 0 || target >= SHIP_COUNT)
        return nullptr;
    BYTE* record = space + SHIP_RECORD + target * SHIP_SIZE;
    return Read<WORD>(record, REC_TYPE) && Read<const VEC*>(record, REC_POSITION) ? record : nullptr;
}


// For a near target the game puts its marker, and the missile lock, where BRender last drew the ship. That is in pixels
// of the wide view and not of the markers' own picture.
//____________________________________________________________
void Effects_Before_Markers(BYTE* space, int width) {

    BYTE* target = Player_Target(space);
    if (!target)
        return;
    float x, y;
    if (Marker_Place(space, *Read<const VEC*>(target, REC_POSITION), width, x, y) && x >= 0.0f && x < width && y >= 0.0f && y < 480.0f) {
        *(short*)(target + REC_SCREEN_X) = (short)floorf(x + 0.5f);
        *(short*)(target + REC_SCREEN_Y) = (short)floorf(y + 0.5f);
    }
    else // Out of view: the game then works out the place itself, and shows its arrow.
        *(short*)(target + REC_ON_SCREEN) = 0;
}


// How many volleys from a ship destroy the player's ship, undamaged, if all hit the same side. 0 for no guns.
// How often enemies fire depends on the game's level (0x52E24C), the same for every ship, so it is left out: with it
// nearly every ship would have five bars later in the game.
//____________________________________________________________
static float Volleys_To_Kill(const BYTE* space, int index) {

    const BYTE* record = space + SHIP_RECORD + index * SHIP_SIZE;
    const short* shots = (const short*)0x4C8F50;
    int volley = 0;
    if (!(Read<WORD>(record, REC_STATE) & STATE_NO_GUNS)) {
        for (int i = 0; i < 8; i++) {
            const int kind = Read<int>(record, REC_GUNS + i * 8);
            if (kind < 0 || kind > 8)
                break;
            volley += shots[kind * 6];
        }
    }
    // Turrets are objects of their own.
    for (int i = 0; i < 0x50; i++) {
        const BYTE* part = (const BYTE*)0x522608 + i * 0x18;
        if (part[0] && part[6] == 5 && Read<short>(part, 8) == index)
            volley += shots[7 * 6];
    }
    if (!volley)
        return 0.0f;

    const WORD own_type = Read<WORD>(space + SHIP_RECORD + Read<int>(space, SPACE_PLAYER) * SHIP_SIZE, REC_TYPE);
    if (!Max_Hull(own_type))
        return 0.0f;
    return (float)(*(const short*)(0x4C694E + own_type * 0x48) + Max_Hull(own_type)) / volley;
}


// 0 for a ship without guns, 1 for little danger, up to 5.
//____________________________________________________________
static int Threat(const BYTE* space, int index) {
    const float volleys = Volleys_To_Kill(space, index);
    return volleys <= 0.0f ? 0 : volleys <= 6.0f ? 5 : volleys <= 9.0f ? 4 : volleys <= 14.0f ? 3 : volleys <= 22.0f ? 2 : 1;
}


// The forward view has its own camera, usually in the slot before the player.
// Check the view mode here. Marker_Place validates the actual camera and uses its matrix.
// Five bars below the player's target and every ship which is after the player.
//____________________________________________________________
static void Threat_Marks(const BYTE* space, int width, void(__cdecl* draw_line)(LONG x1, LONG y1, LONG x2, LONG y2, LONG colour)) {

    const int player = Read<int>(space, SPACE_PLAYER);
    if (!threat_mark_on || player < 0 || player >= SHIP_COUNT || Read<int>(space, SPACE_NO_MARKERS))
        return;
    const BYTE* records = space + SHIP_RECORD;
    const int target = Read<short>(records + player * SHIP_SIZE, REC_TARGET);
    for (int i = 0; i < SHIP_COUNT; i++) {
        const BYTE* record = records + i * SHIP_SIZE;
        const VEC* position = Read<const VEC*>(record, REC_POSITION);
        if (i == player || !position || !Max_Hull(Read<WORD>(record, REC_TYPE)) || (i != target && Read<short>(record, REC_TARGET) != player))
            continue;
        const int threat = Threat(space, i);
        float x, y;
        if ((!threat && i != target) || !Marker_Place(space, *position, width, x, y) || x < 12.0f || x > width - 12.0f || y < 0.0f || y > 450.0f)
            continue;
        const LONG left = (LONG)floorf(x + 0.5f) - 12, bottom = (LONG)floorf(y + 0.5f) + 28;
        const LONG colour = threat <= 2 ? 0x8A : threat == 3 ? 0x2F : 0x71;
        for (int bar = 0; bar < 5; bar++) {
            const LONG bar_x = left + bar * 5, top = bar < threat ? bottom - 3 - bar : bottom;
            for (LONG line = 0; line < 4; line++)
                draw_line(bar_x + line, top, bar_x + line, bottom, bar < threat ? colour : 0xEC);
        }
    }
}


// A ring around the lead marker while the guns can reach the target: green for all guns, yellow for some.
//____________________________________________________________
void Effects_After_Markers(const BYTE* space, int width, void(__cdecl* draw_line)(LONG x1, LONG y1, LONG x2, LONG y2, LONG colour)) {

    Threat_Marks(space, width, draw_line);
    const int player = Read<int>(space, SPACE_PLAYER);
    const BYTE* target = Player_Target((BYTE*)space);
    if (!range_mark_on || !target || Read<int>(space, SPACE_NO_MARKERS) || !Max_Hull(Read<WORD>(target, REC_TYPE)))
        return;
    const VEC* from = Read<const VEC*>(space + SHIP_RECORD + player * SHIP_SIZE, REC_POSITION);
    const BYTE* actor = Read<const BYTE*>(target, REC_ACTOR);
    if (!from || !actor)
        return;
    int guns, in_range;
    Guns_In_Range(target, *from, guns, in_range);
    if (!in_range)
        return;

    const VEC position = *Read<const VEC*>(target, REC_POSITION);
    const float lead = Length(*from - position) / *(const short*)0x4C8F52 * Read<float>(target, REC_SPEED);
    float x, y;
    if (!Marker_Place(space, position + Read<VEC>(actor, ACTOR_MATRIX + 24) * lead, width, x, y) || fabsf(x) > 4096.0f || fabsf(y) > 4096.0f)
        return;
    const LONG cx = (LONG)floorf(x + 0.5f), cy = (LONG)floorf(y + 0.5f);
    const LONG colour = in_range == guns ? 0x8A : 0x2F;
    for (LONG side = -1; side <= 1; side += 2) {
        draw_line(cx - 4, cy + side * 11, cx + 4, cy + side * 11, colour);
        draw_line(cx + side * 11, cy - 4, cx + side * 11, cy + 4, colour);
        draw_line(cx + side * 4, cy - 11, cx + side * 11, cy - 4, colour);
        draw_line(cx + side * 4, cy + 11, cx + side * 11, cy + 4, colour);
    }
}


// Explosions are drawn with the object itself. The game's own way is only right at 640x480.
//____________________________________________________________
static void __declspec(naked) draw_explosion_hook(void) {
    __asm {
        call Wide_Is_Active
        test al, al
        jnz is_wide
        jmp p_draw_shape
        is_wide:
        ret
    }
}


// esi = actor.
//____________________________________________________________
static void __declspec(naked) after_model_hook(void) {
    __asm {
        pushad
        push esi
        call Effects_Draw_Object
        add esp, 0x4
        popad

        //re-insert original code
        mov eax, dword ptr ds:[esi + 0x5C]
        mov edx, dword ptr ss:[esp + 0x18]
        jmp p_after_model
    }
}


// eax = space, bx = ship, stack = point, matrix, animation, kind, end.
//____________________________________________________________
static void __declspec(naked) shot_hit_hook(void) {
    __asm {
        pushad
        mov ecx, dword ptr ss:[esp + 0x24]
        movsx ebx, bx
        push ecx
        push ebx
        push eax
        call Shot_Hit
        add esp, 0xC
        test eax, eax
        popad
        jnz hull
        jmp p_add_effect
        hull:
        or eax, -1
        ret 0x14
    }
}


// eax = space, edx = ship which shoots, on the stack: the place of the gun on the ship.
//____________________________________________________________
static void __declspec(naked) fire_shot_hook(void) {
    __asm {
        pushad
        lea ecx, [esp + 0x24]
        push ecx
        push edx
        push eax
        call Before_Shot
        add esp, 0xC
        popad
        jmp p_fire_shot
    }
}


// eax = space, edx = ship.
//____________________________________________________________
static void __declspec(naked) move_ship_hook(void) {
    __asm {
        push edx
        push eax
        call p_move_ship
        pop eax
        pop edx
        pushad
        push edx
        push eax
        call Ship_Moved
        add esp, 0x8
        popad
        ret
    }
}


// edi = space. Only reached for the player's shots.
//____________________________________________________________
static void __declspec(naked) shot_fired_hook(void) {
    __asm {
        pushad
        push edi
        call After_Shot
        add esp, 0x4
        popad
        jmp p_shot_fired
    }
}


// The game frees the actors of all effects when it leaves space, and only then removes the ships, which looks at the effects once
// more. It knows a freed one by its type, 1, and its missing model. A flame hidden by its type would be taken out of its list
// a second time, which ends the game. So the flames are shown again before they are freed.
//____________________________________________________________
static void __declspec(naked) free_effects_hook(void) {
    __asm {
        pushad
        push 1
        call Show_Old_Flames
        add esp, 0x4
        popad
        jmp p_free_effects
    }
}


//____________________________________________________________
void Modifications_Effects() {

    damage_on = ConfigReadInt(L"SPACE", L"DAMAGE_EFFECTS", CONFIG_SPACE_DAMAGE_EFFECTS) != 0;
    aim_level = ConfigReadInt(L"SPACE", L"AIM_ASSIST", CONFIG_SPACE_AIM_ASSIST);
    if (aim_level < 0 || aim_level >= AIM_LEVELS)
        aim_level = AIM_OFF;

    shots_from_guns = ConfigReadInt(L"SPACE", L"SHOTS_FROM_GUNS", CONFIG_SPACE_SHOTS_FROM_GUNS) != 0;
    range_mark_on = ConfigReadInt(L"SPACE", L"GUN_RANGE_MARK", CONFIG_SPACE_GUN_RANGE_MARK) != 0;
    threat_mark_on = ConfigReadInt(L"SPACE", L"THREAT_MARK", CONFIG_SPACE_THREAT_MARK) != 0;
    blasts_on = EFFECTS_BUILD >= 29 && ConfigReadInt(L"SPACE", L"NEW_EXPLOSIONS", CONFIG_SPACE_NEW_EXPLOSIONS) != 0;
    dust_on = EFFECTS_BUILD >= 28 && ConfigReadInt(L"SPACE", L"NEW_DUST", CONFIG_SPACE_NEW_DUST) != 0;
    weapons_on = EFFECTS_BUILD >= 26 && ConfigReadInt(L"SPACE", L"NEW_WEAPONS", CONFIG_SPACE_NEW_WEAPONS) != 0;
    engines_on = EFFECTS_BUILD >= 23 && ConfigReadInt(L"SPACE", L"ENGINE_GLOW", CONFIG_SPACE_ENGINE_GLOW) != 0;
#if EFFECTS_BUILD < 10
    range_mark_on = false;
#endif
#if EFFECTS_BUILD < 13
    threat_mark_on = false;
#endif

#if EFFECTS_BUILD >= 39
    // How far the main picture reaches: 5120 units instead of 1024.
    if (ConfigReadInt(L"SPACE", L"FAR_OBJECTS", CONFIG_SPACE_FAR_OBJECTS))
        MemWrite32(0x438CDD, 0x44800000, 0x45A00000);
#endif

    FuncReplace32(0x43A688, 0x45F4, (DWORD)&free_effects_hook);
    FuncReplace32(0x44BED8, 0xFFFC717E, (DWORD)&draw_explosion_hook);
    MemWrite8(0x44BEDF, 0x8B, 0xE9);
    FuncWrite32(0x44BEE0, 0x548B5C46, (DWORD)&after_model_hook);
#if EFFECTS_BUILD >= 8
    FuncReplace32(0x447930, 0xFFFF8890, (DWORD)&shot_hit_hook);
#else
    damage_on = false;
#endif
#if EFFECTS_BUILD >= 9
    FuncReplace32(0x450679, 0xFFFFC53B, (DWORD)&fire_shot_hook);
    FuncReplace32(0x450A12, 0xFFFFC1A2, (DWORD)&fire_shot_hook);
    FuncReplace32(0x44CE9E, 0x01D3DE, (DWORD)&shot_fired_hook);
#else
    aim_level = AIM_OFF;
#endif
#if EFFECTS_BUILD >= 38
    // Strafing has replaced this call by now. Go on to it.
    p_move_ship = FuncChain32(0x44E450, 0x49CC, (DWORD)&move_ship_hook);
#endif
}
