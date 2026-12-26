// Landing on a planet.
//
// The game offers "Permission To Land" within 16 units of a planet. Only the player asks, so the longer range here changes
// nothing for other ships.
//
// When landing is allowed the game flies the ship straight on for 100 steps, whichever way it points, and puts the camera
// ahead of it looking back. The picture is then mostly empty space. Here the ship turns to the planet and flies most of the
// way there, seen from behind with the planet ahead.

#include "pch.h"

#include <cmath>

#include "memwrite.h"
#include "modifications.h"
#include "configTools.h"
#include "Mod_Landing.h"

#ifndef EFFECTS_BUILD
#define EFFECTS_BUILD 51
#endif

#define SPACE_LANDING 0x117C            // 1: landing on a planet
#define SPACE_LANDING_STEPS 0x1180      // int16, steps left
#define SPACE_BODY_PLACES 0x26454       // 3 int, 0x3C apart, the planets first
#define SPACE_VIEW_SHIP 0x27858
#define SPACE_PLAYER 0x2785C
#define SPACE_ORIGIN 0x278A4            // 3 int
#define SPACE_NEAREST_PLANET 0x278FC
#define PLANETS 18
#define SHIP_COUNT 0x95
#define SHIP_SIZE 0x3A0
#define SHIP_ACTOR 0x1210
#define SHIP_PLACE 0x127C
#define LANDING_STEPS 100
#define PLANET_UNIT 32.0f               // the distant scene is this much smaller
#define NEAREST_END 13.5f               // the game's own collision warning starts at 15, the collision at 10

struct V3 { float x, y, z; };
static V3 operator+(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
static V3 operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
static V3 operator*(V3 a, float f) { return { a.x * f, a.y * f, a.z * f }; }
static float Along(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static float Size(V3 a) { return sqrtf(Along(a, a)); }
static V3 Cross(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }

static void* p_move_all = (void*)0x44E2D0;
static float start_distance = 0.0f;
static bool is_landing = false;


// Turns a ship so that it looks along "ahead", with its top kept as near as it can be to "up".
//____________________________________________________________
static void Turn_To(V3* axes, V3 ahead, V3 up) {
    const V3 back = ahead * -1.0f;
    V3 right = Cross(up, back);
    if (Size(right) < 0.05f)
        right = Cross(fabsf(back.y) < 0.9f ? V3{ 0, 1, 0 } : V3{ 1, 0, 0 }, back);
    right = right * (1.0f / Size(right));
    const float sizes[3]{ Size(axes[0]), Size(axes[1]), Size(axes[2]) };
    axes[0] = right * sizes[0];
    axes[1] = Cross(back, right) * sizes[1];
    axes[2] = back * sizes[2];
}


//____________________________________________________________
static void __cdecl Landing_Step(BYTE* space) {

    const int planet = *(int*)(space + SPACE_NEAREST_PLANET), player = *(int*)(space + SPACE_PLAYER), view = *(int*)(space + SPACE_VIEW_SHIP);
    if (*(int*)(space + SPACE_LANDING) != 1 || planet < 0 || planet >= PLANETS || player < 0 || player >= SHIP_COUNT ||
        view < 0 || view >= SHIP_COUNT || view == player) {
        is_landing = false;
        return;
    }
    BYTE* ship_actor = *(BYTE**)(space + SHIP_ACTOR + player * SHIP_SIZE), * view_actor = *(BYTE**)(space + SHIP_ACTOR + view * SHIP_SIZE);
    V3* ship = *(V3**)(space + SHIP_PLACE + player * SHIP_SIZE), * camera = *(V3**)(space + SHIP_PLACE + view * SHIP_SIZE);
    if (!ship_actor || !view_actor || !ship || !camera)
        return;

    const int* body = (const int*)(space + SPACE_BODY_PLACES + planet * 0x3C), * origin = (const int*)(space + SPACE_ORIGIN);
    const V3 centre{ (body[0] - origin[0]) * 16.0f, (body[1] - origin[1]) * 16.0f, (body[2] - origin[2]) * 16.0f };
    const float distance = Size(centre - *ship);
    if (distance < 1.0f)
        return;
    const V3 ahead = (centre - *ship) * (1.0f / distance);
    if (!is_landing) {
        is_landing = true;
        start_distance = distance;
    }

    // Two thirds of the way to where the planet fills the picture, starting and ending gently.
    float part = 1.0f - *(short*)(space + SPACE_LANDING_STEPS) / (float)LANDING_STEPS;
    part = part < 0.0f ? 0.0f : part > 1.0f ? 1.0f : part;
    const float nearest = NEAREST_END * PLANET_UNIT, way = start_distance > nearest ? (start_distance - nearest) * 0.66f : 0.0f;
    *ship = centre - ahead * (start_distance - way * part * part * (3.0f - 2.0f * part));

    V3* axes = (V3*)(ship_actor + 0x2C);
    Turn_To(axes, ahead, axes[1] * (1.0f / Size(axes[1])));
    const V3 right = axes[0] * (1.0f / Size(axes[0])), up = axes[1] * (1.0f / Size(axes[1]));
    *camera = *ship + right * (9.0f + 4.0f * part) + up * (3.5f + 2.5f * part) - ahead * (22.0f + 16.0f * part);
    const V3 look = *ship + ahead * 45.0f - *camera;
    Turn_To((V3*)(view_actor + 0x2C), look * (1.0f / Size(look)), up);
}


// EAX: the space data.
//________________________________________________________
static void __declspec(naked) move_all_hook(void) {
    __asm {
        push eax
        call p_move_all
        pop eax
        pushad
        push eax
        call Landing_Step
        add esp, 4
        popad
        ret
    }
}


//___________________________
void Modifications_Landing() {
#if EFFECTS_BUILD >= 32
    if (ConfigReadInt(L"SPACE", L"LONG_LANDING_RANGE", CONFIG_SPACE_LONG_LANDING_RANGE))
        MemWrite32(0x4576A7, 0x41800000, 0x42400000);   // 16 to 48
#endif
#if EFFECTS_BUILD >= 33
    if (ConfigReadInt(L"SPACE", L"NEW_LANDING_VIEW", CONFIG_SPACE_NEW_LANDING_VIEW))
        FuncReplace32(0x439A11, 0x0148BB, (DWORD)&move_all_hook);
#endif
}
