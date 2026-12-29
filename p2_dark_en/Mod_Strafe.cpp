// Lets the player's ship slide sideways, up and down. A flight program supplies the control law.
//
// Every ship in the game has a drift besides its forward speed: three numbers along the axes of space, added to its
// position each step. The game uses it for collisions and wrecks, and moves it slowly towards a second set of three, the
// drift the ship should have. Strafing adds to both, so a bump during a strafe still plays out as in the original.

#include "pch.h"

#include <cmath>

#include "dark.h"
#include "memwrite.h"
#include "modifications.h"
#include "ModPack.h"
#include "Mod_Strafe.h"
#include "P2Script.h"
#include "LegacyFlight.h"

#define SPACE_PLAYER 0x2785C            // number of the player's ship
#define SPACE_THROTTLE 0x27970          // keyboard or controller fraction set by Mod_Controller
#define SHIP_SIZE 0x3A0
#define SHIP_TYPE 0x11E8                // int16
#define SHIP_MODEL 0x1210               // the model's axes are at +0x2C: right, up, back
#define SHIP_DRIFT_WANTED 0x129C
#define SHIP_DRIFT 0x12B8
#define SHIP_HOLD 0x12EE                // 2: engines held, 8: turning held
#define TYPE_SPEED 0x4C6924
#define TYPE_DRIFT_LIMIT 0x4C6928
#define TYPE_SIZE 0x48

extern float f_cycle_Hz_Space;

static void* p_ship_step = (void*)0x452E20;
static void* p_read_mouse = (void*)0x4465C4;

static const int first_action = static_cast<int>(P2_ACTIONS::Strafe_Up);
static const float directions[8][2]{ {0, 1}, {1, 1}, {1, 0}, {1, -1}, {0, -1}, {-1, -1}, {-1, 0}, {-1, 1} };
static bool is_action_down[8]{};
static bool has_control = false;


//________________________________________________________
bool Strafe_Action(P2_ACTIONS action, bool is_down) {
    const int number = static_cast<int>(action) - first_action;
    if (number < 0 || number >= 8)
        return false;
    is_action_down[number] = is_down;
    return true;
}


//____________________________________________________________________
P2_ACTIONS Strafe_Between(P2_ACTIONS first, P2_ACTIONS second) {
    const int a = static_cast<int>(first) - first_action, b = static_cast<int>(second) - first_action;
    if (a < 0 || a >= 8 || b < 0 || b >= 8)
        return P2_ACTIONS::None;
    const float x = directions[a][0] + directions[b][0], y = directions[a][1] + directions[b][1];
    for (int i = 0; i < 8; i++)
        if (directions[i][0] == x && directions[i][1] == y)
            return static_cast<P2_ACTIONS>(first_action + i);
    return P2_ACTIONS::None;
}


struct STRAFE_SETTINGS {
    P2Script::Program program;
    bool is_on = false;
    bool boost = false;
    float strength = 0.5f;      // part of the ship's top speed
    float build_up = 0.4f;      // seconds to full strength
    int keys[4]{};              // up, right, down, left
};


//__________________________________________________________
static int Read_Key(const std::string& name) {
    static const struct { const char* name; int key; } names[]{ {"pageup", VK_PRIOR}, {"pagedown", VK_NEXT}, {"home", VK_HOME},
        {"end", VK_END}, {"insert", VK_INSERT}, {"delete", VK_DELETE} };
    for (auto& entry : names)
        if (!_stricmp(entry.name, name.c_str()))
            return entry.key;
    return name.size() == 1 && isalnum((unsigned char)name[0]) ? toupper((unsigned char)name[0]) : 0;
}


//________________________________________________
static STRAFE_SETTINGS Read_Settings() {
    STRAFE_SETTINGS settings;
    const MODPACK_SETTINGS* mod = Get_Mod_Feature("flight-script");
    if (!mod)
        mod = Get_Mod_Feature("strafe");
    if (!mod)
        return settings;
    auto text = [&](const char* name, const char* otherwise) {
        auto found = mod->find(name);
        return found == mod->end() ? std::string(otherwise) : found->second;
    };
    auto number = [&](const char* name, float otherwise, float low, float high) {
        const float value = (float)atof(text(name, std::to_string(otherwise).c_str()).c_str());
        return value >= low && value <= high ? value : otherwise;
    };
    const auto source = mod->find(".flight");
    std::string error;
    if (!settings.program.compile(source == mod->end() ? legacy_flight : source->second, P2Script::Event::Flight, error)) {
        Debug_Info_Error("Flight script: %s", error.c_str());
        return settings;
    }
    Debug_Info("Flight script: %s", source == mod->end() ? "legacy strafe" : "flight.p2s");
    settings.is_on = true;
    settings.boost = text("boost", "0") == "1";
    settings.strength = number("strength", 0.5f, 0.05f, 1.0f);
    settings.build_up = number("build_up", 0.4f, 0.0f, 5.0f);
    settings.keys[0] = Read_Key(text("key_up", "PageUp"));
    settings.keys[1] = Read_Key(text("key_right", "End"));
    settings.keys[2] = Read_Key(text("key_down", "PageDown"));
    settings.keys[3] = Read_Key(text("key_left", "Home"));
    Debug_Info("Strafe: on, strength %.2f, build-up %.2f s, directional boost %s", settings.strength, settings.build_up, settings.boost ? "on" : "off");
    return settings;
}


