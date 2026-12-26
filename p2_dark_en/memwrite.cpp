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

#include <map>
#include <vector>

#include "errors.h"
#include "memwrite.h"

// Changes belong to a group. If one of them does not find what it expects, or the memory cannot be changed, all changes of
// the group are taken back: half of them would send the game into the middle of an instruction.
struct PATCH {
    DWORD address;
    std::vector<BYTE> before;
    DWORD protection;                   // of the memory before the change
    bool had_hook;                      // a call or jump of this DLL was there already,
    DWORD hook;                         // and this is what it had written
};
static std::vector<PATCH> patches;
static int patch_depth = 0;
static bool patch_failed = false;
static char patch_fault[200]{};
// Where this DLL has written a call or jump, and what it wrote. Only such a hook may be replaced by another.
static std::map<DWORD, DWORD> own_hooks;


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
    const DWORD length = (DWORD)patch.before.size();
    if (!memcmp((const void*)patch.address, patch.before.data(), length) && Protection_Of(patch.address) == patch.protection)
        return true;
    return Write_Bytes(patch.address, patch.before.data(), length, patch.protection) && Protection_Of(patch.address) == patch.protection;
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
    const auto own = own_hooks.find(address);
    patches.push_back({ address, std::vector<BYTE>((const BYTE*)address, (const BYTE*)address + length), Protection_Of(address), own != own_hooks.end(), own != own_hooks.end() ? own->second : 0 });
    if (!Write_Bytes(address, change_to, length, patches.back().protection)) {
        Debug_Info_Error("Patch: memory at %X cannot be changed, error %u, %s line %d", address, GetLastError(), file, line);
        return Fault(file, line, address, "memory which cannot be changed");
    }
    return true;
}


//____________________________________________________________
void Patch_Begin() {
    if (patch_depth++)
        return;
    patches.clear();
    patch_failed = false;
    patch_fault[0] = 0;
}


//____________________________________________________________
bool Patch_End() {
    if (--patch_depth)
        return !patch_failed;
    if (patch_failed) {
        int left = 0;
        for (size_t i = patches.size(); i-- > 0;) {
            left += !Take_Back(patches[i]);
            if (patches[i].had_hook)
                own_hooks[patches[i].address] = patches[i].hook;
            else
                own_hooks.erase(patches[i].address);
        }
        Debug_Info_Error("Patch: %s. %u of %u changes were taken back.", patch_fault, (unsigned)patches.size() - left, (unsigned)patches.size());
        if (left)
            Stop_Game(left);
    }
    patches.clear();
    return !patch_failed;
}


//____________________________________________________________
const char* Patch_Fault() {
    return patch_fault;
}


//____________________________________________________________
static void Write_Hook(const char* file, int line, DWORD address, DWORD expected, DWORD funcAddress) {
    const DWORD offset = funcAddress - (address + 4);
    if (Patch(file, line, address, &expected, &offset, 4))
        own_hooks[address] = offset;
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
    const auto own = own_hooks.find(address);
    const DWORD expected = own == own_hooks.end() ? original : own->second;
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
