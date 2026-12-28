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
//
// Nothing at all goes while it is not certain what is in every slot. A slot is certain if it is the empty game that comes with
// Privateer 2, to the byte, or if it is a complete saved game. Anything else, no file as well, may be a lost game whose only good
// copy is the oldest one here. As soon as that is seen, what is in the slot is kept as "...-damaged.iff", and until the player
// deletes that file nothing goes, whatever comes into the slot meanwhile. If there is nothing to keep, because the slot has no
// file, no bytes or cannot be read, a note with such a name takes its place. If the folder cannot be written to, the note goes beside the slots, as
// p2_dark_en_protect_1.txt, and is moved when that is possible. If that fails too, nothing goes until the game is closed, the
// player is told, and the note is tried again every few seconds. The launcher deletes and moves nothing while the game runs, as
// it cannot know of such a slot. Another file with the name of a note is the player's: only the exact text of a note is one.
//
// A small file, slot-1-has-its-own-file.txt, says of each slot that it was used, and what was in it when it was last seen. If
// another game is there the next time and the one from before was not put aside, it was not the game that replaced it. Its copy
// gets a new time then, as if it had been saved over. Without that it could be the oldest one, and go.
//
// The launcher and the patch take turns, see TURN: a slot is not read or saved to while the launcher puts a game into one.
//
// The folder can become large while nothing goes. So only the names of the copies are kept in memory. What is in them is read
// piece by piece when it matters: to find the copy of a slot, and before anything is deleted.

#include "pch.h"

#include <algorithm>
#include <bcrypt.h>
#include <map>
#include <string>
#include <vector>

#include "configTools.h"
#include "dark.h"
#include "errors.h"
#include "memwrite.h"
#include "Mod_Saves.h"

#pragma comment(lib, "bcrypt.lib")

typedef std::vector<BYTE> Bytes;

#define SAVE_SLOTS 10
#define SAVE_LARGEST 0x400000
#define ONE_SECOND 10000000ull
#define DAMAGED L"-damaged.iff"

static void* p_save_game = (void*)0x459374;
static void* p_list_games = (void*)0x4591F8;

#define PIECE 0x4000

struct COPY {
    std::wstring name, mark;
    ULONGLONG stamp;        // when it was put aside
    bool is_kept;
};

// What is in a file: its length and SHA-256.
struct CONTENT {
    ULONGLONG size;
    BYTE sum[32];
    bool operator==(const CONTENT& other) const { return size == other.size && !memcmp(sum, other.sum, sizeof(sum)); }
};

// Closed on every way out, also when there is no memory for something: a slot that stays open cannot be saved to.
struct OPEN_FILE {
    const HANDLE handle;
    explicit OPEN_FILE(HANDLE file) : handle(file) {}
    ~OPEN_FILE() {
        const DWORD error = GetLastError();
        if (handle != INVALID_HANDLE_VALUE)
            CloseHandle(handle);
        SetLastError(error);
    }
    OPEN_FILE(const OPEN_FILE&) = delete;
    OPEN_FILE& operator=(const OPEN_FILE&) = delete;
};

struct OPEN_SEARCH {
    const HANDLE handle;
    explicit OPEN_SEARCH(HANDLE search) : handle(search) {}
    ~OPEN_SEARCH() {
        const DWORD error = GetLastError();
        if (handle != INVALID_HANDLE_VALUE)
            FindClose(handle);
        SetLastError(error);
    }
    OPEN_SEARCH(const OPEN_SEARCH&) = delete;
    OPEN_SEARCH& operator=(const OPEN_SEARCH&) = delete;
};

// SHA-256, a piece at a time.
class SUM {
public:
    SUM() {
        if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
            algorithm = nullptr;
        is_good = algorithm && BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0;
    }
    ~SUM() {
        if (hash)
            BCryptDestroyHash(hash);
        if (algorithm)
            BCryptCloseAlgorithmProvider(algorithm, 0);
    }
    void Add(const BYTE* data, size_t size) { is_good = is_good && BCryptHashData(hash, (PUCHAR)data, (ULONG)size, 0) >= 0; }
    bool Get(BYTE* sum) { return is_good && BCryptFinishHash(hash, sum, 32, 0) >= 0; }
    SUM(const SUM&) = delete;
    SUM& operator=(const SUM&) = delete;
private:
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool is_good;
};

// The launcher has the same, see Turn in Saves.cs. It has its turn while it puts a game into a slot and while it cleans up. The game
// waits for the end of that before it reads or saves one, but never for long: if a program hangs, the player can still play. When a
// program ends Windows takes it back.
#define TURN_WAIT 10000     // ms
class TURN {
public:
    TURN() : mutex(CreateMutexW(nullptr, FALSE, L"Local\\Privateer 2 saved games")) {
        const DWORD result = mutex ? WaitForSingleObject(mutex, TURN_WAIT) : WAIT_FAILED;
        is_mine = result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
        if (!is_mine)
            Debug_Info_Error("Saves: the launcher is busy with the saved games, went on without waiting any longer");
    }
    ~TURN() {
        if (is_mine)
            ReleaseMutex(mutex);
        if (mutex)
            CloseHandle(mutex);
    }
    TURN(const TURN&) = delete;
    TURN& operator=(const TURN&) = delete;
private:
    const HANDLE mutex;
    bool is_mine;
};