//______________________________________________________
static void __cdecl Strafe_Step(BYTE* space, int ship_number) {

    if (ship_number != *(int*)(space + SPACE_PLAYER))
        return;
    const bool can_strafe = has_control;
    has_control = false;
    static const STRAFE_SETTINGS settings = [] {
        try { return Read_Settings(); }
        catch (const std::exception&) {
            Debug_Info_Error("Insufficient memory for the flight script");
            return STRAFE_SETTINGS{};
        }
    }();
    if (!settings.is_on)
        return;

    static float side = 0, up = 0;      // velocity in ship coordinates
    static float added[3]{};            // what the ship's drift has from here
    BYTE* ship = space + ship_number * SHIP_SIZE;
    float* wanted = (float*)(ship + SHIP_DRIFT_WANTED);
    float* drift = (float*)(ship + SHIP_DRIFT);

    // Something else has set the drift, such as a new flight, a wreck or a weapon which stops the ship. That stands.
    if (memcmp(wanted, added, sizeof(added)))
        added[0] = added[1] = added[2] = side = up = 0;
    if (!can_strafe) {
        // The game flies the ship: a jump, a landing. Let go, and let the game slow the drift down.
        if (added[0] || added[1] || added[2])
            wanted[0] = wanted[1] = wanted[2] = 0;
        added[0] = added[1] = added[2] = side = up = 0;
        return;
    }

    float to_side = 0, to_up = 0;
    if (!(ship[SHIP_HOLD] & 10)) {
        for (int i = 0; i < 8; i++)
            if (is_action_down[i] || (i % 2 == 0 && settings.keys[i / 2] && p2_keyboard_state_main[settings.keys[i / 2]])) {
                to_side += directions[i][0];
                to_up += directions[i][1];
            }
    }
    if (!to_side && !to_up && !side && !up && !added[0] && !added[1] && !added[2])
        return;

    const short model = *(short*)(ship + SHIP_TYPE);
    if (model <= 0 || model >= 0x8F || !*(BYTE**)(ship + SHIP_MODEL))
        return;
    const int type = model * TYPE_SIZE;
    const float top = *(float*)(TYPE_SPEED + type);
    const float limit = *(float*)(TYPE_DRIFT_LIMIT + type);
    float& requested = *(float*)(ship + SPACE_PC_SHIP_STRUCT_FT_OFFSET);
    const float throttle = *(float*)(space + SPACE_THROTTLE);
    const bool burning = *(short*)(ship + SPACE_PC_SHIP_STRUCT_AFTERBURNER_OFFSET) && requested > top
        && throttle >= 0 && throttle <= 1 && (to_side || to_up);
    P2Script::Inputs input;
    input.ship = (float)model;
    input.x = to_side;
    input.y = to_up;
    input.last_x = side;
    input.last_y = up;
    input.hz = f_cycle_Hz_Space;
    input.top = top;
    input.limit = limit;
    input.throttle = throttle;
    input.demand = requested;
    input.burning = burning ? 1.f : 0.f;
    input.strength = settings.strength;
    input.ramp = settings.build_up;
    input.boost = settings.boost ? 1.f : 0.f;
    P2Script::Outputs command;
    static bool fault = false;
    if (!fault && (!(limit > 0 && top > 0) || !settings.program.run(input, command))) {
        Debug_Info_Error("Flight script: invalid arithmetic or input, disabling it for this session");
        fault = true;
    }

    // Only the game can start the burner or spend its fuel. A script can divert
    // existing thrust, never demand a higher forward speed or bypass an engine hold.
    const float magnitude = hypotf(command.x, command.y);
    const float previous = hypotf(side, up);
    const float cap = min(limit, max(previous, burning && command.redirect > 0 ? requested : top));
    const float fraction = magnitude > cap && magnitude > 0 ? cap / magnitude : 1;
    side = command.x * fraction;
    up = command.y * fraction;
    if (fault || (ship[SHIP_HOLD] & 10))
        side = up = 0;
    else if (burning && command.redirect > 0)
        requested = top * throttle;
    if (!side && !up && !added[0] && !added[1] && !added[2])
        return;

    const float* axes = (const float*)(*(BYTE**)(ship + SHIP_MODEL) + 0x2C);
    for (int i = 0; i < 3; i++) {
        const float now = axes[i] * side + axes[3 + i] * up;
        drift[i] += now - added[i];
        wanted[i] = added[i] = now;
    }
}


//______________________________________________________
static void __declspec(naked) ship_step_hook(void) {
    __asm {
        pushad
        push edx
        push eax
        call Strafe_Step
        add esp, 8
        popad
        jmp p_ship_step
    }
}


// Runs only in the steps where the player flies the ship.
//______________________________________________________
static void __declspec(naked) player_control_hook(void) {
    __asm {
        mov has_control, 1
        jmp p_read_mouse
    }
}


//___________________________
void Modifications_Strafe() {
    FuncReplace32(0x44E450, 0x49CC, (DWORD)&ship_step_hook);
    // The new mouse control has replaced this call by now. Go on to it.
    p_read_mouse = FuncChain32(0x44FDE8, 0xFFFF67D8, (DWORD)&player_control_hook);
}
