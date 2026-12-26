// Room for detailed models.
//
// The game keeps every model it has loaded until its memory runs low, and then only sees to 300 KB. Detailed models need more
// than that while they load. It also has just 1000 places for materials and 200 for textures. When those are full it goes on
// all the same and writes in front of its list. So here models no ship uses any more go earlier, and a model which still does
// not fit is replaced by a simpler one.

#include "pch.h"

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "errors.h"
#include "GameDataCheck.h"
#include "memwrite.h"
#include "modifications.h"
#include "ModPack.h"
#include "Mod_Models.h"

#ifndef EFFECTS_BUILD
#define EFFECTS_BUILD 51
#endif

#define MODEL_NUMBERS 0x84
#define MODEL_SIZES 3
#define MODEL_FILES 0x4CAC2C            // 32 bytes per model number: the file for each of its sizes, ..., at 24 how many sizes
#define SPACE_MODEL_USERS 0x256C2       // 14 bytes per model number: int16 users for each of its sizes, -1 when not loaded
#define SPACE_MATERIALS 0x26894
#define MATERIALS 1000
#define TEXTURE_PLACES 0x51FC28
#define TEXTURES 200
#define TEXTURE_NAMES 0x520588          // 32 bytes each
// What should stay free, so that most models load without letting others go first.
#define WANTED_MEMORY 0x400000
#define WANTED_MATERIALS 150
#define WANTED_TEXTURES 30
// What must stay free. Below 300 KB the game starts to throw out models in use.
#define KEPT_MEMORY 0x60000
#define KEPT_MATERIALS 100
#define KEPT_TEXTURES 4
#define SIMPLEST_MODEL "box_d1.iff"
// The box takes about 1 KB while it loads. It may use what is otherwise kept free, but not more than there is.
#define BOX_MEMORY 0x1000

static void* p_load_model = (void*)0x449C9C;

struct MODEL_NEED {
    bool is_known = false;              // only then the numbers mean anything
    DWORD memory = 0, largest = 0;      // all of it, and the largest single piece
    int materials = 0;
    std::vector<std::string> textures;
};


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