// Slots that were or are about to be saved over without a note of what was in them. Remembered until there is one.
static bool is_note_owed[SAVE_SLOTS];
#define NOTE_AGAIN 5000     // ms
// The game saves on its own thread, and a note is tried again on another one.
static SRWLOCK notes_lock = SRWLOCK_INIT;
static bool is_warning_due = false;
enum class NOTE { none, ours, unsure, foreign };


// The empty game in the slots of a new installation.
static const BYTE empty_game[26]{ 'F', 'O', 'R', 'M', 0, 0, 0, 18, 'S', 'A', 'V', 'E', 'N', 'A', 'M', 'E', 0, 0, 0, 6, 'E', 'M', 'P', 'T', 'Y', 0 };

// What the game writes after the name, in this order, and where it reads it to.
static const struct { DWORD name, address, size; } *const p_blocks = (decltype(p_blocks))0x4CD8E0;
#define SAVE_BLOCKS 23
#define SAVE_LONGEST_NAME 30

enum class FOUND { nothing, a_file, unknown };
// damaged: it was read, and is no complete game. unreadable: nobody knows what is in it now.
enum class SLOT { missing, empty, game, damaged, unreadable };

// What the mark of a slot says. last: what was in the slot, as in the launcher: SHA-256, a colon and the length. Empty if it is a mark of build 58.
struct SEEN {
    FOUND result = FOUND::unknown;
    std::string last;
    Bytes text;
};


//____________________________________________________________
static bool Read_All(HANDLE file, Bytes& data, FILETIME* time) {
    LARGE_INTEGER size{};
    DWORD done = 0;
    if (!GetFileSizeEx(file, &size) || size.QuadPart > SAVE_LARGEST)
        return false;
    data.resize((size_t)size.QuadPart);
    return (data.empty() || (ReadFile(file, data.data(), (DWORD)data.size(), &done, nullptr) && done == data.size())) && (!time || GetFileTime(file, nullptr, nullptr, time));
}


// "nothing" only if there really is no file. One that cannot be opened or read is "unknown".
//____________________________________________________________
static FOUND Read_File(const std::wstring& path, Bytes& data, FILETIME* time) {
    data.clear();
    const OPEN_FILE file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    if (file.handle == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND ? FOUND::nothing : FOUND::unknown;
    const bool is_read = Read_All(file.handle, data, time);
    if (!is_read)
        data.clear();
    return is_read ? FOUND::a_file : FOUND::unknown;
}


//____________________________________________________________
static bool Is_Empty_Game(const Bytes& data) {
    return data.size() == sizeof(empty_game) && !memcmp(data.data(), empty_game, sizeof(empty_game));
}


//____________________________________________________________
static size_t Big(const Bytes& data, size_t at) {
    return (size_t)data[at] << 24 | data[at + 1] << 16 | data[at + 2] << 8 | data[at + 3];
}


// As long as it says, with a name. Worth a copy, but parts of it can still be missing.
//____________________________________________________________
static bool Is_Save(const Bytes& data) {
    return data.size() >= 28 && !memcmp(&data[0], "FORM", 4) && !memcmp(&data[8], "SAVENAME", 8) && Big(data, 4) + 8 == data.size();
}


// Every part is there, in its place and of its size, and nothing after them. FindFault in Saves.cs is the same.
//____________________________________________________________
static bool Is_Complete(const Bytes& data) {
    if (!Is_Save(data))
        return false;
    const size_t length = Big(data, 16);
    size_t at = 20 + length + (length & 1);
    if (length < 1 || length > SAVE_LONGEST_NAME || at > data.size() || !memchr(&data[20], 0, length))
        return false;
    for (int i = 0; i < SAVE_BLOCKS; i++) {
        if (at + 8 > data.size() || memcmp(&data[at], &p_blocks[i].name, 4) || Big(data, at + 4) != p_blocks[i].size || at + 8 + p_blocks[i].size > data.size())
            return false;
        at += 8 + p_blocks[i].size;
    }
    return at == data.size();
}


// The first 16 digits of the SHA-256.
//____________________________________________________________
static std::wstring Get_Mark(const CONTENT& content) {
    std::wstring mark;
    for (int i = 0; i < 8; i++) {
        wchar_t digits[4];
        swprintf_s(digits, L"%02x", content.sum[i]);
        mark += digits;
    }
    return mark;
}


// False if Windows cannot work it out: then nothing is named or deleted.
//____________________________________________________________
static bool Get_Content(const Bytes& data, CONTENT& content) {
    SUM sum;
    content.size = data.size();
    sum.Add(data.data(), data.size());
    return sum.Get(content.sum);
}


//____________________________________________________________
static std::wstring Get_Mark(const Bytes& data) {
    CONTENT content;
    return Get_Content(data, content) ? Get_Mark(content) : L"";
}


// The same from an open file, without having all of it in memory. start gets its first 28 bytes.
//____________________________________________________________
static bool Get_Content(HANDLE file, CONTENT& content, BYTE* start = nullptr) {
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart > SAVE_LARGEST)
        return false;
    SUM sum;
    BYTE piece[PIECE];
    for (LONGLONG at = 0; at < size.QuadPart;) {
        DWORD done = 0;
        if (!ReadFile(file, piece, (DWORD)min((LONGLONG)PIECE, size.QuadPart - at), &done, nullptr) || !done)
            return false;
        if (start && !at)
            memcpy(start, piece, min(done, 28u));
        sum.Add(piece, done);
        at += done;
    }
    content.size = size.QuadPart;
    return sum.Get(content.sum);
}


