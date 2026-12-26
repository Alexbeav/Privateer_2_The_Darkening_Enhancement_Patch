// Fewer ships by chance, and an enemy level which leaves the player's wealth out.
//
// The game adds ships by chance in two cases: on arrival at a point, and during flight while few ships are around. Both
// go through the routine at 0x44467A. Ships of a mission or of the story are added elsewhere and stay as they are.
//
// The routine reads seven chances of a point: traders, patrols and then five gangs which attack the player (Kindred, Jincilla,
// Kiowan, Chirichan, Papogod). Every one is tried on its own and brings one or two ships, so an arrival can meet ten
// attackers. Below the original hostility the gangs' chances are smaller and only one gang comes at a time. The first two stay
// as they are. The byte after them (0x4CC73B) belongs to another routine, for calls about work.
//
// The enemy level (0x52E24C, 0 to 15) sets how often enemies fire, how fast they turn and how many come. The game takes
// the highest of three: a level from the player's kills, one from cash, cargo, ship and equipment, and one set by the story.

#include "pch.h"
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <string>

#include "dark.h"
#include "memwrite.h"
#include "modifications.h"
#include "configTools.h"
#include "Mod_Enemies.h"

#ifndef EFFECTS_BUILD
#define EFFECTS_BUILD 18
#endif

#define IN_FLIGHT 2                     // the second argument of the game's routine: 0 none, 1 on arrival, 2 in flight

static void* p_add_ships = (void*)0x44467A;
// A gang's chance in percent of the original, by hostility (original, calmer, quiet), on arrival and in flight.
static const int chances[3][2]{ {100, 100}, {50, 33}, {20, 0} };
#define POINT_GANGS 0x4CC736            // five chances, every 20 bytes
#define GANGS 5
#define CURRENT_POINT 0x52E2FC
#define ENEMY_LEVEL 0x52E24C
#define LEVEL_SHIPS 0x4BB288            // most ships by enemy level, every 20 bytes
static int hostility = 0;
static DWORD chance_state = 0x1D872B41;


static BYTE original_chances[GANGS];
static BYTE* changed_chances = nullptr;


//____________________________________________
static DWORD Chance() {
    // Its own numbers, so the game's chance stays as it was.
    chance_state ^= chance_state << 13;
    chance_state ^= chance_state >> 17;
    chance_state ^= chance_state << 5;
    return chance_state;
}


// Decides which gang comes, and tells the game by a chance of all or nothing.
//____________________________________________
static void __cdecl Before_Ships(int when) {

    const int point = *(const int*)CURRENT_POINT;
    changed_chances = nullptr;
    if (point < 0 || point >= 226)
        return;
    changed_chances = (BYTE*)POINT_GANGS + point * 20;
    memcpy(original_chances, changed_chances, GANGS);

    const int level = *(const int*)ENEMY_LEVEL;
    const int out_of = level >= 0 && level <= 15 ? 100 + (5 - *(const int*)(LEVEL_SHIPS + level * 20)) * 20 : 100;
    int coming[GANGS], count = 0;
    for (int i = 0; i < GANGS; i++)
        if ((int)(Chance() % (out_of * 100)) < original_chances[i] * chances[hostility][when == IN_FLIGHT ? 1 : 0])
            coming[count++] = i;
    memset(changed_chances, 0, GANGS);
    if (count)
        changed_chances[coming[Chance() % count]] = 255;
}


//____________________________________________
static void __cdecl After_Ships() {
    if (changed_chances)
        memcpy(changed_chances, original_chances, GANGS);
    changed_chances = nullptr;
}


//____________________________________________
static void __declspec(naked) add_ships_hook(void) {
    __asm {
        pushad
        push edx
        call Before_Ships
        add esp, 4
        popad
        call p_add_ships
        pushad
        call After_Ships
        popad
        ret
    }
}


// The flight log: who turns up, who is after the player, and what the player targets.
//____________________________________________
#define LOG_FIRST_SHIP 0x1D
#define LOG_SHIPS 0x95
#define LOG_SHIP_BYTES 0x3A0
#define LOG_TEXT 0x52D51C               // the game's texts: a list of offsets
#define LOG_MOST_BYTES 1000000

static struct { int type, side; } logged[LOG_SHIPS];
static int logged_point = -1, logged_target = -1;
static bool is_logging = false;
static bool was_military_after_player = false;

