#include "pch.h"
#include <cstdio>
#include <vector>
#include "Mod_Hud.h"
#include "memwrite.h"
#include "errors.h"

#define HUD_WIDTH 640
#define HUD_HEIGHT 480
// No update of a flight has more pictures than this.
#define MOST_SHOWN 8

struct PART {
    const char* name;
    int x, y;                           // moved by this much
    int side;                           // -1 and 1: goes along with the left or right edge of the screen
    bool is_hidden;
    std::vector<BYTE> pixels;           // of the last update, colour 0 is see-through
    int left, top, right, bottom;       // the part of "pixels" in use, right and bottom not included
};

static PART parts[HUD_PARTS]{
    { "message" }, { "reticle" }, { "warning" }, { "lights" }, { "speed" }, { "heat" }, { "comms" }, { "missiles" }, { "guns" }, { "mines" },
    { "damage" }, { "shield" }, { "radar" }, { "arrow" }, { "target_shield" }, { "target" }, { "voice" },
};

static BYTE* picture = nullptr;         // the game's
static int side_units = 0;
static bool is_changed = false;         // something is not where the game puts it
static bool is_taking = false;
static int current_part = -1;           // -1: what was in the picture before the HUD
static std::vector<BYTE> before;
static std::vector<BYTE> wide_picture;
static bool uses_sides = false;
static int shown = 0;                   // pictures since the last update
static HUD_LAYOUT layout = HUD_ORIGINAL;
static bool is_read = false;


//____________________________________________________________
static void Read_Layout() {

    static FILETIME last_time{};
    static bool had_file = false;
    bool has_file = false;
    if (layout == HUD_OWN) {
        WIN32_FILE_ATTRIBUTE_DATA data{};
        has_file = GetFileAttributesExW(L"hud.ini", GetFileExInfoStandard, &data) != 0;
        if (is_read && has_file == had_file && (!has_file || !CompareFileTime(&data.ftLastWriteTime, &last_time)))
            return;
        last_time = data.ftLastWriteTime;
    }
    else if (is_read)
        return;
    had_file = has_file;
    is_read = true;

    for (PART& part : parts) {
        part.x = part.y = part.side = 0;
        part.is_hidden = false;
    }
    is_changed = layout == HUD_EDGES;
    if (layout == HUD_EDGES) {
        parts[HUD_COMMS].side = parts[HUD_TARGET].side = -1;
        parts[HUD_MISSILES].side = parts[HUD_GUNS].side = parts[HUD_MINES].side = parts[HUD_DAMAGE].side = 1;
    }
    FILE* file = nullptr;
    if (!has_file || _wfopen_s(&file, L"hud.ini", L"r") || !file)
        return;
    char line[200];
    while (fgets(line, sizeof(line), file)) {
        char name[32]{}, place[16]{};
        int x = 0, y = 0;
        if (sscanf_s(line, " %31[a-z_] = %15[a-z] %d %d", name, (unsigned)sizeof(name), place, (unsigned)sizeof(place), &x, &y) < 2)
            continue;
        bool is_known = false;
        for (PART& part : parts)
            if (!strcmp(part.name, name)) {
                part.x = max(-2000, min(x, 2000));
                part.y = max(-HUD_HEIGHT, min(y, HUD_HEIGHT));
                part.side = !strcmp(place, "left") ? -1 : !strcmp(place, "right") ? 1 : 0;
                part.is_hidden = !strcmp(place, "hide");
                is_changed |= part.x || part.y || part.side || part.is_hidden;
                is_known = true;
            }
        if (!is_known)
            Debug_Info_Error("hud.ini: there is no part \"%s\"", name);
    }
    fclose(file);
    Debug_Info("hud.ini read, changed: %d", is_changed);
}


// A file to start from, which changes nothing.
//____________________________________________________________
static void Write_Layout() {
    FILE* file = nullptr;
    if (GetFileAttributesW(L"hud.ini") != INVALID_FILE_ATTRIBUTES || _wfopen_s(&file, L"hud.ini", L"w") || !file)
        return;
    fputs("; Where the parts of the flight display are. The game reads this again when you save it.\n"
        "; name = left, centre, right or hide, then how far to move it right and down.\n"
        "; left and right go along with the edges of a wide screen. The game's own picture is 640 x 480.\n", file);
    for (const PART& part : parts)
        fprintf(file, "%s = centre 0 0\n", part.name);
    fclose(file);
}


//____________________________________________________________
void Hud_Set_Layout(HUD_LAYOUT new_layout) {
    layout = new_layout;
    is_read = false;
    if (layout == HUD_OWN)
        Write_Layout();
}


