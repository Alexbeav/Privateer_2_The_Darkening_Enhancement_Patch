// Shows the guns and missiles on ships.
//
// The game knows which gun is on which mount of a ship, and where each mount is, but never draws the guns. A mod brings the
// models: gun0_d1 to gun6_d1 near, gun0_d2 to gun6_d2 far, gunp_d1 and gunp_d2 for pylons, and the texture GUNSHD.
// The missiles use the game's own models, which it always keeps loaded. Each hangs near
// where its launch starts (racks.h), and is gone once fired.
// Nothing here changes how guns and missiles work or where shots start.

#include "pch.h"

#include <cmath>
#include <string>
#include <vector>

#include "configTools.h"
#include "guns.h"
#include "racks.h"
#include "memwrite.h"
#include "modifications.h"
#include "Mod_Guns.h"
#include <atomic>
#include "Mod_Wide.h"
#include "ModPack.h"
#include "Space3D.h"
#include "SpaceTexture.h"

#ifndef EFFECTS_BUILD
#define EFFECTS_BUILD 51
#endif

#define SPACE_PLAYER 0x2785C
#define SPACE_SLOTS 0x25DF8             // int, 1 for each loaded model in use
#define SPACE_MODELS 0x24430            // the loaded models
#define SPACE_MODEL_SLOTS 0x256C8       // 14 bytes per model number: int16 slot for each of its sizes, -1 when not loaded
#define SLOTS 0x18C
#define MODEL_NUMBERS 0x84
#define SHIP_COUNT 0x95
#define SHIP_SIZE 0x3A0
#define SHIP_TYPE 0x11E8
#define SHIP_ACTOR 0x1210
#define SHIP_GUNS 0x1370                // int, 8 bytes apart, -1 after the last
#define SHIP_MISSILES_USED 0x13B0       // int16: ships other than the player's fire their racks in order
#define ACTOR_MODEL 0x18
#define MODEL_TOP 0x3C                  // float, its highest point
#define RACKS 8
#define MISSILE_KINDS 9
#define TYPE_MISSILE 0x2B               // ship type of the first kind
#define PYLON GUN_KINDS
#define PYLON_LENGTH 0.2f               // of its model

static const BYTE* const mount_ships = (const BYTE*)0x4C4710;   // ship types
static const float* const mounts = (const float*)0x4C4798;      // 57 floats per ship, the first 24 for its guns
static const float* const racks = (const float*)0x4C4738;       // 57 floats per ship, the first 24 for its missiles
static const int* const player_missiles = (const int*)0x52E344; // kind and how many, per rack
static const int* const player_guns = (const int*)0x52E384;     // kind and whether there is one

static const char* const names[2][GUN_KINDS + 1]{
    { "gun0_d1.iff", "gun1_d1.iff", "gun2_d1.iff", "gun3_d1.iff", "gun4_d1.iff", "gun5_d1.iff", "gun6_d1.iff", "gunp_d1.iff" },
    { "gun0_d2.iff", "gun1_d2.iff", "gun2_d2.iff", "gun3_d2.iff", "gun4_d2.iff", "gun5_d2.iff", "gun6_d2.iff", "gunp_d2.iff" },
};

static std::atomic<bool> visible_pack_on{ true };
void Guns_Set_Visible_Pack(bool on) { visible_pack_on.store(on, std::memory_order_relaxed); }
static bool guns_on = true;
static bool missiles_on = true;
static void* p_load_first_models = (void*)0x44940C;
static const BYTE* gun_models[2][GUN_KINDS + 1]{};
static const BYTE* models_from = nullptr;       // the space data they were loaded for


//____________________________________________________________
static void Load_Model(BYTE* space, int slot, const char* name) {
    __asm {
        pushad
        mov eax, space
        mov edx, slot
        mov ebx, name
        xor ecx, ecx
        mov esi, 0x449C9C
        call esi
        popad
    }
}