// The largest piece the game can still get. It looks from its first free block on: "Mem!", whether it is used, size, next block.
//____________________________________________________________
static DWORD Largest_Free() {
    const DWORD heap = *(const DWORD*)0x522D88;
    DWORD largest = 0;
    int limit = 1000000;
    for (const DWORD* block = *(const DWORD* const*)(heap + 0x30); block && block[0] == 0x4D656D21 && limit; block = (const DWORD*)block[3], limit--)
        if (!block[1])
            largest = max(largest, block[2]);
    return largest;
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


// Reads single files from one of the game's archives.
//____________________________________________________________
class Archive {
public:
    explicit Archive(const char* name) {
        FILE* opened = nullptr;
        if (_wfopen_s(&opened, Get_Game_File_Path(name).c_str(), L"rb") || !opened)
            return;
        file.reset(opened);
        BYTE head[16];
        if (fread(head, 1, 16, opened) != 16 || memcmp(head, "BIGF", 4))
            return;
        std::vector<BYTE> index(min(Big32(head + 12), 1u << 20));
        index.resize(fread(index.data(), 1, index.size(), opened));
        size_t at = 0;
        for (DWORD left = Big32(head + 8); left && at + 9 <= index.size(); left--) {
            const BYTE* end = (const BYTE*)memchr(&index[at + 8], 0, index.size() - at - 8);
            if (!end)
                break;
            std::string member((const char*)&index[at + 8], (const char*)end);
            for (char& c : member)
                c = (char)tolower((BYTE)c);
            places.emplace(member, std::make_pair(Big32(&index[at]), Big32(&index[at + 4])));
            at = end - index.data() + 1;
        }
    }

    bool Is_Open() const {
        return !places.empty();
    }

    std::vector<BYTE> Read(const std::string& name, DWORD most) const {
        std::vector<BYTE> data;
        const auto place = places.find(name);
        if (place == places.end() || place->second.second > (16u << 20) || fseek(file.get(), place->second.first, SEEK_SET))
            return data;
        data.resize(min(place->second.second, most));
        data.resize(fread(data.data(), 1, data.size(), file.get()));
        return data;
    }

private:
    struct Closer { void operator()(FILE* f) const { fclose(f); } };
    std::unique_ptr<FILE, Closer> file;
    std::map<std::string, std::pair<DWORD, DWORD>> places;

    static DWORD Big32(const BYTE* p) {
        return (DWORD)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
    }
};


// How much a model takes. What cannot be worked out now is not remembered, so it is tried again the next time. The numbers per point, surface and material are above what all 308 models of the game and of
// the ship and station mods took when measured (tests/models_test.cpp, "sizes").
//____________________________________________________________
static MODEL_NEED Get_Need(const std::string& file) {
    static std::map<std::string, MODEL_NEED> needs;
    static std::unique_ptr<const Archive> models, pictures;
    const auto known = needs.find(file);
    if (known != needs.end())
        return known->second;
    if (!models || !models->Is_Open())
        models = std::make_unique<Archive>("SPACEGEO.IFF");
    if (!pictures || !pictures->Is_Open())
        pictures = std::make_unique<Archive>("SPACETEX.IFF");

    MODEL_NEED need;
    MODEL_INFO info;
    const std::vector<BYTE> data = models->Read(file, 16u << 20);
    if (!data.empty() && !Check_Model(data.data(), data.size(), info)) {
        need.is_known = true;
        const DWORD points = info.vertices * 110, surfaces = info.faces * 162;
        need.memory = points + surfaces + info.materials * 400 + 8192;
        need.largest = max(points, surfaces);
        need.materials = info.materials;
        need.textures = info.textures;
        for (const std::string& name : info.textures) {
            // Width and height are 6 and 8 bytes into the first part.
            const std::vector<BYTE> head = pictures->Read(name + ".iff", 34);
            if (head.size() < 34)
                return MODEL_NEED();
            const DWORD size = (head[26] | head[27] << 8) * (head[28] | head[29] << 8) + 400;
            need.memory += size;
            need.largest = max(need.largest, size);
        }
    }
    if (need.is_known)
        needs.emplace(file, need);
    return need;
}


// What is left afterwards.
enum class ROOM { to_spare, enough, any };

// False for a model whose need is not known. Takes no memory itself.
//____________________________________________________________
static bool Has_Room(const BYTE* space, const MODEL_NEED& need, ROOM room) {
    if (!need.is_known)
        return false;
    const bool wanted = room == ROOM::to_spare, any = room == ROOM::any;
    const int kept_memory = wanted ? WANTED_MEMORY : any ? BOX_MEMORY : KEPT_MEMORY, kept_materials = wanted ? WANTED_MATERIALS : any ? 0 : KEPT_MATERIALS, kept_textures = wanted ? WANTED_TEXTURES : any ? 0 : KEPT_TEXTURES;
    int textures = 0;
    for (const std::string& name : need.textures) {
        bool is_loaded = false;
        for (int i = 0; i < TEXTURES && !is_loaded; i++) {
            const char* loaded = (const char*)TEXTURE_NAMES + i * 32;
            is_loaded = ((const void* const*)TEXTURE_PLACES)[i] && !_strnicmp(loaded, name.c_str(), name.size()) && loaded[name.size()] == '.';
        }
        textures += !is_loaded;
    }
    return Free_Memory() >= (int)need.memory + kept_memory && Largest_Free() >= need.largest + 64 &&
        Count_Free((const void* const*)(space + SPACE_MATERIALS), MATERIALS) >= need.materials + kept_materials &&
        Count_Free((const void* const*)TEXTURE_PLACES, TEXTURES) >= textures + kept_textures;
}


//____________________________________________________________
static void Make_Room(BYTE* space, const MODEL_NEED& need) {
    for (int number = 0; number < MODEL_NUMBERS && !Has_Room(space, need, ROOM::to_spare); number++) {
        const short* users = (const short*)(space + SPACE_MODEL_USERS + number * 14);
        bool is_loaded = false, is_used = false;
        for (int size = 0; size < MODEL_SIZES; size++) {
            is_loaded |= users[size] != -1;
            is_used |= users[size] > 0;
        }
        if (is_loaded && !is_used)
            Let_Go(space, number);
    }
}


// The need of the simplest model, worked out while there is memory for that.
static MODEL_NEED box_need;


// The file to load: the one the game asked for, or a simpler one if there is no room for it. Null if neither is sure to fit.
//____________________________________________________________
static const char* Choose_File(BYTE* space, const char* file) {
    auto lower = [](std::string name) {
        for (char& c : name)
            c = (char)tolower((BYTE)c);
        return name;
    };
    if (!box_need.is_known)
        box_need = Get_Need(SIMPLEST_MODEL);
    const MODEL_NEED need = Get_Need(lower(file));
    if (need.is_known)
        Make_Room(space, need);
    else
        Debug_Info_Error("Models: what %s needs cannot be worked out", file);
    if (Has_Room(space, need, ROOM::enough))
        return file;

    const char* const* files = (const char* const*)MODEL_FILES;
    for (int number = 0; number < MODEL_NUMBERS; number++)
        for (int size = 0; size < MODEL_SIZES; size++)
            if (files[number * 8 + size] == file)
                for (int simpler = size + 1; simpler < *(const int*)(files + number * 8 + 6) && simpler < MODEL_SIZES; simpler++) {
                    const char* other = files[number * 8 + simpler];
                    if (other && Has_Room(space, Get_Need(lower(other)), ROOM::enough)) {
                        Debug_Info_Error("Models: no room for %s, so %s is shown", file, other);
                        return other;
                    }
                }
    return nullptr;
}


//____________________________________________________________
static const char* __cdecl Choose_File_Safe(BYTE* space, const char* file) {
    try {
        if (const char* chosen = Choose_File(space, file))
            return chosen;
    }
    catch (const std::exception&) {
        // No memory outside the game's own to work it out with. The box needs none for that.
    }
    // A mod may have changed the box, so its real need counts too.
    if (Has_Room(space, box_need, ROOM::any)) {
        Debug_Info_Error("Models: no room for %s, so it is not shown", file);
        return SIMPLEST_MODEL;
    }
    // Going on would write over the game's memory, and from there perhaps into a saved game.
    Debug_Info_Error("Models: no room for %s and nothing left to let go. The game cannot go on.", file);
    MessageBoxW(nullptr, L"The game has run out of room for its 3D models and has to close.", L"Privateer 2", MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
    ExitProcess(1);
}


// EAX: the space data, EDX: the place, EBX: the file, ECX: a function for drawing.
//____________________________________________________________
static void __declspec(naked) load_model_hook(void) {
    __asm {
        push eax
        push ecx
        push edx
        push ebx
        push eax
        call Choose_File_Safe
        add esp, 8
        mov ebx, eax
        pop edx
        pop ecx
        pop eax
        jmp p_load_model
    }
}


//__________________________
void Modifications_Models() {
#if EFFECTS_BUILD >= 51
    FuncReplace32(0x449634, 0x664, (DWORD)&load_model_hook);
    // When the game lets go of a model it first clears the number of its place, and then reads that number again to mark the
    // place as free. So it wrote in front of the list, over the places of the last model, and no place was ever free again.
    // The number is still in EAX, so it need not be read again.
    static unsigned char reads_again[]{ 0x8B, 0x85, 0xC6, 0x56, 0x02, 0x00, 0xC1, 0xF8, 0x10 };    // mov eax,[ebp+256C6h]; sar eax,10h
    static unsigned char nothing[]{ 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 };
    MemWriteString(0x44994D, reads_again, nothing, sizeof nothing);
#endif
}