// "nothing" if it is no copy made here: gone, no saved game, or not what its name says.
//____________________________________________________________
static FOUND Check_Copy(const std::wstring& saves, const COPY& copy, CONTENT& content) {
    BYTE start[28]{};
    const OPEN_FILE file(CreateFileW((saves + L"\\" + copy.name).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    if (file.handle == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_FILE_NOT_FOUND ? FOUND::nothing : FOUND::unknown;
    if (!Get_Content(file.handle, content, start))
        return FOUND::unknown;
    const ULONGLONG length = (ULONGLONG)start[4] << 24 | start[5] << 16 | start[6] << 8 | start[7];
    const bool is_save = content.size >= 28 && !memcmp(start, "FORM", 4) && !memcmp(start + 8, "SAVENAME", 8) && length + 8 == content.size;
    return is_save && Get_Mark(content) == copy.mark ? FOUND::a_file : FOUND::nothing;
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


// True for a name as it is made here, with this end instead of ".iff". Any other name, also one that only has something before it, is a
// file of the player's. IsProtection in Saves.cs is the same for "-damaged.iff".
//____________________________________________________________
static bool Is_Named(const std::wstring& name, const wchar_t* end) {
    const size_t start = name.size() - min(name.size(), wcslen(end));
    ULONGLONG stamp;
    std::wstring mark;
    bool is_kept;
    return !_wcsicmp(name.c_str() + start, end) && Read_Name(name.substr(0, start) + L".iff", stamp, mark, is_kept) && !is_kept;
}


// The files with a name of ours, the oldest first. What is in them was not looked at yet. is_unsure is set if there may be more,
// or if a damaged game or a note about one waits for the player.
//____________________________________________________________
static std::vector<COPY> Read_Copies(const std::wstring& saves, bool& is_unsure) {
    std::vector<COPY> copies;
    WIN32_FIND_DATAW found;
    const OPEN_SEARCH search(FindFirstFileW((saves + L"\\*.iff").c_str(), &found));
    if (search.handle == INVALID_HANDLE_VALUE) {
        is_unsure |= GetLastError() != ERROR_FILE_NOT_FOUND;
        return copies;
    }
    do {
        COPY copy;
        copy.name = found.cFileName;
        if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            continue;
        if (Is_Named(copy.name, DAMAGED))
            is_unsure = true;
        else if (Read_Name(copy.name, copy.stamp, copy.mark, copy.is_kept))
            copies.push_back(std::move(copy));
    } while (FindNextFileW(search.handle, &found));
    is_unsure |= GetLastError() != ERROR_NO_MORE_FILES;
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


// Written under a name nobody else has, read again, and only then given its own. Never over another file, except where the caller has
// looked at that one: the old one is there until the new one is.
//____________________________________________________________
static bool Delete_Copy(const std::wstring& path, const CONTENT& expected);

static bool Write_Copy(const std::wstring& path, const Bytes& data, const FILETIME& time, const CONTENT* previous = nullptr) {
    static LONG number = 0;
    std::wstring unfinished;
    DWORD error = 0;
    bool is_written = false;
    for (int i = 0; i < 100 && unfinished.empty(); i++) {
        LARGE_INTEGER count{};
        QueryPerformanceCounter(&count);
        wchar_t end[64];
        swprintf_s(end, L".%lx-%llx-%lx.tmp", GetCurrentProcessId(), count.QuadPart, InterlockedIncrement(&number));
        std::wstring name = path + end;
        const OPEN_FILE file(CreateFileW(name.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr));
        if (file.handle == INVALID_HANDLE_VALUE) {
            if (GetLastError() != ERROR_FILE_EXISTS)
                return false;
            continue;
        }
        unfinished = std::move(name);
        DWORD done = 0;
        is_written = WriteFile(file.handle, data.data(), (DWORD)data.size(), &done, nullptr) && done == data.size() && SetFileTime(file.handle, nullptr, nullptr, &time) && FlushFileBuffers(file.handle);
        error = GetLastError();
    }
    if (unfinished.empty())
        return false;
    if (is_written) {
        CONTENT wanted, there;
        {
            const OPEN_FILE file(CreateFileW(unfinished.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
            is_written = file.handle != INVALID_HANDLE_VALUE && Get_Content(data, wanted) && Get_Content(file.handle, there) && there == wanted;
        }
        if (is_written && previous) {
            // Only marker updates replace a name. Keep the actual displaced file
            // unless the handle we delete still has the bytes seen in the scan.
            const std::wstring aside = unfinished + L".previous";
            if (ReplaceFileW(path.c_str(), unfinished.c_str(), aside.c_str(), 0, nullptr, nullptr))
                return Delete_Copy(aside, *previous);
        }
        else if (is_written && MoveFileW(unfinished.c_str(), path.c_str()))
            return true;
        error = GetLastError();
    }
    DeleteFileW(unfinished.c_str());
    SetLastError(error);
    return false;
}


// The file is held from the comparison to the end, so both of these only ever reach the one that was read before. False, and
// the file stays as and where it is, if it is another one by now.
//____________________________________________________________
static HANDLE Open_To_Change(const std::wstring& path) {
    return CreateFileW(path.c_str(), GENERIC_READ | DELETE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
}


//____________________________________________________________
static bool Is_Still(HANDLE file, const CONTENT& expected) {
    CONTENT content;
    if (file == INVALID_HANDLE_VALUE)
        return false;
    if (Get_Content(file, content) && content == expected)
        return true;
    SetLastError(ERROR_FILE_INVALID);
    return false;
}


//____________________________________________________________
static bool Delete_Copy(const std::wstring& path, const CONTENT& expected) {
    const OPEN_FILE file(Open_To_Change(path));
    FILE_DISPOSITION_INFO gone{ TRUE };
    return Is_Still(file.handle, expected) && SetFileInformationByHandle(file.handle, FileDispositionInfo, &gone, sizeof(gone));
}


// Never over another file.
//____________________________________________________________
static bool Rename_Copy(const std::wstring& path, const std::wstring& new_path, const CONTENT& expected) {
    Bytes memory(sizeof(FILE_RENAME_INFO) + new_path.size() * sizeof(wchar_t));
    FILE_RENAME_INFO* const info = (FILE_RENAME_INFO*)memory.data();
    info->FileNameLength = (DWORD)(new_path.size() * sizeof(wchar_t));
    memcpy(info->FileName, new_path.c_str(), info->FileNameLength);
    const OPEN_FILE file(Open_To_Change(path));
    return Is_Still(file.handle, expected) && SetFileInformationByHandle(file.handle, FileRenameInfo, info, (DWORD)memory.size());
}


//____________________________________________________________
static bool Make_Folder(const std::wstring& saves) {
    if (CreateDirectoryW(saves.c_str(), nullptr))
        return true;
    // A file with that name exists already too.
    const DWORD error = GetLastError(), found = GetFileAttributesW(saves.c_str());
    if (error == ERROR_ALREADY_EXISTS && found != INVALID_FILE_ATTRIBUTES && (found & FILE_ATTRIBUTE_DIRECTORY))
        return true;
    Debug_Info_Error("Saves: the folder for copies cannot be made: %S", saves.c_str());
    return false;
}


// Where the patch keeps a user's files apart, a slot that was never saved to is still in the game's folder. Only then: if the
// user's own file is there and cannot be read, the other one says nothing about it.
//____________________________________________________________
static SLOT Read_Slot(const wchar_t* folder, int slot, Bytes& data, FILETIME& time, bool& is_own) {
    wchar_t name[16];
    swprintf_s(name, L"\\GAME%02d.IFF", slot);
    FOUND result = Read_File(folder + std::wstring(name), data, &time);
    is_own = result != FOUND::nothing;
    if (!is_own)
        result = Read_File(GetAppPath() + std::wstring(name), data, &time);
    if (result == FOUND::nothing)
        return SLOT::missing;
    if (result == FOUND::unknown)
        return SLOT::unreadable;
    return Is_Empty_Game(data) ? SLOT::empty : Is_Complete(data) ? SLOT::game : SLOT::damaged;
}


//____________________________________________________________
static bool Is_Folder_Apart(const wchar_t* folder) {
    return _wcsicmp(folder, GetAppPath()) != 0;
}


//____________________________________________________________
static std::wstring Get_Mark_Path(const std::wstring& folder, int slot) {
    return folder + L"\\saves\\slot-" + std::to_wstring(slot + 1) + L"-has-its-own-file.txt";
}


#define LAST_SEEN "Last seen in it: "

// The launcher makes the same text, see Saves.cs.
//____________________________________________________________
static std::string Make_Mark(int slot, const std::string& last) {
    return "Privateer 2: slot " + std::to_string(slot + 1) + " has a file of its own in the folder above this one.\r\nIf that file is missing, no backup is cleaned up while this one is here. Delete this one if the slot needs no file of its own any more.\r\n" +
        (last.empty() ? std::string() : LAST_SEEN + last + "\r\n");
}


// Where a user's files are kept apart, a slot whose own file is lost looks like one that was never saved to: the game's folder still
// has the file it came with. And in either case a game can leave its slot without having been saved over. So for each slot with a file
// of its own there is a mark among the copies.
//____________________________________________________________
static SEEN Read_Seen(const std::wstring& folder, int slot) {
    SEEN seen;
    seen.result = Read_File(Get_Mark_Path(folder, slot), seen.text, nullptr);
    const std::string text(seen.text.begin(), seen.text.end());
    const size_t at = text.rfind(LAST_SEEN), end = text.size() - min(text.size(), 2u);
    if (at != std::string::npos && !text.compare(end, 2, "\r\n")) {
        seen.last = text.substr(at + strlen(LAST_SEEN), end - at - strlen(LAST_SEEN));
        if (seen.last.size() < 66 || seen.last[64] != ':' || seen.last.find_first_not_of("0123456789abcdef") != 64 || seen.last.find_first_not_of("0123456789", 65) != std::string::npos || text != Make_Mark(slot, seen.last))
            seen.last.clear();
    }
    return seen;
}


//____________________________________________________________
static bool Write_Seen(const std::wstring& folder, int slot, const SEEN& seen, const std::string& last) {
    const std::string text = Make_Mark(slot, last);
    FILETIME time;
    GetSystemTimeAsFileTime(&time);
    // Empty last denotes the complete build 58 format. A prefix is never enough.
    CONTENT previous{};
    if (seen.result == FOUND::unknown || (seen.result == FOUND::a_file &&
        (std::string(seen.text.begin(), seen.text.end()) != Make_Mark(slot, seen.last) || !Get_Content(seen.text, previous)))) {
        SetLastError(ERROR_FILE_EXISTS);
        return false;
    }
    if (Write_Copy(Get_Mark_Path(folder, slot), Bytes(text.begin(), text.end()), time, seen.result == FOUND::a_file ? &previous : nullptr))
        return true;
    // A concurrent first view in the launcher may already have created this exact marker.
    return seen.result == FOUND::nothing && Read_Seen(folder, slot).last == last;
}


//____________________________________________________________
static std::string Get_Id(const CONTENT& content) {
    char digits[4];
    std::string id;
    for (const BYTE one : content.sum) {
        sprintf_s(digits, "%02x", one);
        id += digits;
    }
    return id + ":" + std::to_string(content.size);
}


// True if a file with this end of its name holds just this. Then it is not needed again. Only a name as it is made here counts: another
// one is no protection, as nothing looks for it.
//____________________________________________________________
static bool Is_Kept_As(const std::wstring& saves, const CONTENT& content, const wchar_t* end) {
    WIN32_FIND_DATAW found;
    const OPEN_SEARCH search(FindFirstFileW((saves + L"\\*-" + Get_Mark(content) + end).c_str(), &found));
    if (search.handle == INVALID_HANDLE_VALUE)
        return false;
    do {
        if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !Is_Named(found.cFileName, end))
            continue;
        CONTENT other;
        const OPEN_FILE file(CreateFileW((saves + L"\\" + found.cFileName).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
        if (file.handle != INVALID_HANDLE_VALUE && Get_Content(file.handle, other) && other == content)
            return true;
    } while (FindNextFileW(search.handle, &found));
    return false;
}


//____________________________________________________________
static bool Keep_As_Damaged(const std::wstring& saves, const Bytes& data, const FILETIME& time) {
    CONTENT content;
    if (!Get_Content(data, content))
        return false;
    return Is_Kept_As(saves, content, DAMAGED) || Write_Copy(saves + L"\\" + Make_Name(Next_Stamp({}), Get_Mark(content), L"-damaged"), data, time);
}


//____________________________________________________________
static std::wstring Get_Save_Folder() {
    const std::wstring data = GetAppDataPath();
    return data.empty() ? GetAppPath() : data;
}


//____________________________________________________________
static std::wstring Get_Note_Path(const std::wstring& folder, int slot) {
    return folder + L"\\p2_dark_en_protect_" + std::to_wstring(slot + 1) + L".txt";
}


// The launcher has the same text, see Saves.cs.
//____________________________________________________________
static Bytes Make_Note(int slot, bool is_old = false) {
    const std::string text = "Privateer 2 backup protection\r\nSlot " + std::to_string(slot + 1) + (is_old ? " was saved over while it could not be read or copied." : " was missing or damaged, was changed by something else, or could not be read or copied.") + "\r\nThe oldest backup may be its only good one, so no backup is cleaned up while this file is here.\r\n";
    return Bytes(text.begin(), text.end());
}


// What there is beside the slots under the name of a note. "ours" only if it is the note of this slot, to the byte, also that of builds
// 55 to 58. "unsure" if it
// cannot be read or begins like one: it stays where it is, and so do all copies. Anything else is a file of the player's.
//____________________________________________________________
static NOTE Look_At_Note(const std::wstring& path, int slot, Bytes& data, CONTENT& content) {
    const FOUND result = Read_File(path, data, nullptr);
    if (result != FOUND::a_file)
        return result == FOUND::nothing ? NOTE::none : NOTE::unsure;
    const Bytes note = Make_Note(slot);
    if (data == note || data == Make_Note(slot, true))
        return Get_Content(data, content) ? NOTE::ours : NOTE::unsure;
    const size_t line = std::find(note.begin(), note.end(), '\r') - note.begin();
    return std::equal(data.begin(), data.begin() + min(data.size(), line), note.begin()) ? NOTE::unsure : NOTE::foreign;
}


// Says that a slot was saved over and that its last good copy may be the oldest one. It does not depend on what was in the slot.
// True if it is on the disk, in one place or the other. The one beside the slots goes only if it is still what was read.
//____________________________________________________________
static bool Write_Note(const std::wstring& folder, int slot) {
    const std::wstring beside = Get_Note_Path(folder, slot);
    CONTENT content;
    Bytes data;
    const NOTE there = Look_At_Note(beside, slot, data, content);
    if (there != NOTE::ours)
        data = Make_Note(slot);
    FILETIME time;
    GetSystemTimeAsFileTime(&time);
    if (Keep_As_Damaged(folder + L"\\saves", data, time)) {
        if (there == NOTE::ours && !Delete_Copy(beside, content))
            Debug_Info_Error("Saves: the note beside the slots stays, error %d", GetLastError());
        return true;
    }
    const DWORD error = GetLastError();
    if (there == NOTE::ours || (there == NOTE::none && Write_Copy(beside, data, time)))
        return true;
    if (!is_note_owed[slot])
        Debug_Info_Error("Saves: slot %d cannot be protected, errors %d and %d", slot + 1, error, GetLastError());
    return false;
}


// For a slot that holds no complete game. Whatever is in it is not thrown away.
//____________________________________________________________
static bool Protect_Slot(const std::wstring& folder, int slot, const Bytes& data, const FILETIME& time, bool is_read) {
    if (is_read && Keep_As_Damaged(folder + L"\\saves", data, time))
        return true;
    Debug_Info_Error("Saves: there is no copy of what was in slot %d", slot + 1);
    return Write_Note(folder, slot);
}


//____________________________________________________________
static bool Is_Any_Note_Owed() {
    return std::find(is_note_owed, is_note_owed + SAVE_SLOTS, true) != is_note_owed + SAVE_SLOTS;
}


static bool Are_Notes_Open(const std::wstring& folder);

// Until there is a note nothing on the disk protects the copies once the game is closed. So it is not left to the next time the
// player saves. While the game is at its copies this waits for the next time.
//____________________________________________________________
static void CALLBACK Try_Notes_Again(void*, BOOLEAN) {
    if (!TryAcquireSRWLockExclusive(&notes_lock))
        return;
    if (Is_Any_Note_Owed()) {
        try {
            Are_Notes_Open(Get_Save_Folder());
        }
        catch (const std::exception&) {     // the next time
        }
        if (!Is_Any_Note_Owed())
            Debug_Info_Error("Saves: the note could be written now");
    }
    ReleaseSRWLockExclusive(&notes_lock);
}


// Notes that are not where the launcher shows them yet. True if anything has to stay because of them.
//____________________________________________________________
static bool Are_Notes_Open(const std::wstring& folder) {
    static bool is_told = false;
    static HANDLE timer = nullptr;      // stays until the game ends
    bool is_open = false, is_failed = false;
    for (int slot = 0; slot < SAVE_SLOTS; slot++) {
        CONTENT content;
        Bytes data;
        const NOTE there = Look_At_Note(Get_Note_Path(folder, slot), slot, data, content);
        if (!is_note_owed[slot] && (there == NOTE::none || there == NOTE::foreign))
            continue;
        is_open = true;
        if (!is_note_owed[slot] && there == NOTE::unsure)
            Debug_Info_Error("Saves: the note about slot %d cannot be read or is not whole, so no copy is cleaned up", slot + 1);
        else if (Write_Note(folder, slot))
            is_note_owed[slot] = false;
        else
            is_failed = true;
    }
    if (is_failed && !timer && !CreateTimerQueueTimer(&timer, nullptr, Try_Notes_Again, nullptr, NOTE_AGAIN, NOTE_AGAIN, WT_EXECUTEDEFAULT))
        timer = nullptr;
    if (is_failed && !is_told)
        is_told = is_warning_due = true;
    return is_open;
}


// Not while the lock is held: the window's own thread has work to do for a message.
//____________________________________________________________
static void Tell_Player() {
    if (is_warning_due) {
        is_warning_due = false;
        MessageBoxA(*p_p2_hWinMain, "Privateer 2 cannot write to its folder of saved games, so it cannot protect the backups of a slot that is damaged, missing or in use.\n\nNo backup is cleaned up until you close the game. Before you start it again, copy the folder \"saves\" to another place.", "Privateer 2", MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
    }
}


// Above the limit the oldest go. Every file is looked at first: only those which are copies made here count.
//____________________________________________________________
static void Drop_Oldest(const std::wstring& saves, const std::vector<COPY>& copies, const std::vector<CONTENT>& slots) {
    if (copies.size() <= SAVES_MAX)
        return;
    size_t left = 0;
    std::vector<std::pair<const COPY*, CONTENT>> free;
    for (const COPY& copy : copies) {
        CONTENT content;
        const FOUND result = Check_Copy(saves, copy, content);
        if (result == FOUND::unknown) {
            Debug_Info_Error("Saves: %S cannot be read, so no copy is cleaned up", copy.name.c_str());
            return;
        }
        if (result == FOUND::nothing)
            continue;
        left++;
        if (!copy.is_kept && std::find(slots.begin(), slots.end(), content) == slots.end())
            free.push_back({ &copy, content });
    }
    for (size_t i = 0; i + 1 < free.size() && left > SAVES_MAX; i++)
        if (Delete_Copy(saves + L"\\" + free[i].first->name, free[i].second))
            left--;
}


// The folder for the copies cannot be made. The slot that is saved over, if there is one, has no copy then.
//____________________________________________________________
static void Note_Replaced(const std::wstring& folder, int slot) {
    Bytes data;
    FILETIME time;
    bool is_own;
    for (int i = 0; i < SAVE_SLOTS; i++)
        if (i != slot && Read_Slot(folder.c_str(), i, data, time, is_own) == SLOT::missing && !Write_Note(folder, i))
            is_note_owed[i] = true;
    if (slot < 0 || slot >= SAVE_SLOTS)
        return;
    // Without that folder nothing says whether the slot had a file of its own.
    const bool is_empty = Read_Slot(folder.c_str(), slot, data, time, is_own) == SLOT::empty && (is_own || !Is_Folder_Apart(folder.c_str()));
    if (!is_empty && !Write_Note(folder, slot))
        is_note_owed[slot] = true;
}


// Find every displaced game before changing any timestamp. Even the current
// newest free copy is at risk if another displaced game becomes newer.
//____________________________________________________________
static FOUND Displaced(const std::wstring& saves, std::vector<COPY>& copies, const std::vector<CONTENT>& slots, const std::string& id, COPY*& copy, CONTENT& content) {
    const auto is_in_slot = [&slots](const std::wstring& mark) { return std::any_of(slots.begin(), slots.end(), [&mark](const CONTENT& c) { return Get_Mark(c) == mark; }); };
    const std::wstring mark(id.begin(), id.begin() + 16);
    if (is_in_slot(mark))
        return FOUND::nothing;
    for (COPY& one : copies) {
        CONTENT other;
        if (one.mark != mark)
            continue;
        const FOUND result = Check_Copy(saves, one, other);
        if (result == FOUND::unknown)
            return result;
        if (result == FOUND::nothing || Get_Id(other) != id)
            continue;
        if (one.is_kept)
            return FOUND::nothing;
        if (!copy || one.stamp > copy->stamp) {
            copy = &one;
            content = other;
        }
    }
    return !copy || Is_Kept_As(saves, content, L"-recovery.iff") ? FOUND::nothing : FOUND::a_file;
}

static bool Put_Aside(const std::wstring& saves, const std::vector<COPY>& copies, const std::vector<CONTENT>& slots, COPY* copy, const CONTENT& content) {
    if (std::none_of(copies.begin(), copies.end(), [&](const COPY& c) {
        return &c != copy && !c.is_kept && c.stamp >= copy->stamp && std::none_of(slots.begin(), slots.end(), [&](const CONTENT& s) { return Get_Mark(s) == c.mark; });
    }))
        return true;
    const ULONGLONG stamp = Next_Stamp(copies);
    const std::wstring name = Make_Name(stamp, copy->mark, L"");
    if (name.empty() || !Rename_Copy(saves + L"\\" + copy->name, saves + L"\\" + name, content)) {
        Debug_Info_Error("Saves: the copy of a game that is gone from its slot could not be renamed, error %d", GetLastError());
        return false;
    }
    copy->name = name;
    copy->stamp = stamp;
    return true;
}


//____________________________________________________________
void Saves_Keep_Copies(const wchar_t* folder, int replaced) {
    const std::wstring saves = std::wstring(folder) + L"\\saves";
    const bool is_folder = Make_Folder(saves);
    bool is_unsure = Are_Notes_Open(folder);
    if (!is_folder) {
        Note_Replaced(folder, replaced);
        return;
    }
    std::vector<COPY> copies = Read_Copies(saves, is_unsure);
    std::vector<CONTENT> slots;
    std::string ids[SAVE_SLOTS];        // of what is certain and in a file of the slot's own
    SEEN seen[SAVE_SLOTS];
    const auto protect = [&](int slot, bool is_good) {
        is_unsure = true;
        if (!is_good)
            is_note_owed[slot] = true;
    };
    for (int slot = 0; slot < SAVE_SLOTS; slot++) {
        Bytes data;
        FILETIME time;
        bool is_own;
        seen[slot] = Read_Seen(folder, slot);
        const SLOT state = Read_Slot(folder, slot, data, time, is_own);
        // Every slot of an installation has a file, an empty one too. If it is gone, nobody knows which game was in it, and its last
        // good copy may be the oldest. The next time another file may be there, and then that is not to be seen any more. So it is
        // written down now, whoever puts that file there.
        if (state == SLOT::missing || (Is_Folder_Apart(folder) && !is_own && seen[slot].result != FOUND::nothing)) {
            Debug_Info_Error("Saves: the file of slot %d is missing, so no copy is cleaned up", slot + 1);
            protect(slot, Write_Note(folder, slot));
        }
        if (state == SLOT::damaged) {
            Debug_Info_Error("Saves: slot %d holds no complete saved game, so no copy is cleaned up", slot + 1);
            protect(slot, Protect_Slot(folder, slot, data, time, true));
        }
        if (state == SLOT::unreadable) {
            Debug_Info_Error("Saves: slot %d cannot be read, so no copy is cleaned up", slot + 1);
            // A mark says what was in it. Without one, or if the game is about to save over it, that has to be written down.
            protect(slot, (slot != replaced && !seen[slot].last.empty()) || Write_Note(folder, slot));
        }
        if (state == SLOT::missing || state == SLOT::unreadable || (state == SLOT::damaged && !Is_Save(data)))
            continue;
        CONTENT content;
        if (!Get_Content(data, content)) {
            Debug_Info_Error("Saves: Windows could not work out what is in slot %d, so no copy is cleaned up", slot + 1);
            // The game that is saved over now has no new copy and keeps its old place among them, which may be the oldest.
            protect(slot, slot != replaced || Write_Note(folder, slot));
            continue;
        }
        if (is_own && state != SLOT::damaged)
            ids[slot] = Get_Id(content);
        if (state == SLOT::empty) {
            // One that never had a game needs no mark, except where its file tells it from the one in the game's folder.
            if (seen[slot].result == FOUND::nothing && !Is_Folder_Apart(folder))
                ids[slot].clear();
            continue;
        }
        const std::wstring mark = Get_Mark(content);
        const auto copy = std::find_if(copies.begin(), copies.end(), [&](const COPY& c) {
            CONTENT other;
            return c.mark == mark && Check_Copy(saves, c, other) == FOUND::a_file && other == content;
        });
        const ULONGLONG stamp = Next_Stamp(copies);
        const std::wstring name = Make_Name(stamp, mark, L"");
        bool is_needed = copy == copies.end();
        // It leaves its slot now, so of the games in no slot it is the latest.
        if (!is_needed && slot == replaced && !copy->is_kept && std::any_of(copies.begin(), copies.end(), [&copy](const COPY& c) { return c.stamp > copy->stamp; })) {
            if (!name.empty() && Rename_Copy(saves + L"\\" + copy->name, saves + L"\\" + name, content)) {
                copy->name = name;
                copy->stamp = stamp;
            }
            else {
                // Somebody changed or holds that file. It stays, and the game gets a copy of its own.
                Debug_Info_Error("Saves: the copy of the game in slot %d could not be renamed, error %d", slot + 1, GetLastError());
                is_needed = true;
            }
        }
        if (is_needed) {
            if (!name.empty() && Write_Copy(saves + L"\\" + name, data, time))
                copies.push_back({ name, mark, stamp, false });
            else {
                Debug_Info_Error("Saves: the game in slot %d could not be copied, error %d", slot + 1, GetLastError());
                protect(slot, slot != replaced || Write_Note(folder, slot));
            }
        }
        slots.push_back(content);
    }
    // Did a game leave its slot without having been saved over? More than one at once may be more than there is room for.
    std::vector<int> gone;
    COPY* displaced[SAVE_SLOTS]{};
    CONTENT old[SAVE_SLOTS]{};
    for (int slot = 0; slot < SAVE_SLOTS; slot++)
        if (!ids[slot].empty() && !seen[slot].last.empty() && seen[slot].last != ids[slot]) {
            const FOUND result = Displaced(saves, copies, slots, seen[slot].last, displaced[slot], old[slot]);
            if (result == FOUND::a_file && std::none_of(gone.begin(), gone.end(), [&](int i) { return old[i] == old[slot]; }))
                gone.push_back(slot);
            else if (result == FOUND::unknown)
                protect(slot, Write_Note(folder, slot));
        }
    const bool group = gone.size() > 1 && copies.size() > SAVES_MAX;
    if (group)
        for (const int slot : gone)
            protect(slot, Write_Note(folder, slot));
    // Keep the new replacement order even after the player clears the notes.
    for (const int slot : gone)
        if (!Put_Aside(saves, copies, slots, displaced[slot], old[slot]) && !group)
            protect(slot, Write_Note(folder, slot));
    // Only now, when all of that is on the disk.
    for (int slot = 0; slot < SAVE_SLOTS; slot++)
        if (!ids[slot].empty() && seen[slot].last != ids[slot] && !is_note_owed[slot] && !Write_Seen(folder, slot, seen[slot], ids[slot])) {
            Debug_Info_Error("Saves: it cannot be written down that slot %d is used, error %d, so no copy is cleaned up", slot + 1, GetLastError());
            protect(slot, Write_Note(folder, slot));
        }
    // Before the game saves nothing goes. And not if it is unknown what is in a slot, or whether all copies are known.
    if (replaced >= 0 || is_unsure)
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
    if (Is_Any_Note_Owed())
        Are_Notes_Open(folder);
    if (slot < 0 || slot >= SAVE_SLOTS)
        return;
    bool is_own;
    const SLOT state = Read_Slot(folder, slot, data, time, is_own);
    const bool is_missing = state == SLOT::missing || (Is_Folder_Apart(folder) && !is_own && Read_Seen(folder, slot).result != FOUND::nothing);
    if (state == SLOT::empty && !is_missing)
        return;
    if (!Make_Folder(saves)) {
        Note_Replaced(folder, slot);
        return;
    }
    if (is_missing && !Write_Note(folder, slot))
        is_note_owed[slot] = true;
    if (state == SLOT::missing || state == SLOT::empty)
        return;
    if (state == SLOT::damaged || state == SLOT::unreadable) {
        if (!Protect_Slot(folder, slot, data, time, state == SLOT::damaged))
            is_note_owed[slot] = true;
        return;
    }
    CONTENT content;
    const bool is_known = Get_Content(data, content);
    if (is_known && (Is_Kept_As(saves, content, L"-recovery.iff") || Is_Kept_As(saves, content, L"-keep.iff")))
        return;
    if (!is_known || !Write_Copy(saves + L"\\" + Make_Name(Next_Stamp({}), Get_Mark(content), L"-recovery"), data, time)) {
        Debug_Info_Error("Saves: the game in slot %d could not be copied, error %d", slot + 1, GetLastError());
        if (!Write_Note(folder, slot))
            is_note_owed[slot] = true;
    }
}


// Nothing that goes wrong here may keep the game from saving. replaced is the slot about to be saved to, or -1.
//____________________________________________________________
static void __cdecl Keep_Copies(int replaced) {
    // Also if no copies are wanted: the launcher may be putting a game into a slot just now. It takes no turn once it sees the game.
    const TURN turn;
    if (!ConfigReadInt(L"MAIN", L"KEEP_SAVES", CONFIG_MAIN_KEEP_SAVES))
        return;
    AcquireSRWLockExclusive(&notes_lock);
    try {
        const std::wstring folder = Get_Save_Folder();
        if (Is_Recovery_Start())
            Saves_Keep_Replaced(folder.c_str(), replaced);
        else
            Saves_Keep_Copies(folder.c_str(), replaced);
    }
    catch (const std::exception& error) {
        // Without memory it is not known what is in the slot, and its copy may be the oldest.
        if (replaced >= 0 && replaced < SAVE_SLOTS)
            is_note_owed[replaced] = true;
        Debug_Info_Error("Saves: no copies made: %s", error.what());
    }
    ReleaseSRWLockExclusive(&notes_lock);
    Tell_Player();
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
