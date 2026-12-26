/*
The MIT License (MIT)
Copyright © 2024 Matt Wells

Permission is hereby granted, free of charge, to any person obtaining a copy of this
software and associated documentation files (the “Software”), to deal in the
Software without restriction, including without limitation the rights to use, copy,
modify, merge, publish, distribute, sublicense, and/or sell copies of the Software,
and to permit persons to whom the Software is furnished to do so, subject to the
following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED “AS IS”, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A
PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF
CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE
OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
*/

#include "pch.h"

#include <cstdlib>

#include "errors.h"
#include "memwrite.h"

// Changes belong to a group. If one of them does not find what it expects, or the memory cannot be changed, all changes of
// the group are taken back: half of them would send the game into the middle of an instruction.
//
// A change is only made once everything needed to take it back is noted. The notes are kept in memory that is asked for before
// the change and never given back, so neither a change nor taking it back can end in an exception, which the game's own code
// around it could not handle. If there is no memory for a note, the group fails like for any other reason.
#ifndef PATCH_NOTES_STEP
#define PATCH_NOTES_STEP 1024
#endif
template <typename T> struct NOTES {
    T* items = nullptr;
    size_t count = 0, room = 0;
    bool Has_Room(size_t more) {
        if (room - count >= more)
            return true;
        const size_t new_room = count + more + PATCH_NOTES_STEP - 1;
        T* const larger = (T*)realloc(items, new_room * sizeof(T));
        if (!larger)
            return false;
        items = larger;
        room = new_room;
        return true;
    }
};
struct PATCH {
    DWORD address;
    DWORD length;
    size_t before;                      // where its old bytes are in old_bytes
    DWORD protection;                   // of the memory before the change
    bool had_hook;                      // a call or jump of this DLL was there already,
    DWORD hook;                         // and this is what it had written
};
struct HOOK {
    DWORD address;
    DWORD offset;
};
static NOTES<PATCH> patches;
static NOTES<BYTE> old_bytes;
static int patch_depth = 0;
static bool patch_failed = false;
static char patch_fault[200]{};
// Where this DLL has written a call or jump, and what it wrote. Only such a hook may be replaced by another.
static NOTES<HOOK> own_hooks;


//____________________________________________________________
static HOOK* Find_Hook(DWORD address) {
    for (size_t i = 0; i < own_hooks.count; i++)
        if (own_hooks.items[i].address == address)
            return &own_hooks.items[i];
    return nullptr;
}


//____________________________________________________________
static DWORD Protection_Of(DWORD address) {
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery((LPCVOID)address, &info, sizeof(info)))
        return 0;
    // Once such a page has been written to, Windows calls it writable.
    return info.Protect == PAGE_WRITECOPY ? PAGE_READWRITE : info.Protect == PAGE_EXECUTE_WRITECOPY ? PAGE_EXECUTE_READWRITE : info.Protect;
}


// True if the data is there, the memory is protected as it is given here, and the processor knows of it. When this is false
// the data may be there all the same.
//____________________________________________________________
static bool Write_Bytes(DWORD address, const void* data, DWORD length, DWORD protection) {
    DWORD last = 0;
    if (!VirtualProtect((LPVOID)address, length, PAGE_EXECUTE_READWRITE, &last))
        return false;
    memcpy((void*)address, data, length);
    const bool is_protected = VirtualProtect((LPVOID)address, length, protection, &last) != FALSE;
    const DWORD error = GetLastError();
    const bool is_known = FlushInstructionCache(GetCurrentProcess(), (LPCVOID)address, length) != FALSE;
    if (!is_protected)
        SetLastError(error);
    return is_protected && is_known && !memcmp((const void*)address, data, length);
}


//____________________________________________________________
static bool Take_Back(const PATCH& patch) {
    const BYTE* const before = old_bytes.items + patch.before;
    if (!memcmp((const void*)patch.address, before, patch.length) && Protection_Of(patch.address) == patch.protection)
        return true;
    return Write_Bytes(patch.address, before, patch.length, patch.protection) && Protection_Of(patch.address) == patch.protection;
}


