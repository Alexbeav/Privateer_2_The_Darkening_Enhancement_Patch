// Courses which use the system jumps.
//
// The game has a table with the next point on the way from any point to any other. Its courses never use the six pairs of
// system jumps, though they often save ten jumps or more. This makes a second table which does, for the autopilot and the
// map. The game's own table stays, because missions measure distances with it.
//
// At a system jump the autopilot then jumps to the other side like any other jump, and the usual 200 credits are paid.
// With less than that the game's own courses are used, so the ship never goes through without paying.
// Flying into a system jump by hand sets the course to its other side. The course from before is put back after the jump.

#include "pch.h"

#include "dark.h"
#include "memwrite.h"
#include "modifications.h"
#include "configTools.h"
#include "Mod_Route.h"

#ifndef EFFECTS_BUILD
#define EFFECTS_BUILD 18
#endif

#define POINTS 226
#define GAME_TABLE 0x4CDADC
#define GATES 12
#define GATE_POINTS 0x4CC63C            // int16 every 20 bytes, two sides after each other
#define GATE_PRICE 200
#define CREDITS 0x52E23C
#define ROUTE_PLAYER 0x2785C
#define ROUTE_SHIP_SIZE 0x3A0
#define SHIP_CURRENT 0x13B2             // int16, point
#define SHIP_DESTINATION 0x13B4         // int16, point
#define SHIP_THROUGH_GATE 0x13B6        // int16, the next jump goes straight to the destination

static BYTE table[POINTS * POINTS];
static bool is_on = false;

static void* p_enter_gate = (void*)0x44D5D8;
static void* p_change_place = (void*)0x443DBF;
static void* p_pay = (void*)0x4469E0;

// A jump through a gate flown by hand: where from and to, and the course before it.
static int gate_from = -1, gate_to = -1, course = -1;
static short before_through = 0, before_destination = 0;


//____________________________________________
static int Gate_Point(int gate) {
    return *(const short*)(GATE_POINTS + gate * 20);
}


//____________________________________________
static bool Is_Gate_Jump(int from, int to) {
    for (int gate = 0; gate < GATES; gate++)
        if (Gate_Point(gate) == from && Gate_Point(gate ^ 1) == to)
            return true;
    return false;
}


//____________________________________________
static void Make_Table() {

    const BYTE* original = (const BYTE*)GAME_TABLE;
    static BYTE near_points[POINTS][16];
    int near_count[POINTS]{};
    for (int from = 0; from < POINTS; from++)
        for (int to = 0; to < POINTS; to++)
            if (from != to && near_count[from] < 16 && (original[from * POINTS + to] == to || Is_Gate_Jump(from, to)))
                near_points[from][near_count[from]++] = (BYTE)to;

    for (int to = 0; to < POINTS; to++) {
        // How far every point is from this one.
        int distance[POINTS], queue[POINTS], first = 0, last = 0;
        for (int& d : distance)
            d = POINTS;
        distance[to] = 0;
        queue[last++] = to;
        while (first < last) {
            const int at = queue[first++];
            for (int i = 0; i < near_count[at]; i++)
                if (distance[near_points[at][i]] == POINTS) {
                    distance[near_points[at][i]] = distance[at] + 1;
                    queue[last++] = near_points[at][i];
                }
        }
        for (int from = 0; from < POINTS; from++) {
            BYTE next = original[from * POINTS + to];
            // The game's own step is kept where it is as short.
            if (from != to && next < POINTS && distance[next] != distance[from] - 1)
                for (int i = 0; i < near_count[from]; i++)
                    if (distance[near_points[from][i]] == distance[from] - 1) {
                        next = near_points[from][i];
                        break;
                    }
            table[from * POINTS + to] = next;
        }
    }
}


//____________________________________________
// The course for what the player can pay.
//____________________________________________
static const BYTE* Table_Now() {
    return *(const int*)CREDITS >= GATE_PRICE ? table : (const BYTE*)GAME_TABLE;
}


//____________________________________________
static short& Player_Value(BYTE* space, int offset) {
    return *(short*)(space + *(int*)(space + ROUTE_PLAYER) * ROUTE_SHIP_SIZE + offset);
}


//____________________________________________
static void __cdecl Before_Gate(BYTE* space) {
    before_through = Player_Value(space, SHIP_THROUGH_GATE);
    before_destination = Player_Value(space, SHIP_DESTINATION);
}


//____________________________________________
static void __cdecl After_Gate(BYTE* space) {
    if (before_through || !Player_Value(space, SHIP_THROUGH_GATE))
        return;
    gate_from = Player_Value(space, SHIP_CURRENT);
    gate_to = Player_Value(space, SHIP_DESTINATION);
    course = before_destination;
}


