// A copy of every saved game.
//
// The game has ten places for saved games and writes over them. Here each game it saves is also copied to the folder "saves",
// where the launcher can put it back. The launcher uses the same folder, names and limits (Saves.cs).
//
// A copy is named after the time the game was saved: 20261226-205331.iff, with -2 for a second one in the same second and with
// -keep at the end if the player wants it to stay. Of the others the oldest go first.

#include "pch.h"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "configTools.h"
#include "errors.h"
#include "memwrite.h"
#include "Mod_Saves.h"

typedef std::vector<BYTE> Bytes;

#define SAVE_SLOTS 10
#define SAVE_LARGEST 0x400000

static void* p_save_game = (void*)0x459374;
static void* p_list_games = (void*)0x4591F8;


//____________________________________________________________
static bool Read_Save(const std::wstring& path, Bytes& data, FILETIME* time) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    LARGE_INTEGER size{};
    DWORD done = 0;
    bool is_read = GetFileSizeEx(file, &size) && size.QuadPart >= 28 && size.QuadPart <= SAVE_LARGEST;
    if (is_read) {
        data.resize((size_t)size.QuadPart);
        is_read = ReadFile(file, data.data(), (DWORD)data.size(), &done, nullptr) && done == data.size() && (!time || GetFileTime(file, nullptr, nullptr, time));
    }
    CloseHandle(file);
    return is_read;
}


// Whole, and not one of the empty games that fill the slots at first.
//____________________________________________________________
static bool Is_Save(const Bytes& data) {
    if (data.size() < 28 || memcmp(&data[0], "FORM", 4) || memcmp(&data[8], "SAVENAME", 8))
        return false;
    const size_t inside = (size_t)data[4] << 24 | data[5] << 16 | data[6] << 8 | data[7];
    return inside + 8 == data.size() && _strnicmp((const char*)&data[20], "EMPTY", 6);
}


//____________________________________________________________
static bool Is_Copy_Name(const std::wstring& name) {
    if (name.size() < 19 || name[8] != L'-' || _wcsicmp(name.c_str() + name.size() - 4, L".iff"))
        return false;
    for (size_t i = 0; i < 15; i++)
        if (i != 8 && !iswdigit(name[i]))
            return false;
    return true;
}


//____________________________________________________________
static bool Is_Kept(const std::wstring& name) {
    return name.size() > 9 && !_wcsicmp(name.c_str() + name.size() - 9, L"-keep.iff");
}


//____________________________________________________________
static bool Write_Copy(const std::wstring& folder, const Bytes& data, const FILETIME& time) {
    const std::wstring unfinished = folder + L"\\new.tmp";
    HANDLE file = CreateFileW(unfinished.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    DWORD done = 0;
    const bool is_written = WriteFile(file, data.data(), (DWORD)data.size(), &done, nullptr) && done == data.size() && SetFileTime(file, nullptr, nullptr, &time) && FlushFileBuffers(file);
    CloseHandle(file);

    FILETIME local;
    SYSTEMTIME t{};
    if (is_written && FileTimeToLocalFileTime(&time, &local) && FileTimeToSystemTime(&local, &t))
        for (int number = 1; number < 100; number++) {
            wchar_t name[48];
            swprintf_s(name, number == 1 ? L"\\%04d%02d%02d-%02d%02d%02d.iff" : L"\\%04d%02d%02d-%02d%02d%02d-%d.iff", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, number);
            if (MoveFileW(unfinished.c_str(), (folder + name).c_str()))
                return true;
            if (GetLastError() != ERROR_ALREADY_EXISTS && GetLastError() != ERROR_FILE_EXISTS)
                break;
        }
    DeleteFileW(unfinished.c_str());
    return false;
}


//____________________________________________________________
void Saves_Keep_Copies(const wchar_t* folder) {
    const std::wstring saves = std::wstring(folder) + L"\\saves";
    if (!CreateDirectoryW(saves.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
        Debug_Info_Error("Saves: the folder for copies cannot be made: %S", saves.c_str());
        return;
    }

    std::vector<std::wstring> names;
    std::vector<Bytes> copies;
    WIN32_FIND_DATAW found;
    HANDLE search = FindFirstFileW((saves + L"\\*.iff").c_str(), &found);
    if (search != INVALID_HANDLE_VALUE) {
        do {
            if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && Is_Copy_Name(found.cFileName))
                names.push_back(found.cFileName);
        } while (FindNextFileW(search, &found));
        FindClose(search);
    }
    for (const std::wstring& name : names) {
        Bytes data;
        if (Read_Save(saves + L"\\" + name, data, nullptr))
            copies.push_back(std::move(data));
    }

    bool is_new = false;
    for (int slot = 0; slot < SAVE_SLOTS; slot++) {
        wchar_t name[16];
        swprintf_s(name, L"\\GAME%02d.IFF", slot);
        Bytes data;
        FILETIME time;
        // Where the patch keeps a user's files apart, a slot that was never saved to is still in the game's folder.
        if (!Read_Save(folder + std::wstring(name), data, &time) && !Read_Save(GetAppPath() + std::wstring(name), data, &time))
            continue;
        if (!Is_Save(data) || std::find(copies.begin(), copies.end(), data) != copies.end())
            continue;
        if (Write_Copy(saves, data, time)) {
            is_new = true;
            copies.push_back(std::move(data));
        }
        else
            Debug_Info_Error("Saves: the game in slot %d could not be copied, error %d", slot + 1, GetLastError());
    }
    if (!is_new)
        return;

    names.clear();
    search = FindFirstFileW((saves + L"\\*.iff").c_str(), &found);
    if (search == INVALID_HANDLE_VALUE)
        return;
    do {
        if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && Is_Copy_Name(found.cFileName))
            names.push_back(found.cFileName);
    } while (FindNextFileW(search, &found));
    FindClose(search);
    std::sort(names.begin(), names.end(), [](const std::wstring& a, const std::wstring& b) { return a.compare(0, 15, b, 0, 15) < 0; });
    size_t left = names.size();
    for (size_t i = 0; i < names.size() && left > SAVES_MAX; i++)
        if (!Is_Kept(names[i]) && DeleteFileW((saves + L"\\" + names[i]).c_str()))
            left--;
}


// Nothing that goes wrong here may keep the game from saving.
//____________________________________________________________
static void __cdecl Keep_Copies() {
    if (!ConfigReadInt(L"MAIN", L"KEEP_SAVES", CONFIG_MAIN_KEEP_SAVES))
        return;
    try {
        const std::wstring data = GetAppDataPath();
        Saves_Keep_Copies(data.empty() ? GetAppPath() : data.c_str());
    }
    catch (const std::exception& error) {
        Debug_Info_Error("Saves: no copies made: %s", error.what());
    }
}


// Before saving as well: the slot may hold a game that came from somewhere else.
//____________________________________________________________
static void __declspec(naked) save_game_hook(void) {
    __asm {
        pushad
        call Keep_Copies
        popad
        call p_save_game
        pushad
        call Keep_Copies
        popad
        ret
    }
}


// The first list of saved games, before the main menu.
//____________________________________________________________
static void __declspec(naked) list_games_hook(void) {
    __asm {
        pushad
        call Keep_Copies
        popad
        jmp p_list_games
    }
}


//__________________________
void Modifications_Saves() {
    FuncReplace32(0x435EAA, 0x234C6, (DWORD)&save_game_hook);
    FuncReplace32(0x421E4A, 0x373AA, (DWORD)&list_games_hook);
}