static void Log_Line(const char* format, ...) {
    static FILE* file = nullptr;
    if (!file) {
        std::wstring path = GetAppDataPath();
        if (!path.empty())
            path += L"\\";
        path += L"p2_flight.log";
        file = _wfsopen(path.c_str(), L"a", _SH_DENYWR);
        if (file && _fseeki64(file, 0, SEEK_END) == 0 && ftell(file) > LOG_MOST_BYTES) {
            fclose(file);
            file = _wfsopen(path.c_str(), L"w", _SH_DENYWR);
        }
        if (!file)
            return;
    }
    SYSTEMTIME now;
    GetLocalTime(&now);
    fprintf(file, "%04d-%02d-%02d %02d:%02d:%02d  ", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
    va_list list;
    va_start(list, format);
    vfprintf(file, format, list);
    va_end(list);
    fputc('\n', file);
    fflush(file);
}

static const char* Ship_Name(int type) {
    const char* text = *(const char* const*)LOG_TEXT;
    const int number = *(const short*)(0x4C6910 + type * 0x48);
    return text && number > 0 && number < 0x250 ? text + ((const int*)text)[number] : "?";
}

static const char* Side_Name(int side) {
    static const char* const names[]{ "yours", "side 1", "civilian", "military", "Kindred", "Jincilla", "Kiowan", "Chirichan", "Papogod" };
    return side >= 0 && side < 9 ? names[side] : "unknown side";
}

void Contacts_New_Flight() {
    is_logging = ConfigReadInt(L"SPACE", L"FLIGHT_LOG", CONFIG_SPACE_FLIGHT_LOG) != 0;
    memset(logged, 0, sizeof(logged));
    logged_point = logged_target = -1;
    was_military_after_player = false;
}

void Contacts_Update(const BYTE* space) {

    if (!is_logging)
        return;
    const int player = *(const int*)(space + 0x2785C), point = *(const int*)CURRENT_POINT;
    if (player < 0 || player >= LOG_SHIPS)
        return;
    const BYTE* own = space + player * LOG_SHIP_BYTES;
    if (point != logged_point) {
        logged_point = point;
        memset(logged, 0, sizeof(logged));
        Log_Line("At point %d", point);
    }
    const bool is_after_player = *(const int*)MILITARY_AFTER_PLAYER > 0;
    if (is_after_player != was_military_after_player)
        Log_Line(is_after_player ? "The military is now hostile to you" : "The military is no longer hostile to you");
    was_military_after_player = is_after_player;

    const float* here = *(const float* const*)(own + 0x127C);
    for (int i = LOG_FIRST_SHIP; i < LOG_SHIPS; i++) {
        const BYTE* record = space + i * LOG_SHIP_BYTES;
        const bool is_here = i != player && Is_Ship(record) && record[0x127A] && *(const short*)(record + 0x13B2) == point;
        const int type = is_here ? *(const short*)(record + 0x11E8) : 0, side = is_here ? *(const short*)(record + 0x12DC) : 0;
        if (type == logged[i].type && side == logged[i].side)
            continue;
        if (logged[i].type)
            Log_Line("  - %d %s left or was destroyed", i, Ship_Name(logged[i].type));
        logged[i] = { type, side };
        const float* there = *(const float* const*)(record + 0x127C);
        if (type && here && there)
            Log_Line("  + %d %s, %s, %s, %.0f away", i, Ship_Name(type), Side_Name(side), Is_Hostile(record) ? "HOSTILE" : "not hostile",
                sqrtf((there[0] - here[0]) * (there[0] - here[0]) + (there[1] - here[1]) * (there[1] - here[1]) + (there[2] - here[2]) * (there[2] - here[2])));
    }
    const int target = *(const short*)(own + 0x1218);
    if (target != logged_target && target >= LOG_FIRST_SHIP && target < LOG_SHIPS && Is_Ship(space + target * LOG_SHIP_BYTES)) {
        const BYTE* record = space + target * LOG_SHIP_BYTES;
        Log_Line("  you target %d %s, %s, %s", target, Ship_Name(*(const short*)(record + 0x11E8)), Side_Name(*(const short*)(record + 0x12DC)), Is_Hostile(record) ? "HOSTILE" : "not hostile");
    }
    logged_target = target;
}


//____________________________________________
void Modifications_Enemies() {

    hostility = ConfigReadInt(L"SPACE", L"HOSTILITY", CONFIG_SPACE_HOSTILITY);
    if (hostility < 0 || hostility > 2)
        hostility = 0;
    if (hostility) {
        chance_state ^= GetTickCount();
        if (!chance_state)
            chance_state = 1;
        FuncReplace32(0x439D83, 0xA8F3, (DWORD)&add_ships_hook);
        FuncReplace32(0x44466E, 0x08, (DWORD)&add_ships_hook);
    }
#if EFFECTS_BUILD >= 15
    if (!ConfigReadInt(L"SPACE", L"WEALTH_RAISES_ENEMIES", CONFIG_SPACE_WEALTH_RAISES_ENEMIES))
        MemWrite8(0x4371DE, 0x7E, 0xEB);
#endif
}