// The code is neither the old nor the new one. Going on could do anything, also to a saved game.
//____________________________________________________________
static void Stop_Game(int left) {
    Debug_Info_Error("Patch: %d changes could not be taken back. The game cannot go on.", left);
    MessageBoxW(nullptr, L"The enhancement patch could not finish or undo a change to the running game, so the game has to close.\n\nYour saved games are not affected.",
        L"Privateer 2 Enhancement Patch", MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
    TerminateProcess(GetCurrentProcess(), 1);
}


//____________________________________________________________
static bool Is_Readable(DWORD address, DWORD length) {
    MEMORY_BASIC_INFORMATION info{};
    return VirtualQuery((LPCVOID)address, &info, sizeof(info)) && info.State == MEM_COMMIT && !(info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) &&
        address + length <= (DWORD)info.BaseAddress + info.RegionSize;
}


//____________________________________________________________
static bool Fault(const char* file, int line, DWORD address, const char* reason) {
    if (!patch_failed)
        sprintf_s(patch_fault, "%s at %X (%s, line %d)", reason, address, file, line);
    patch_failed = true;
    return false;
}


// Does nothing more once a change of the group has failed.
//____________________________________________________________
static bool Patch(const char* file, int line, DWORD address, const void* expected, const void* change_to, DWORD length) {

    // One on its own is a group too, so that it is taken back like the others.
    if (!patch_depth) {
        Patch_Begin();
        Patch(file, line, address, expected, change_to, length);
        return Patch_End();
    }
    if (patch_failed)
        return false;
    if (!Is_Readable(address, length)) {
        Debug_Info_Error("Patch: no memory at %X, %s line %d", address, file, line);
        return Fault(file, line, address, "no memory");
    }
    if (memcmp((const void*)address, expected, length)) {
        Error_RecordMemMisMatch(file, line, address, (const unsigned char*)expected, (const unsigned char*)address, length);
        return Fault(file, line, address, "other data than expected");
    }
    // Noted first: a write that fails half way has to be taken back as well.
    if (!patches.Has_Room(1) || !old_bytes.Has_Room(length) || !own_hooks.Has_Room(1)) {
        Debug_Info_Error("Patch: no room to note the change at %X, %s line %d", address, file, line);
        return Fault(file, line, address, "no room to note the change");
    }
    const HOOK* const own = Find_Hook(address);
    PATCH& patch = patches.items[patches.count++];
    patch = { address, length, old_bytes.count, Protection_Of(address), own != nullptr, own ? own->offset : 0 };
    memcpy(old_bytes.items + old_bytes.count, (const void*)address, length);
    old_bytes.count += length;
    if (!Write_Bytes(address, change_to, length, patch.protection)) {
        Debug_Info_Error("Patch: memory at %X cannot be changed, error %u, %s line %d", address, GetLastError(), file, line);
        return Fault(file, line, address, "memory which cannot be changed");
    }
    return true;
}


//____________________________________________________________
void Patch_Begin() {
    if (patch_depth++)
        return;
    patches.count = old_bytes.count = 0;
    patch_failed = false;
    patch_fault[0] = 0;
}


//____________________________________________________________
bool Patch_End() {
    if (--patch_depth)
        return !patch_failed;
    if (patch_failed) {
        int left = 0;
        for (size_t i = patches.count; i-- > 0;) {
            const PATCH& patch = patches.items[i];
            left += !Take_Back(patch);
            HOOK* const own = Find_Hook(patch.address);
            if (own && patch.had_hook)
                own->offset = patch.hook;
            else if (own)
                *own = own_hooks.items[--own_hooks.count];
        }
        Debug_Info_Error("Patch: %s. %u of %u changes were taken back.", patch_fault, (unsigned)patches.count - left, (unsigned)patches.count);
        if (left)
            Stop_Game(left);
    }
    patches.count = old_bytes.count = 0;
    return !patch_failed;
}


//____________________________________________________________
const char* Patch_Fault() {
    return patch_fault;
}


//____________________________________________________________
static void Write_Hook(const char* file, int line, DWORD address, DWORD expected, DWORD funcAddress) {
    const DWORD offset = funcAddress - (address + 4);
    if (!Patch(file, line, address, &expected, &offset, 4))
        return;
    // Patch has made sure that there is room for it.
    if (HOOK* const own = Find_Hook(address))
        own->offset = offset;
    else
        own_hooks.items[own_hooks.count++] = { address, offset };
}


// "expected" is what the four bytes are.
//______________________________________________________________________________________________
void FuncWrite32__(const char* file, int line, DWORD address, DWORD expected, DWORD funcAddress) {
    Write_Hook(file, line, address, expected, funcAddress);
}


// "expected" is where the call or jump goes, from the instruction after it.
//________________________________________________________________________________________________
void FuncReplace32__(const char* file, int line, DWORD address, DWORD expected, DWORD funcAddress) {
    Write_Hook(file, line, address, expected, funcAddress);
}


// For a call which another part of this DLL may have replaced already. Gives where it went, to go on to.
//________________________________________________________________________________________________
void* FuncChain32__(const char* file, int line, DWORD address, DWORD original, DWORD funcAddress) {
    const HOOK* const own = Find_Hook(address);
    const DWORD expected = own ? own->offset : original;
    Write_Hook(file, line, address, expected, funcAddress);
    return (void*)(address + 4 + expected);
}


//________________________________________________________________________________________
void MemWrite8__(const char* file, int line, DWORD address, BYTE expected, BYTE change_to) {
    Patch(file, line, address, &expected, &change_to, 1);
}


//_________________________________________________________________________________________
void MemWrite16__(const char* file, int line, DWORD address, WORD expected, WORD change_to) {
    Patch(file, line, address, &expected, &change_to, 2);
}


//___________________________________________________________________________________________
void MemWrite32__(const char* file, int line, DWORD address, DWORD expected, DWORD change_to) {
    Patch(file, line, address, &expected, &change_to, 4);
}


//_______________________________________________________________________________________________________________________________
void MemWriteString__(const char* file, int line, DWORD address, unsigned char* expected, unsigned char* change_to, DWORD length) {
    Patch(file, line, address, expected, change_to, length);
}


//_________________________________________________________________________________________________
void MemBlt8(BYTE* fromBuff, int subWidth, int subHeight, int fromWidth, BYTE* toBuff, int toWidth) {

    for (int h = 0; h < subHeight; h++) {
        memcpy(toBuff, fromBuff, subWidth);
        fromBuff += fromWidth;
        toBuff += toWidth;
    }
}


//_______________________________________________________________________________________________________
void MemBltMasked8(BYTE* fromBuff, int subWidth, int subHeight, int fromWidth, BYTE* toBuff, int toWidth) {

    for (int h = 0; h < subHeight; h++) {
        for (int w = 0; w < subWidth; w++) {
            if (fromBuff[w] != 0)
                toBuff[w] = fromBuff[w];
        }
        fromBuff += fromWidth;
        toBuff += toWidth;
    }
}


//_________________________________________________________________________________________________________________________________________________
void MemBlt8Stretch(BYTE* fromBuff, int subWidth, int subHeight, int fromWidth, BYTE* toBuff, int toWidth, int toHeight, bool ARatio, bool centred) {

    float toWidthAR = (float)toWidth, toHeightAR = (float)toHeight;

    if (ARatio) {
        float imageRO = (float)subWidth / subHeight;
        float winRO = (float)toWidth / toHeight;

        if (winRO > imageRO) {
            toWidthAR = toHeightAR / subHeight * subWidth;
            if (centred)
                toBuff += (toWidth - (int)toWidthAR) / 2;
        }
        else if (winRO < imageRO) {
            toHeightAR = toWidthAR / subWidth * subHeight;
            if (centred)
                toBuff += ((toHeight - (int)toHeightAR) / 2) * toWidth;
        }
    }

    float pWidth = subWidth / toWidthAR;
    float pHeight = subHeight / toHeightAR;

    float fx = 0, fy = 0;
    int fyMul = 0;

    for (int ty = 0; ty < (int)toHeightAR; ty++) {
        fx = 0;
        for (int tx = 0; tx < (int)toWidthAR; tx++) {//draw stretched line
            toBuff[tx] = fromBuff[fyMul + (int)fx];
            fx += pWidth;
            if (fx >= subWidth)
                fx = (float)subWidth - 1;
        }
        fy += pHeight;
        if ((int)fy >= subHeight)
            fy = (float)subHeight - 1;
        fyMul = (int)fy * fromWidth;
        toBuff += toWidth;
    }
}


//__________________________________________________________________________________
bool CompareCharArray_IgnoreCase(const char* msg1, const char* msg2, DWORD numChars) {
    if (msg1 == nullptr || msg2 == nullptr)
        return false;
    for (DWORD num = 0; num < numChars; num++) {
        if (msg1[num] == '\0' && msg2[num] != '\0')
            return false;
        if (msg2[num] == '\0' && msg1[num] != '\0')
            return false;
        if (tolower(msg1[num]) != tolower(msg2[num]))
            return false;
    }
    return true;
}
