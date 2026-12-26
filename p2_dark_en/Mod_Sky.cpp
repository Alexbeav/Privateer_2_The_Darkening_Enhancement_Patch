#include "pch.h"

#include <cmath>

#include "configTools.h"
#include "Mod_Sky.h"
#include "Mod_Smooth.h"
#include "Mod_Wide.h"
#include "ModPack.h"
#include "Space3D.h"

#ifndef EFFECTS_BUILD
#define EFFECTS_BUILD 27
#endif

// The original sky is 649 dots at random places and the sun, which is the first of the list. The new one has the
// Milky Way, always the same stars, and clouds in six regions of the map. Elsewhere those clouds are far away or not seen.

#define SPACE_VIEW_SHIP 0x27858
#define SPACE_STARS 0x279DC         // 650 times direction, colour and picture number
#define SHIP_SIZE 0x3A0
#define SHIP_ACTOR 0x1210
#define ACTOR_MATRIX 0x2C           // rows right, up, back
#define STAR_COUNT 650
#define SPACE_LIGHT 0x2442C          // the main light's actor. It shines from along its last axis, where the sun is
#define SPACE_BODIES 0x2644C        // actors of the distant scene, 0x3C apart, the planets first
#define BODY_SIZE 0x3C
#define STAR_FOCAL 0x4A0F90         // for a picture 480 high

#define FLARES_WANTED 0x52E061      // the game's own setting
#define NAV_POINTS 226
#define NAV_POINT_TABLE 0x4CC728
#define NAV_CURRENT_POINT 0x52E2FC

struct STAR { float direction[3]; short colour; short picture; };

static bool sky_on = false;
static bool sun_on = false;
static bool planets_on = false;
static int sky_point = -1;
static STAR stars_before[STAR_COUNT];
static STAR* stars_hidden = nullptr;

// Where the clouds are: a point of the map, how far they reach, and their two colours.
static const struct { int point; float reach; float colour[2][3]; } CLOUDS[]{
    { 153, 13000.0f, { { 0.10f, 0.30f, 0.62f }, { 0.34f, 0.20f, 0.62f } } },    // blue and violet
    { 139, 13000.0f, { { 0.66f, 0.18f, 0.12f }, { 0.62f, 0.38f, 0.16f } } },    // red and amber
    { 199, 13000.0f, { { 0.06f, 0.42f, 0.42f }, { 0.12f, 0.24f, 0.56f } } },    // teal and blue
    { 157, 13000.0f, { { 0.56f, 0.16f, 0.36f }, { 0.22f, 0.18f, 0.56f } } },    // rose and indigo
    { 147, 13000.0f, { { 0.12f, 0.40f, 0.24f }, { 0.40f, 0.42f, 0.16f } } },    // green and gold
    { 94, 13000.0f, { { 0.58f, 0.30f, 0.14f }, { 0.14f, 0.36f, 0.50f } } },     // amber and teal
};


// In the order of the game's bodies. The names are those of the pictures, looks by the ship-model session.
static const struct { const char* name; SPACE3D_PLANET look; } PLANETS[]{
    { "her", { 0, {}, 0, { 0.62f, 0.72f, 0.82f }, 0.75f, 0.09f, { 0.90f, 0.92f, 0.95f }, 0 } },
    { "cri", { 1, {}, 0, { 0.30f, 0.58f, 1.00f }, 0.90f, 0.10f, { 1.00f, 1.00f, 1.00f }, 0 } },
    { "anhur", { 2, {}, 0, { 1.00f, 0.78f, 0.32f }, 0.95f, 0.13f, { 0.98f, 0.86f, 0.48f }, 0 } },
    { "had", { 3, {}, 0, { 1.00f, 0.40f, 0.14f }, 0.90f, 0.12f, { 0.80f, 0.46f, 0.28f }, 1 } },
    { "hep", { 4, {}, 0, { 0.62f, 0.55f, 0.80f }, 0.70f, 0.09f, { 0.74f, 0.72f, 0.78f }, 0 } },
    { "bex", { 5, {}, 0, { 0.42f, 0.66f, 0.95f }, 0.80f, 0.10f, { 0.96f, 0.90f, 0.84f }, 0 } },
    { "janus", { 6, {}, 0, { 0.20f, 0.80f, 0.80f }, 0.95f, 0.13f, { 0.62f, 0.90f, 0.88f }, 0 } },
    { "kar", { 7, {}, 0, { 0.55f, 0.74f, 0.72f }, 0.85f, 0.11f, { 0.86f, 0.84f, 0.80f }, 0 } },
    { "mpet", { 8, {}, 0, { 0.60f, 0.72f, 0.62f }, 0.45f, 0.06f, { 0.84f, 0.85f, 0.82f }, 0 } },
};
#define PLANET_COUNT (int)(sizeof(PLANETS) / sizeof(PLANETS[0]))
static const BYTE* planet_actors[PLANET_COUNT];
static float sun_direction[3];