// The player's ship is about to change place. Its record still has the point it leaves.
//____________________________________________
static void __cdecl Before_Change(BYTE* space) {

    const int from = Player_Value(space, SHIP_CURRENT);
    short& destination = Player_Value(space, SHIP_DESTINATION);
    const bool by_hand = gate_from >= 0 && from == gate_from && destination == gate_to;
    if (by_hand) {
        if (course >= 0 && course < POINTS && course != from)
            destination = (short)course;
    }
    else if (from >= 0 && from < POINTS && destination >= 0 && destination < POINTS && Is_Gate_Jump(from, Table_Now()[from * POINTS + destination])) {
        __asm {
            push edx
            mov eax, space
            mov edx, -GATE_PRICE
            call p_pay
            pop edx
        }
    }
    gate_from = gate_to = course = -1;
}


//____________________________________________
static void __declspec(naked) enter_gate_hook(void) {
    __asm {
        pushad
        push eax
        call Before_Gate
        add esp, 4
        popad
        push eax                        // the space structure
        call p_enter_gate
        xchg eax, [esp]
        pushad
        push eax
        call After_Gate
        add esp, 4
        popad
        pop eax
        ret
    }
}


//____________________________________________
static void __declspec(naked) change_place_hook(void) {
    __asm {
        pushad
        push eax
        call Before_Change
        add esp, 4
        popad
        jmp p_change_place
    }
}


// In place of "mov al, [edx + eax * 2 + table]" in the autopilot's jump.
//____________________________________________
static void __declspec(naked) next_point_hook(void) {
    __asm {
        cmp dword ptr ds:[CREDITS], GATE_PRICE
        jl original
        mov al, byte ptr table[edx + eax * 2]
        ret
        original:
        mov al, byte ptr ds:[edx + eax * 2 + GAME_TABLE]
        ret
    }
}


// In place of "mov dl, [edx + table]" in the game's map.
//____________________________________________
static void __declspec(naked) map_line_hook(void) {
    __asm {
        cmp dword ptr ds:[CREDITS], GATE_PRICE
        jl original
        mov dl, byte ptr table[edx]
        ret
        original:
        mov dl, byte ptr ds:[edx + GAME_TABLE]
        ret
    }
}


// In place of "mov al, [eax + table]" in the game's map.
//____________________________________________
static void __declspec(naked) map_count_hook(void) {
    __asm {
        cmp dword ptr ds:[CREDITS], GATE_PRICE
        jl original
        mov al, byte ptr table[eax]
        ret
        original:
        mov al, byte ptr ds:[eax + GAME_TABLE]
        ret
    }
}


// A call instead of an instruction which reads the table. The game does not use the flags from before any of them.
//____________________________________________
static void Replace_Lookup(DWORD address, const BYTE* was, int length, void* hook) {
    BYTE expected[8], call[8];
    memcpy(expected, was, length);
    memset(call, 0x90, sizeof(call));
    call[0] = 0xE8;
    *(DWORD*)(call + 1) = (DWORD)hook - (address + 5);
    MemWriteString(address, expected, call, length);
}


//____________________________________________
const BYTE* Route_Table() {
    return is_on ? Table_Now() : (const BYTE*)GAME_TABLE;
}


//____________________________________________
void Modifications_Route() {
#if EFFECTS_BUILD >= 18
    if (!ConfigReadInt(L"SPACE", L"GATE_ROUTES", CONFIG_SPACE_GATE_ROUTES))
        return;
    Make_Table();
    is_on = true;
    static const BYTE jump[]{ 0x8A, 0x84, 0x42, 0xDC, 0xDA, 0x4C, 0x00 };
    static const BYTE line[]{ 0x8A, 0x92, 0xDC, 0xDA, 0x4C, 0x00 };
    static const BYTE count[]{ 0x8A, 0x80, 0xDC, 0xDA, 0x4C, 0x00 };
    Replace_Lookup(0x451A7A, jump, sizeof(jump), &next_point_hook);
    Replace_Lookup(0x45B0F6, line, sizeof(line), &map_line_hook);
    Replace_Lookup(0x45B2EF, count, sizeof(count), &map_count_hook);
    FuncReplace32(0x448610, 0x4FC4, (DWORD)&enter_gate_hook);
    FuncReplace32(0x448632, 0x4FA2, (DWORD)&enter_gate_hook);
    FuncReplace32(0x451AE4, 0xFFFF22D7, (DWORD)&change_place_hook);
#endif
}
