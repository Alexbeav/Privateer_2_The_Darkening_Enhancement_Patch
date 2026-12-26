// A copy of every saved game.
//
// The game has ten places for saved games and writes over them. Here each game it saves is also copied to the folder "saves",
// where the launcher can put it back. The launcher uses the same folder, names and rules (Saves.cs).
//
// A copy is called 20261226-205331-0123456789abcdef.iff: when it was put aside (UTC), and the start of the SHA-256 of what is in
// it. "-keep" before the end marks one the player wants to stay. When the game itself was saved is the time of the file.
//
// Only a file with such a name AND with the content the name says is a copy made here, and only those are ever renamed or
// deleted. Everything else in the folder is the player's: other names, changed files, and copies of builds 52 and 53, whose
// names did not prove anything.
//
// Above SAVES_MAX the copy put aside longest ago goes. These never do: marked ones, games which are in one of the ten slots,
// and the latest of the others, which is the game that was last replaced in a slot. So there can be one more than SAVES_MAX.

#include "pch.h"

#include <algorithm>
#include <bcrypt.h>
#include <map>
#include <string>
#include <vector>

#include "configTools.h"
#include "errors.h"
#include "memwrite.h"
#include "Mod_Saves.h"

#pragma comment(lib, "bcrypt.lib")

typedef std::vector<BYTE> Bytes;

#define SAVE_SLOTS 10
#define SAVE_LARGEST 0x400000
#define ONE_SECOND 10000000ull

static void* p_save_game = (void*)0x459374;
static void* p_list_games = (void*)0x4591F8;

struct COPY {
    std::wstring name;
    ULONGLONG stamp;        // when it was put aside
    bool is_kept;
    Bytes data;
};


//____________________________________________________________
static bool Read_All(HANDLE file, Bytes& data, FILETIME* time) {
    LARGE_INTEGER size{};
    DWORD done = 0;
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 28 || size.QuadPart > SAVE_LARGEST)
        return false;
    data.resize((size_t)size.QuadPart);
    return ReadFile(file, data.data(), (DWORD)data.size(), &done, nullptr) && done == data.size() && (!time || GetFileTime(file, nullptr, nullptr, time));
}


// is_blocked is set if there is a file which cannot be opened now.
//____________________________________________________________
static bool Read_Save(const std::wstring& path, Bytes& data, FILETIME* time, bool* is_blocked = nullptr) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        if (is_blocked && GetLastError() != ERROR_FILE_NOT_FOUND && GetLastError() != ERROR_PATH_NOT_FOUND)
            *is_blocked = true;
        return false;
    }
    const bool is_read = Read_All(file, data, time);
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


// The first 16 digits of the SHA-256. Empty if Windows cannot work it out: then nothing is named or deleted.
//____________________________________________________________
static std::wstring Get_Mark(const Bytes& data) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    BYTE sum[32]{};
    bool is_done = false;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0) {
        if (BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0) {
            is_done = BCryptHashData(hash, (PUCHAR)data.data(), (ULONG)data.size(), 0) >= 0 && BCryptFinishHash(hash, sum, sizeof(sum), 0) >= 0;
            BCryptDestroyHash(hash);
        }
        BCryptCloseAlgorithmProvider(algorithm, 0);
    }
    std::wstring mark;
    for (int i = 0; is_done && i < 8; i++) {
        wchar_t digits[4];
        swprintf_s(digits, L"%02x", sum[i]);
        mark += digits;
    }
    return mark;
}


//____________________________________________________________
static std::wstring Make_Name(ULONGLONG stamp, const std::wstring& mark, const wchar_t* end) {
    const FILETIME time{ (DWORD)stamp, (DWORD)(stamp >> 32) };
    SYSTEMTIME t{};
    if (mark.empty() || !FileTimeToSystemTime(&time, &t))
        return L"";
    wchar_t name[64];
    swprintf_s(name, L"%04d%02d%02d-%02d%02d%02d-%s%s.iff", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, mark.c_str(), end);
    return name;
}