// Everything drawn since the last call belongs to the part before. Takes it out of the game's picture.
//____________________________________________________________
static void Take(std::vector<BYTE>& to, int& left, int& top, int& right, int& bottom) {

    to.resize(HUD_WIDTH * HUD_HEIGHT);
    for (int y = 0; y < HUD_HEIGHT; y++) {
        UINT* from = (UINT*)(picture + y * HUD_WIDTH);
        int first = -1, last = 0;
        for (int i = 0; i < HUD_WIDTH / 4; i++)
            if (from[i]) {
                if (first < 0)
                    first = i;
                last = i;
            }
        if (first < 0)
            continue;
        // Pixels already there are from an earlier piece of the same part.
        BYTE* row = to.data() + y * HUD_WIDTH;
        const BYTE* pixels = (const BYTE*)from;
        for (int x = first * 4; x < last * 4 + 4; x++)
            if (pixels[x])
                row[x] = pixels[x];
        memset(from + first, 0, (last - first + 1) * 4);
        left = min(left, first * 4);
        right = max(right, last * 4 + 4);
        top = min(top, y);
        bottom = max(bottom, y + 1);
    }
}


//____________________________________________________________
static void __cdecl Hud_Cut(int next) {
    if (!is_taking || next == current_part)
        return;
    if (current_part < 0) {
        int unused[4]{};
        Take(before, unused[0], unused[1], unused[2], unused[3]);
    }
    else {
        PART& part = parts[current_part];
        Take(part.pixels, part.left, part.top, part.right, part.bottom);
    }
    current_part = next;
}


//____________________________________________________________
static void __cdecl Hud_Begin() {
    Read_Layout();
    is_taking = picture && is_changed;
    current_part = -1;
    if (!is_taking)
        return;
    before.assign(HUD_WIDTH * HUD_HEIGHT, 0);
    for (PART& part : parts) {
        if (part.right > part.left)
            memset(part.pixels.data() + part.top * HUD_WIDTH, 0, (part.bottom - part.top) * HUD_WIDTH);
        part.left = HUD_WIDTH;
        part.top = HUD_HEIGHT;
        part.right = part.bottom = 0;
    }
}


//____________________________________________________________
static void __cdecl Hud_End() {

    if (!is_taking)
        return;
    Hud_Cut(-2);
    is_taking = false;
    memcpy(picture, before.data(), HUD_WIDTH * HUD_HEIGHT);

    const int side = side_units;
    const int width = HUD_WIDTH + 2 * side_units;
    for (const PART& part : parts) {
        if (part.is_hidden || part.right <= part.left)
            continue;
        const int move_x = part.x + part.side * side_units, move_y = part.y;
        for (int y = max(part.top, -move_y); y < min(part.bottom, HUD_HEIGHT - move_y); y++) {
            const BYTE* from = part.pixels.data() + y * HUD_WIDTH;
            BYTE* to = picture + (y + move_y) * HUD_WIDTH;
            BYTE* to_wide = side ? wide_picture.data() + (y + move_y) * width + side : nullptr;
            for (int x = max(part.left, -side - move_x); x < min(part.right, HUD_WIDTH + side - move_x); x++) {
                if (!from[x])
                    continue;
                const int at = x + move_x;
                if (at >= 0 && at < HUD_WIDTH)
                    to[at] = from[x];
                else {
                    to_wide[at] = from[x];
                    uses_sides = true;
                }
            }
        }
    }
}


//____________________________________________________________
void Hud_New_Update() {
    if (uses_sides)
        std::fill(wide_picture.begin(), wide_picture.end(), (BYTE)0);
    uses_sides = false;
    shown = 0;
}


//____________________________________________________________
void Hud_Set_Picture(BYTE* pixels, int side) {
    picture = pixels;
    side_units = pixels ? max(side, 0) : 0;
    wide_picture.assign((HUD_WIDTH + 2 * side_units) * HUD_HEIGHT, 0);
    uses_sides = false;
}


//____________________________________________________________
const BYTE* Hud_Get_Picture(const BYTE* pixels, int& side) {
    // Screens like the options stop the flight and cover the game's picture, so nothing may show next to them.
    const bool has_sides = uses_sides && ++shown <= MOST_SHOWN;
    side = has_sides ? side_units : 0;
    if (!has_sides)
        return pixels;
    for (int y = 0; y < HUD_HEIGHT; y++)
        memcpy(wide_picture.data() + y * (HUD_WIDTH + 2 * side_units) + side_units, pixels + y * HUD_WIDTH, HUD_WIDTH);
    return wide_picture.data();
}


static void* p_draw_hud = (void*)0x454B5C;
static void* p_draw_voice = (void*)0x43CA69;
static void* p_draw_shape = (void*)0x41305A;
static void* p_draw_text = (void*)0x4184EC;
static void* p_draw_turned = (void*)0x4144E0;
static void* p_draw_line = (void*)0x4661A0;
static void* p_draw_panel = (void*)0x457C44;
static void* p_draw_radar = (void*)0x457EA0;

// In place of the first call of each part.
#define HUD_CUT(name, part, routine) \
static void __declspec(naked) name(void) { \
    __asm { pushad } \
    __asm { push part } \
    __asm { call Hud_Cut } \
    __asm { add esp, 4 } \
    __asm { popad } \
    __asm { jmp routine } \
}