// The game stops when a file is missing, so look first.
//____________________________________________________________
static bool Has_Files() {
    std::vector<std::string> wanted;
    for (const auto& size : names)
        wanted.insert(wanted.end(), size, size + GUN_KINDS + 1);
    return SpaceTexture_Has(Get_Game_File_Path("SPACEGEO.IFF"), wanted) && SpaceTexture_Has(Get_Game_File_Path("SPACETEX.IFF"), { "gunshd.iff" });
}


// The game has just loaded the models it always keeps. It throws all of them away when the player lands.
//____________________________________________________________
static void __cdecl Load_Guns(BYTE* space) {
    models_from = nullptr;
    if (!visible_pack_on.load(std::memory_order_relaxed))
        return;
    if (!Has_Files()) {
        Debug_Info("Guns: no mod has models for them");
        return;
    }
    // From the end, as the game takes the first free one for its own.
    int slot = SLOTS;
    for (int size = 0; size < 2; size++) {
        for (int kind = 0; kind <= GUN_KINDS; kind++) {
            do {
                if (--slot < 0)
                    return;
            } while (*(int*)(space + SPACE_SLOTS + slot * 4));
            Load_Model(space, slot, names[size][kind]);
            *(int*)(space + SPACE_SLOTS + slot * 4) = 1;
            gun_models[size][kind] = *(const BYTE**)(space + SPACE_MODELS + slot * 4);
        }
    }
    models_from = space;
}


// EAX: the space data.
//____________________________________________________________
static void __declspec(naked) load_first_models_hook(void) {
    __asm {
        push eax
        call p_load_first_models
        pop eax
        pushad
        push eax
        call Load_Guns
        add esp, 4
        popad
        ret
    }
}


// The game's own model of a kind of ship, or nullptr when it is not loaded.
//____________________________________________________________
static const BYTE* Loaded_Model(const BYTE* space, WORD type, int size) {
    const int number = *(short*)(0x4C6912 + type * 0x48);
    if (number < 0 || number >= MODEL_NUMBERS)
        return nullptr;
    const short slot = *(const short*)(space + SPACE_MODEL_SLOTS + number * 14 + size * 2);
    return slot >= 0 && slot < SLOTS ? *(const BYTE* const*)(space + SPACE_MODELS + slot * 4) : nullptr;
}


// Which of its sizes a ship is drawn with: 0 is the nearest. -1 when it is not its usual model, such as a wreck.
//____________________________________________________________
static int Model_Size(const BYTE* space, WORD type, const BYTE* model) {
    for (int size = 0; size < 3; size++)
        if (model && Loaded_Model(space, type, size) == model)
            return size;
    return -1;
}


// Draws a model turned by "roll", made larger by "scale" (only up and down by "stretch") and moved to "place", all in the ship's axes.
//____________________________________________________________
static void Draw_Part(const BYTE* model, const SPACE3D_VIEW& ship, float roll, float scale, float stretch, const float place[3]) {

    const float c = cosf(roll * 0.01745329252f), s = sinf(roll * 0.01745329252f);
    const float part[4][3]{ { c * scale, s * scale, 0.0f }, { -s * scale * stretch, c * scale * stretch, 0.0f }, { 0.0f, 0.0f, scale }, { place[0], place[1], place[2] } };
    float to_view[12], to_screen[16];
    for (int row = 0; row < 4; row++) {
        for (int k = 0; k < 3; k++)
            to_view[row * 3 + k] = part[row][0] * ship.model_to_view[k] + part[row][1] * ship.model_to_view[3 + k] +
                part[row][2] * ship.model_to_view[6 + k] + (row == 3 ? ship.model_to_view[9 + k] : 0.0f);
        for (int k = 0; k < 4; k++)
            to_screen[row * 4 + k] = part[row][0] * ship.model_to_screen[k] + part[row][1] * ship.model_to_screen[4 + k] +
                part[row][2] * ship.model_to_screen[8 + k] + (row == 3 ? ship.model_to_screen[12 + k] : 0.0f);
    }
    SPACE3D_VIEW view = ship;
    view.model_to_view = to_view;
    view.model_to_screen = to_screen;
    Space3D_Add_Model(model, nullptr, view, true);
}