// True if the name is exactly as it is made here, small letters included. The launcher has the same test.
//____________________________________________________________
static bool Read_Name(const std::wstring& name, ULONGLONG& stamp, std::wstring& mark, bool& is_kept) {
    is_kept = name.size() == 41;
    if ((name.size() != 36 && !is_kept) || name[8] != L'-' || name[15] != L'-' || name.compare(32, std::wstring::npos, is_kept ? L"-keep.iff" : L".iff"))
        return false;
    int number[14];
    for (int i = 0, n = 0; i < 15; i++) {
        if (i == 8)
            continue;
        if (name[i] < L'0' || name[i] > L'9')
            return false;
        number[n++] = name[i] - L'0';
    }
    mark = name.substr(16, 16);
    if (mark.find_first_not_of(L"0123456789abcdef") != std::wstring::npos)
        return false;
    const auto two = [&number](int at) { return (WORD)(number[at] * 10 + number[at + 1]); };
    SYSTEMTIME t{};
    t.wYear = (WORD)(two(0) * 100 + two(2));
    t.wMonth = two(4);
    t.wDay = two(6);
    t.wHour = two(8);
    t.wMinute = two(10);
    t.wSecond = two(12);
    FILETIME time;
    if (t.wYear < 1980 || !SystemTimeToFileTime(&t, &time))
        return false;
    stamp = (ULONGLONG)time.dwHighDateTime << 32 | time.dwLowDateTime;
    return true;
}


// The copies made here, the oldest first.
//____________________________________________________________
static std::vector<COPY> Read_Copies(const std::wstring& saves) {
    std::vector<COPY> copies;
    WIN32_FIND_DATAW found;
    HANDLE search = FindFirstFileW((saves + L"\\*.iff").c_str(), &found);
    if (search == INVALID_HANDLE_VALUE)
        return copies;
    do {
        COPY copy;
        std::wstring mark;
        copy.name = found.cFileName;
        if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && Read_Name(copy.name, copy.stamp, mark, copy.is_kept) &&
            Read_Save(saves + L"\\" + copy.name, copy.data, nullptr) && Is_Save(copy.data) && Get_Mark(copy.data) == mark)
            copies.push_back(std::move(copy));
    } while (FindNextFileW(search, &found));
    FindClose(search);
    std::sort(copies.begin(), copies.end(), [](const COPY& a, const COPY& b) { return a.stamp != b.stamp ? a.stamp < b.stamp : a.name < b.name; });
    return copies;
}


// Later than every copy there is, also when the clock was put back.
//____________________________________________________________
static ULONGLONG Next_Stamp(const std::vector<COPY>& copies) {
    FILETIME time;
    GetSystemTimeAsFileTime(&time);
    ULONGLONG now = (ULONGLONG)time.dwHighDateTime << 32 | time.dwLowDateTime;
    now -= now % ONE_SECOND;
    for (const COPY& copy : copies)
        now = max(now, copy.stamp + ONE_SECOND);
    return now;
}


// Written under a name nobody else has, read again, and only then given its own. Never over another file.
//____________________________________________________________
static bool Write_Copy(const std::wstring& path, const Bytes& data, const FILETIME& time) {
    static LONG number = 0;
    std::wstring unfinished;
    HANDLE file = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 100 && file == INVALID_HANDLE_VALUE; i++) {
        LARGE_INTEGER count{};
        QueryPerformanceCounter(&count);
        wchar_t end[64];
        swprintf_s(end, L".%lx-%llx-%lx.tmp", GetCurrentProcessId(), count.QuadPart, InterlockedIncrement(&number));
        unfinished = path + end;
        file = CreateFileW(unfinished.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_EXISTS)
            return false;
    }
    if (file == INVALID_HANDLE_VALUE)
        return false;
    DWORD done = 0;
    const bool is_written = WriteFile(file, data.data(), (DWORD)data.size(), &done, nullptr) && done == data.size() && SetFileTime(file, nullptr, nullptr, &time) && FlushFileBuffers(file);
    DWORD error = GetLastError();
    CloseHandle(file);
    Bytes again;
    if (is_written && Read_Save(unfinished, again, nullptr) && again == data) {
        if (MoveFileW(unfinished.c_str(), path.c_str()))
            return true;
        error = GetLastError();
    }
    DeleteFileW(unfinished.c_str());
    SetLastError(error);
    return false;
}