//____________________________________________________________
static void Find_Planets(const BYTE* space) {

    memset(planet_actors, 0, sizeof(planet_actors));
    const BYTE* light = *(const BYTE* const*)(space + SPACE_LIGHT);
    if (!planets_on || !light)
        return;
    memcpy(sun_direction, light + ACTOR_MATRIX + 24, sizeof(sun_direction));
    for (int i = 0; i < PLANET_COUNT; i++)
        planet_actors[i] = *(const BYTE* const*)(space + SPACE_BODIES + i * BODY_SIZE);
}


// Called for each model of the distant scene. True if it is a planet and need not be drawn any more.
//____________________________________________________________
bool Sky_Draw_Planet(const BYTE* actor, const SPACE3D_VIEW& view) {

    if (!planets_on || !actor || Space3D_Is_Main())
        return false;
    for (int i = 0; i < PLANET_COUNT; i++) {
        if (planet_actors[i] != actor)
            continue;
        SPACE3D_PLANET planet = PLANETS[i].look;
        const float* m = (const float*)(actor + ACTOR_MATRIX);
        for (int row = 0; row < 3; row++)
            planet.light[row] = m[row * 3] * sun_direction[0] + m[row * 3 + 1] * sun_direction[1] + m[row * 3 + 2] * sun_direction[2];
        planet.cloud_turn = (float)fmod(GetTickCount64() * 0.000004, 6.283185307179586);
        return Space3D_Add_Planet(view, planet);
    }
    return false;
}


//____________________________________________________________
static void Find_Planet_Pictures() {

    static const char* const kinds[]{ ".color.png", ".normal.png", ".surface.png", ".glow.png" };
    const auto pictures = Get_Mod_Pictures();
    std::vector<SPACE3D_PLANET_FILES> files(PLANET_COUNT);
    for (int i = 0; i < PLANET_COUNT; i++) {
        int count = 0;
        for (int k = 0; k < _countof(kinds); k++) {
            const auto found = pictures.find(std::string(MODPACK_PLANET) + PLANETS[i].name + kinds[k]);
            if (found != pictures.end()) {
                files[i].path[k] = found->second;
                count++;
            }
        }
        if (count && count < _countof(kinds)) {
            Debug_Info_Error("Planets: %s has only %d of its 4 pictures", PLANETS[i].name, count);
            files[i] = {};
        }
    }
    Space3D_Set_Planets(files);
}


