// Room for detailed models.
//
// The game keeps every model it has loaded until its memory runs low, and then only sees to 300 KB. Detailed models need more
// than that while they load. It also has just 1000 places for materials and 200 for textures, which it does not check: with
// more memory those run out first, and the game stops. So models no ship uses any more go earlier here.

#include "pch.h"

#include "memwrite.h"
#include "modifications.h"
#include "Mod_Models.h"

#ifndef EFFECTS_BUILD
#define EFFECTS_BUILD 38
#endif

#define MODEL_NUMBERS 0x84
#define SPACE_MODEL_USERS 0x256C2       // 14 bytes per model number: int16 users for each of its sizes, -1 when not loaded
#define SPACE_MATERIALS 0x26894
#define MATERIALS 1000
#define TEXTURES 200
#define WANTED_MEMORY 0x400000
#define WANTED_MATERIALS 150
#define WANTED_TEXTURES 30

static void* p_check_free_memory = (void*)0x449A24;


//____________________________________________________________
static int Free_Memory() {
    int left;
    __asm {
        push ebx
        push ecx
        push edx
        mov eax, dword ptr ds:[0x522D88]
        mov ecx, 0x410CFC
        call ecx
        mov left, eax
        pop edx
        pop ecx
        pop ebx
    }
    return left;
}


//____________________________________________________________
static void Let_Go(BYTE* space, int number) {
    __asm {
        pushad
        mov eax, space
        mov edx, number
        mov ebx, 1
        mov ecx, 0x449734
        call ecx
        popad
    }
}


//____________________________________________________________
static int Count_Free(const void* const* places, int count) {
    int left = 0;
    for (int i = 0; i < count; i++)
        left += !places[i];
    return left;
}


//____________________________________________________________
static bool Has_Room(const BYTE* space) {
    return Free_Memory() >= WANTED_MEMORY && Count_Free((const void* const*)(space + SPACE_MATERIALS), MATERIALS) >= WANTED_MATERIALS &&
        Count_Free((const void* const*)0x51FC28, TEXTURES) >= WANTED_TEXTURES;
}


//____________________________________________________________
static void __cdecl Make_Room(BYTE* space) {
    for (int number = 0; number < MODEL_NUMBERS && !Has_Room(space); number++) {
        const short* users = (const short*)(space + SPACE_MODEL_USERS + number * 14);
        bool is_loaded = false, is_used = false;
        for (int size = 0; size < 3; size++) {
            is_loaded |= users[size] != -1;
            is_used |= users[size] > 0;
        }
        if (is_loaded && !is_used)
            Let_Go(space, number);
    }
}


// EAX: the space data, EDX: the memory wanted. Then the game's own check, for when nothing could be let go.
//____________________________________________________________
static void __declspec(naked) before_load_hook(void) {
    __asm {
        pushad
        push eax
        call Make_Room
        add esp, 4
        popad
        jmp p_check_free_memory
    }
}


//__________________________
void Modifications_Models() {
#if EFFECTS_BUILD >= 37
    FuncReplace32(0x449CB8, 0xFFFFFD68, (DWORD)&before_load_hook);
#endif
}