// Only if it still holds what was read. Nobody can change it in between.
//____________________________________________________________
static bool Delete_Copy(const std::wstring& path, const Bytes& expected) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ | DELETE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    Bytes data;
    FILE_DISPOSITION_INFO gone{ TRUE };
    const bool is_deleted = Read_All(file, data, nullptr) && data == expected && SetFileInformationByHandle(file, FileDispositionInfo, &gone, sizeof(gone));
    CloseHandle(file);
    return is_deleted;
}


//____________________________________________________________
static bool Make_Folder(const std::wstring& saves) {
    if (CreateDirectoryW(saves.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS)
        return true;
    Debug_Info_Error("Saves: the folder for copies cannot be made: %S", saves.c_str());
    return false;
}


// Where the patch keeps a user's files apart, a slot that was never saved to is still in the game's folder.
//____________________________________________________________
static bool Read_Slot(const wchar_t* folder, int slot, Bytes& data, FILETIME& time, bool& is_blocked) {
    wchar_t name[16];
    swprintf_s(name, L"\\GAME%02d.IFF", slot);
    return (Read_Save(folder + std::wstring(name), data, &time, &is_blocked) || Read_Save(GetAppPath() + std::wstring(name), data, &time, &is_blocked)) && Is_Save(data);
}


//____________________________________________________________
static void Drop_Oldest(const std::wstring& saves, const std::vector<COPY>& copies, const std::vector<Bytes>& slots) {
    std::vector<const COPY*> free;
    for (const COPY& copy : copies)
        if (!copy.is_kept && std::find(slots.begin(), slots.end(), copy.data) == slots.end())
            free.push_back(&copy);
    size_t left = copies.size();
    for (size_t i = 0; i + 1 < free.size() && left > SAVES_MAX; i++)
        if (Delete_Copy(saves + L"\\" + free[i]->name, free[i]->data))
            left--;
}


//____________________________________________________________
void Saves_Keep_Copies(const wchar_t* folder, int replaced) {
    const std::wstring saves = std::wstring(folder) + L"\\saves";
    if (!Make_Folder(saves))
        return;

    std::vector<COPY> copies = Read_Copies(saves);
    std::vector<Bytes> slots;
    bool is_blocked = false;
    for (int slot = 0; slot < SAVE_SLOTS; slot++) {
        Bytes data;
        FILETIME time;
        if (!Read_Slot(folder, slot, data, time, is_blocked))
            continue;
        const auto copy = std::find_if(copies.begin(), copies.end(), [&data](const COPY& c) { return c.data == data; });
        const ULONGLONG stamp = Next_Stamp(copies);
        if (copy == copies.end()) {
            const std::wstring name = Make_Name(stamp, Get_Mark(data), L"");
            if (!name.empty() && Write_Copy(saves + L"\\" + name, data, time))
                copies.push_back({ name, stamp, false, data });
            else
                Debug_Info_Error("Saves: the game in slot %d could not be copied, error %d", slot + 1, GetLastError());
        }
        // It leaves its slot now, so of the games in no slot it is the latest.
        else if (slot == replaced && !copy->is_kept && std::any_of(copies.begin(), copies.end(), [&copy](const COPY& c) { return c.stamp > copy->stamp; })) {
            const std::wstring name = Make_Name(stamp, Get_Mark(data), L"");
            if (!name.empty() && MoveFileW((saves + L"\\" + copy->name).c_str(), (saves + L"\\" + name).c_str())) {
                copy->name = name;
                copy->stamp = stamp;
            }
            else
                Debug_Info_Error("Saves: the copy of the game in slot %d could not be renamed, error %d", slot + 1, GetLastError());
        }
        slots.push_back(std::move(data));
    }
    // Before the game saves nothing goes. And not if it is unknown what is in a slot.
    if (replaced >= 0 || is_blocked)
        return;
    std::sort(copies.begin(), copies.end(), [](const COPY& a, const COPY& b) { return a.stamp != b.stamp ? a.stamp < b.stamp : a.name < b.name; });
    Drop_Oldest(saves, copies, slots);
}


// In a recovery start the folder stays as it is. Only the game which the player saves over is copied, under a name that is not
// one of ours, so that nothing ever deletes it.
//____________________________________________________________
void Saves_Keep_Replaced(const wchar_t* folder, int slot) {
    const std::wstring saves = std::wstring(folder) + L"\\saves";
    Bytes data;
    FILETIME time;
    bool is_blocked = false;
    if (slot < 0 || slot >= SAVE_SLOTS || !Read_Slot(folder, slot, data, time, is_blocked) || !Make_Folder(saves))
        return;
    const std::wstring mark = Get_Mark(data);
    for (const wchar_t* end : { L"-recovery.iff", L"-keep.iff" }) {
        WIN32_FIND_DATAW found;
        HANDLE search = FindFirstFileW((saves + L"\\*-" + mark + end).c_str(), &found);
        if (search == INVALID_HANDLE_VALUE)
            continue;
        bool is_there = false;
        do {
            Bytes other;
            is_there = Read_Save(saves + L"\\" + found.cFileName, other, nullptr) && other == data;
        } while (!is_there && FindNextFileW(search, &found));
        FindClose(search);
        if (is_there)
            return;
    }
    const std::wstring name = Make_Name(Next_Stamp({}), mark, L"-recovery");
    if (name.empty() || !Write_Copy(saves + L"\\" + name, data, time))
        Debug_Info_Error("Saves: the game in slot %d could not be copied, error %d", slot + 1, GetLastError());
}


// Nothing that goes wrong here may keep the game from saving. replaced is the slot about to be saved to, or -1.
//____________________________________________________________
static void __cdecl Keep_Copies(int replaced) {
    if (!ConfigReadInt(L"MAIN", L"KEEP_SAVES", CONFIG_MAIN_KEEP_SAVES))
        return;
    try {
        const std::wstring data = GetAppDataPath();
        const std::wstring folder = data.empty() ? GetAppPath() : data;
        if (Is_Recovery_Start())
            Saves_Keep_Replaced(folder.c_str(), replaced);
        else
            Saves_Keep_Copies(folder.c_str(), replaced);
    }
    catch (const std::exception& error) {
        Debug_Info_Error("Saves: no copies made: %s", error.what());
    }
}


// The slot is in eax. Before saving as well: it may hold a game that came from somewhere else.
//____________________________________________________________
static void __declspec(naked) save_game_hook(void) {
    __asm {
        pushad
        push eax
        call Keep_Copies
        add esp, 4
        popad
        call p_save_game
        pushad
        push -1
        call Keep_Copies
        add esp, 4
        popad
        ret
    }
}


// The first list of saved games, before the main menu.
//____________________________________________________________
static void __declspec(naked) list_games_hook(void) {
    __asm {
        pushad
        push -1
        call Keep_Copies
        add esp, 4
        popad
        jmp p_list_games
    }
}


//__________________________
void Modifications_Saves() {
    FuncReplace32(0x435EAA, 0x234C6, (DWORD)&save_game_hook);
    FuncReplace32(0x421E4A, 0x373AA, (DWORD)&list_games_hook);
}