//____________________________________________________________
static void Draw_Missiles(const BYTE* space, const BYTE* record, WORD type, int which, int size, bool is_player, const SPACE3D_VIEW& view) {

    const short* carried = (const short*)(0x4C8FFA + type * 0x36);
    const int used = *(const short*)(record + SHIP_MISSILES_USED);
    for (int i = 0; i < RACKS; i++) {
        const int kind = is_player ? (player_missiles[i * 2 + 1] > 0 ? player_missiles[i * 2] : -1) : (i >= used ? carried[i] : -1);
        if (kind < 0 || kind >= MISSILE_KINDS)
            continue;
        const BYTE* model = Loaded_Model(space, (WORD)(TYPE_MISSILE + kind), size);
        const float* rack = racks + which * 57 + i * 3;
        if (!model)
            continue;
        const RACK_FIT& fit = RACK_FITS[which][i];
        const float thinner = RACK_HALF_HEIGHT - *(const float*)(model + MODEL_TOP);
        const float place[3]{ rack[0] + fit.move[0], rack[1] + fit.move[1] - fit.side * thinner, rack[2] + fit.move[2] };
        Draw_Part(model, view, 0.0f, 1.0f, 1.0f, place);
    }
}


//____________________________________________________________
void Guns_Draw(const BYTE* space, int ship) {

    if (!space || !visible_pack_on.load(std::memory_order_relaxed) || (!guns_on && !missiles_on) || ship < 0 || ship >= SHIP_COUNT || !Wide_3D_Is_On())
        return;
    const BYTE* record = space + ship * SHIP_SIZE;
    const WORD type = *(const WORD*)(record + SHIP_TYPE);
    const BYTE* actor = *(const BYTE* const*)(record + SHIP_ACTOR);
    int which = 0;
    while (which < GUN_SHIPS && mount_ships[which] != type)
        which++;
    if (which == GUN_SHIPS || !actor)
        return;
    const int size = Model_Size(space, type, *(const BYTE* const*)(actor + ACTOR_MODEL));
    if (size < 0 || size > 1)
        return;

    SPACE3D_VIEW view;
    Wide_3D_Get_View(view);
    const bool is_player = ship == *(const int*)(space + SPACE_PLAYER);
    if (missiles_on)
        Draw_Missiles(space, record, type, which, size, is_player, view);
    if (!guns_on || space != models_from)
        return;
    for (int i = 0; i < GUN_MOUNTS; i++) {
        const int kind = is_player ? (player_guns[i * 2 + 1] ? player_guns[i * 2] : -1) : *(const int*)(record + SHIP_GUNS + i * 8);
        if (kind == -1 && !is_player)
            break;
        if (kind < 0 || kind >= GUN_KINDS)
            continue;
        const GUN_FIT& fit = GUN_FITS[which][i][kind];
        if (!(fit.scale > 0.0f))
            continue;
        const float* mount = mounts + which * 57 + i * 3;
        const float place[3]{ mount[0], mount[1], mount[2] + fit.back };
        Draw_Part(gun_models[size][kind], view, fit.roll, fit.scale, 1.0f, place);
        if (fit.pylon_length > 0.0f) {
            const float turn = fit.roll * 0.01745329252f;
            const float top[3]{ place[0] - fit.pylon_from * sinf(turn), place[1] + fit.pylon_from * cosf(turn), place[2] + fit.pylon_z };
            Draw_Part(gun_models[size][PYLON], view, fit.roll, 1.0f, fit.pylon_length / PYLON_LENGTH, top);
        }
    }
}


//________________________
void Modifications_Guns() {
    guns_on = EFFECTS_BUILD >= 35 && ConfigReadInt(L"SPACE", L"SHOW_GUNS", CONFIG_SPACE_SHOW_GUNS) != 0;
    missiles_on = EFFECTS_BUILD >= 36 && ConfigReadInt(L"SPACE", L"SHOW_MISSILES", CONFIG_SPACE_SHOW_MISSILES) != 0;
    if (guns_on)
        FuncReplace32(0x4387B2, 0x010C56, (DWORD)&load_first_models_hook);
}