HUD_CUT(cut_message, HUD_MESSAGE, p_draw_text)
HUD_CUT(cut_reticle, HUD_RETICLE, p_draw_turned)
HUD_CUT(cut_warning, HUD_WARNING, p_draw_shape)
HUD_CUT(cut_lights, HUD_LIGHTS, p_draw_shape)
HUD_CUT(cut_speed, HUD_SPEED, p_draw_shape)
HUD_CUT(cut_speed_text, HUD_SPEED, p_draw_text)
HUD_CUT(cut_comms, HUD_COMMS, p_draw_panel)
HUD_CUT(cut_missiles, HUD_MISSILES, p_draw_panel)
HUD_CUT(cut_guns, HUD_GUNS, p_draw_panel)
HUD_CUT(cut_mines, HUD_MINES, p_draw_panel)
HUD_CUT(cut_damage, HUD_DAMAGE, p_draw_panel)
HUD_CUT(cut_shield, HUD_SHIELD, p_draw_panel)
HUD_CUT(cut_radar, HUD_RADAR, p_draw_radar)
HUD_CUT(cut_arrow, HUD_ARROW, p_draw_line)
HUD_CUT(cut_target_shield, HUD_TARGET_SHIELD, p_draw_panel)
HUD_CUT(cut_target, HUD_TARGET, p_draw_panel)


// The frame of the guns' heat. The bars drawn right after it, of the burner and the jump, belong to the top.
//____________________________________________________
static void __declspec(naked) cut_heat(void) {
    __asm {
        pushad
        push HUD_HEAT
        call Hud_Cut
        add esp, 4
        popad
        push dword ptr ss:[esp + 0x14]
        push dword ptr ss:[esp + 0x14]
        push dword ptr ss:[esp + 0x14]
        push dword ptr ss:[esp + 0x14]
        push dword ptr ss:[esp + 0x14]
        call p_draw_shape
        add esp, 0x14
        pushad
        push HUD_SPEED
        call Hud_Cut
        add esp, 4
        popad
        ret
    }
}


// The bar of the guns' heat.
//____________________________________________________
static void __declspec(naked) cut_heat_bar(void) {
    __asm {
        pushad
        push HUD_HEAT
        call Hud_Cut
        add esp, 4
        popad
        //re-insert original code
        mov eax, dword ptr ss:[ebp + 0x278B4]
        ret
    }
}


//____________________________________________________
static void __declspec(naked) hud_hook(void) {
    __asm {
        pushad
        call Hud_Begin
        popad
        jmp p_draw_hud
    }
}


//____________________________________________________
static void __declspec(naked) voice_hook(void) {
    __asm {
        pushad
        push HUD_VOICE
        call Hud_Cut
        add esp, 4
        popad
        call p_draw_voice
        pushad
        call Hud_End
        popad
        ret
    }
}


//____________________________________________________________
static void Replace_Call(DWORD address, void* routine, void* hook) {
    FuncReplace32(address + 1, (DWORD)routine - (address + 5), (DWORD)hook);
}


//____________________________________________________________
void Modifications_Hud() {

    Replace_Call(0x439ADB, p_draw_hud, &hud_hook);
    Replace_Call(0x439AE3, p_draw_voice, &voice_hook);

    Replace_Call(0x454C32, p_draw_text, &cut_message);
    Replace_Call(0x454C74, p_draw_text, &cut_message);
    Replace_Call(0x454CD5, p_draw_turned, &cut_reticle);
    Replace_Call(0x454F22, p_draw_shape, &cut_warning);
    Replace_Call(0x454FD1, p_draw_shape, &cut_lights);
    Replace_Call(0x454FF3, p_draw_shape, &cut_speed);
    Replace_Call(0x455016, p_draw_shape, &cut_heat);
    Replace_Call(0x4551CD, p_draw_panel, &cut_comms);
    Replace_Call(0x455266, p_draw_panel, &cut_missiles);
    Replace_Call(0x455479, p_draw_panel, &cut_guns);
    Replace_Call(0x4556A3, p_draw_panel, &cut_mines);
    Replace_Call(0x4559D8, p_draw_panel, &cut_damage);
    Replace_Call(0x455B0F, p_draw_panel, &cut_shield);
    Replace_Call(0x455D24, p_draw_radar, &cut_radar);
    Replace_Call(0x456899, p_draw_line, &cut_arrow);
    MemWrite16(0x456917, 0x858B, 0xE890);
    FuncWrite32(0x456919, 0x000278B4, (DWORD)&cut_heat_bar);
    Replace_Call(0x4569B7, p_draw_panel, &cut_target_shield);
    Replace_Call(0x456C23, p_draw_panel, &cut_target);
    Replace_Call(0x456FDC, p_draw_text, &cut_speed_text);
}
