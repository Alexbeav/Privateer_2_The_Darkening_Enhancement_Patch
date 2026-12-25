// Fewer ships by chance, and an enemy level which leaves the player's wealth out.
//
// The game adds ships by chance in two cases: on arrival at a point, and during flight while few ships are around. Both
// go through the routine at 0x44467A. Ships of a mission or of the story are added elsewhere and stay as they are.
//
// Each point has eight chances: traders, patrols, bounty hunters and then five gangs which attack the player. Every one is
// tried on its own and brings one or two ships, so an arrival can meet ten attackers. Below the original hostility the gangs'
// chances are smaller and only one gang comes at a time. The first three stay as they are.
//
// The enemy level (0x52E24C, 0 to 15) sets how often enemies fire, how fast they turn and how many come. The game takes
// the highest of three: a level from the player's kills, one from cash, cargo, ship and equipment, and one set by the story.

#include "pch.h"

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
#define POINT_GANGS 0x4CC737            // five chances, every 20 bytes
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