// The sky as seen from a point of the map.
//____________________________________________________________
static void Make_Sky(int point, SPACE3D_SKY& sky) {

    sky = {};
    sky.key = point + 1;
    const int* here = (const int*)(NAV_POINT_TABLE + point * 20);
    for (int i = 0; i < _countof(CLOUDS) && sky.count < SPACE3D_CLOUDS; i++) {
        const int* there = (const int*)(NAV_POINT_TABLE + CLOUDS[i].point * 20);
        const float way[3]{ (float)(there[0] - here[0]), (float)(there[1] - here[1]), (float)(there[2] - here[2]) };
        const float distance = sqrtf(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
        const float part = distance / CLOUDS[i].reach;
        if (part > 1.9f)
            continue;
        SPACE3D_CLOUD& cloud = sky.clouds[sky.count++];
        for (int k = 0; k < 3; k++) {
            cloud.direction[k] = distance > 1.0f ? way[k] / distance : k == 0 ? 1.0f : 0.0f;
            cloud.colour[0][k] = CLOUDS[i].colour[0][k];
            cloud.colour[1][k] = CLOUDS[i].colour[1][k];
        }
        cloud.inside = part < 1.0f ? 1.0f - part * part : 0.0f;
        cloud.edge = part < 1.0f ? -0.35f + 0.35f * part : sqrtf(1.0f - 1.0f / (part * part));
        cloud.strength = part < 1.0f ? 1.0f : (1.9f - part) / 0.9f;
        cloud.seed = (float)(i + 1);
    }
}


//____________________________________________________________
bool Sky_Is_On() {
    return sky_on && Wide_3D_Is_On();
}


//____________________________________________________________
void Sky_Before_Stars(BYTE* space, bool in_between) {

    static bool is_searched = false;
    if (planets_on && !is_searched) {
        is_searched = true;
        Find_Planet_Pictures();
    }
    Find_Planets(space);
    stars_hidden = nullptr;
    const int ship = *(int*)(space + SPACE_VIEW_SHIP);
    const BYTE* actor = ship >= 0 && ship < 0x95 ? *(BYTE**)(space + ship * SHIP_SIZE + SHIP_ACTOR) : nullptr;
    STAR* stars = *(STAR**)(space + SPACE_STARS);
    if (!Sky_Is_On() || !actor || !stars)
        return;

    const int point = *(short*)NAV_CURRENT_POINT;
    if (point != sky_point && point >= 0 && point < NAV_POINTS) {
        SPACE3D_SKY sky;
        Make_Sky(point, sky);
        Space3D_Set_Sky(sky);
        sky_point = point;
    }
    const float focal = *(float*)STAR_FOCAL / 240.0f;
    // The normal one comes first, and does for all until they get their own.
    const int first = in_between ? Smooth_Picture() : SPACE3D_NORMAL, last = in_between ? first : SPACE3D_PICTURES - 1;
    for (int i = first; i <= last; i++)
        Space3D_Set_Sky_View((SPACE3D_PICTURE)i, (const float*)(actor + ACTOR_MATRIX), focal);

    const float* sun = sun_on && stars[0].picture == 0x28 ? stars[0].direction : nullptr;
    const float glare = *(BYTE*)FLARES_WANTED ? 1.0f : 0.0f;
    for (int i = first; i <= last; i++)
        Space3D_Set_Sun((SPACE3D_PICTURE)i, sun, glare);

    // The game leaves out a star without a direction.
    memcpy(stars_before, stars, sizeof(stars_before));
    for (int i = 0; i < STAR_COUNT; i++)
        if (stars[i].picture != 0x28)
            stars[i].direction[0] = stars[i].direction[1] = stars[i].direction[2] = 0.0f;
    stars_hidden = stars;
}


//____________________________________________________________
void Sky_After_Stars(BYTE* space) {

    if (stars_hidden && stars_hidden == *(STAR**)(space + SPACE_STARS))
        memcpy(stars_hidden, stars_before, sizeof(stars_before));
    stars_hidden = nullptr;
}


//____________________________________________________________
bool Sky_Has_Sun() {
    return sun_on && Sky_Is_On();
}


// Without them the game's own drawing of the sky has nothing to add.
//____________________________________________________________
bool Sky_Needs_Game_Stars(const BYTE* space) {
    const STAR* stars = *(STAR* const*)(space + SPACE_STARS);
    return !Sky_Has_Sun() || !Space3D_Is_Working() || !stars || stars[0].picture != 0x28;
}


//____________________________________________________________
void Modifications_Sky() {
    planets_on = EFFECTS_BUILD >= 27 && ConfigReadInt(L"SPACE", L"NEW_PLANETS", CONFIG_SPACE_NEW_PLANETS) == 1;
    sun_on = EFFECTS_BUILD >= 25 && ConfigReadInt(L"SPACE", L"NEW_SUN", CONFIG_SPACE_NEW_SUN) == 1;
    sky_on = ConfigReadInt(L"SPACE", L"NEW_SKY", CONFIG_SPACE_NEW_SKY) == 1;
}
