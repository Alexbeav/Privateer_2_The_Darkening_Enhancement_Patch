#include "pch.h"
#include <cstdio>
#include <vector>
#include "Mod_Hud.h"
#include "HudDraw.h"
#include "Mod_Route.h"
#include "ModPack.h"
#include "Mod_Wide.h"
#include "Display_DX11.h"
#include "memwrite.h"
#include "errors.h"

#define HUD_WIDTH 640
#define HUD_HEIGHT 480
// No update of a flight has more pictures than this.
#define MOST_SHOWN 8

// The game's state in space, and the numbers in it which the display shows.
#define HUD_SPACE 0x4F7A98
#define SHIPS 0x95
#define SHIP_BYTES 0x3A0
#define HUD_SHAPES 0x51F9F4
#define NAV_POINTS 226

struct PART {
    const char* name;
    int x, y;                           // moved by this much
    int side;                           // -1 and 1: goes along with the left or right edge of the screen
    bool is_hidden;
    std::vector<BYTE> pixels;           // of the last update, colour 0 is see-through
    int left, top, right, bottom;       // the part of "pixels" in use, right and bottom not included
    std::vector<WORD> glass;            // what shows the view behind it, see HUD_GLASS
    bool has_glass;
};

static PART parts[HUD_PARTS]{
    { "message" }, { "reticle" }, { "warning" }, { "lights" }, { "speed" }, { "heat" }, { "comms" }, { "missiles" }, { "guns" }, { "mines" },
    { "damage" }, { "shield" }, { "radar" }, { "arrow" }, { "target_shield" }, { "target" }, { "voice" },
};

static BYTE* picture = nullptr;         // the game's
static int side_units = 0;
static bool is_changed = false;         // something is not where the game puts it
static bool is_taking = false;
static bool is_noting = false;          // what is drawn goes into "items"
static std::vector<HUD_ITEM> items;
static bool has_cockpit = false;
static void Cockpit_Frame(const BYTE* space);
static bool is_sharp = false;           // a mod draws the display with sharp lines
static HUD_FRAME frame;                 // what it draws
static int current_part = -1;           // -1: what was in the picture before the HUD
static std::vector<BYTE> before;
static std::vector<BYTE> wide_picture;
static bool uses_sides = false;
static int shown = 0;                   // pictures since the last update
static HUD_GLASS glass;                 // of all parts, where they are shown
static std::vector<WORD> glass_pixels;
static bool has_glass = false;
static int glass_shown = 0;
static HUD_LAYOUT layout = HUD_ORIGINAL;
static bool is_read = false;
static bool has_one_weapons_panel = false;
static bool has_nav_panel = false;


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


//____________________________________________________________
void Hud_Set_Weapons_Panel(bool is_one) {
    has_one_weapons_panel = is_one;
}


//____________________________________________________________
void Hud_Set_Nav_Panel(bool is_on) {
    has_nav_panel = is_on;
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
static void Glass_Clear() {
    if (has_glass)
        std::fill(glass_pixels.begin(), glass_pixels.end(), (WORD)0);
    has_glass = false;
    glass_shown = 0;
    glass.mixes.resize(1);
}


//____________________________________________________________
static void __cdecl Hud_Begin() {
    Read_Layout();
    is_noting = picture && is_sharp && Wide_3D_Is_Working();
    if (has_cockpit && picture && Wide_3D_Is_Working())
        Cockpit_Frame((const BYTE*)HUD_SPACE);
    items.clear();
    if (!is_noting)
        frame.items.clear();    // the game's own is in the picture, so none goes over it
    is_taking = picture != nullptr;
    Glass_Clear();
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
        if (part.has_glass)
            std::fill(part.glass.begin(), part.glass.end(), (WORD)0);
        part.has_glass = false;
    }
}


//____________________________________________________________
template <typename T> static T Read(const BYTE* from, int offset) { return *(const T*)(from + offset); }

static HUD_SHIELD_STATE Read_Shields(const BYTE* space, int ship) {
    HUD_SHIELD_STATE state{};
    if (ship < 0 || ship >= SHIPS)
        return state;
    const BYTE* record = space + ship * SHIP_BYTES;
    const int type = Read<short>(record, 0x11E8) * 0x48;
    const float shield = Read<short>((const BYTE*)0x4C6950, type) * 5.0f, armour = Read<short>((const BYTE*)0x4C6954, type) * 5.0f;
    for (int i = 0; i < 4; i++) {
        state.shield[i] = shield > 0 ? Read<short>(record, 0x12DE + i * 2) / shield : 0;
        state.armour[i] = armour > 0 ? Read<short>(record, 0x12E6 + i * 2) / armour : 0;
    }
    return state;
}


// The names of the navigation map.
//____________________________________________________________
static std::string Point_Name(int point) {
    const BYTE* text = *(const BYTE**)0x52D51C;
    auto name = [&](int entry) { return std::string((const char*)text + Read<int>(text, entry)); };
    // Later entries win, as on the map.
    for (int i = 28; text && i >= 0; i--)
        if (((const short*)(0x4CC4E4 + i * 20))[2] == point)
            return name(0x6F4 + i * 4);
    for (int i = 17; text && i >= 0; i--)
        if (*(const short*)(0x4CC3C4 + i * 16) == point)
            return name(0x6A4 + i * 4);
    return "Nav point " + std::to_string(point);
}


// How many jumps the autopilot needs, with system jumps when those are on.
//____________________________________________________________
static int Count_Jumps(int from, int to) {
    const BYTE* route = Route_Table();
    int jumps = 0;
    while (from != to) {
        from = route[from * NAV_POINTS + to];
        if (from >= NAV_POINTS || ++jumps >= NAV_POINTS)
            return -1;
    }
    return jumps;
}


// Names and the route change only when the ship or its destination does.
//____________________________________________________________
static void Fill_Nav(const BYTE* space, int player) {
    static int last_here = -1, last_to = -1;
    const int here = player >= 0 && player < SHIPS ? Read<short>(space + player * SHIP_BYTES, 0x13B2) : -1;
    const int to = here >= 0 ? Read<short>(space + player * SHIP_BYTES, 0x13B4) : -1;
    frame.has_nav_panel = has_nav_panel && here >= 0 && here < NAV_POINTS;
    if (!frame.has_nav_panel || (here == last_here && to == last_to))
        return;
    last_here = here;
    last_to = to;
    const bool has_course = to >= 0 && to < NAV_POINTS && to != here;
    frame.place = Point_Name(here);
    frame.destination = has_course ? Point_Name(to) : "";
    frame.jumps = has_course ? Count_Jumps(here, to) : 0;
}


// The game keeps eight places for guns and eight for missiles: kind and number, and whether each goes off with the trigger.
//____________________________________________________________
static std::vector<HUD_WEAPON> Read_Weapons(DWORD list, DWORD armed, int selected, DWORD kinds, int kind_count) {
    std::vector<HUD_WEAPON> weapons;
    const BYTE* text = *(const BYTE**)0x52D51C;
    for (int i = 0; i < 8; i++) {
        const int kind = ((const int*)list)[i * 2], count = ((const int*)list)[i * 2 + 1];
        if (count <= 0 || kind < 0 || kind >= kind_count || !text)
            continue;
        std::string name = (const char*)text + Read<int>(text, Read<int>((const BYTE*)kinds, kind * 16) * 4);
        // The heading says that already.
        const size_t word = name.find(" Missile");
        if (word != std::string::npos)
            name.erase(word, 8);
        weapons.push_back({ name, count, ((const short*)armed)[i] != 0, i == selected });
    }
    return weapons;
}


// The things the game draws pixel by pixel, from its numbers.
//____________________________________________________________
static void Cockpit_Frame(const BYTE* space) {
    frame.ship = 0;
    const int player = Read<int>(space, 0x2785C);
    if (player < 0 || player >= SHIPS || Read<int>(space, 0x278D0) || Read<int>(space, 0x117C))
        return;
    const int type = Read<WORD>(space + player * SHIP_BYTES, 0x11E8);
    if (type <= 0 || type >= 0x8F) return;
    frame.ship = type;
    if (is_sharp) return; // Fill_Frame will collect the instruments along with the rest of the HUD.
    frame.own = Read_Shields(space, player);
    frame.burner = Read<int>(space, 0x278BC) / 2560.0f;
    frame.heat = Read<int>(space, 0x278B4) / 15000.0f;
    frame.jump = max(0.0f, 1 - Read<int>(space, 0x278E8) / 480.0f);
    frame.is_on_target = *(const int*)0x52D2A0 && *(const BYTE*)0x522DFC;
    frame.has_one_weapons_panel = frame.has_nav_panel = false;
    frame.number++;
}

static void Fill_Frame(const BYTE* space) {

    const int player = Read<int>(space, 0x2785C);
    const int target = player >= 0 && player < SHIPS ? Read<short>(space + player * SHIP_BYTES, 0x1218) : -1;
    frame.items = items;
    for (int i = 0; i < HUD_PARTS; i++)
        frame.places[i] = { (float)(parts[i].x + parts[i].side * side_units), (float)parts[i].y, parts[i].is_hidden };
    frame.own = Read_Shields(space, player);
    frame.target = Read_Shields(space, target);
    frame.burner = Read<int>(space, 0x278BC) / 2560.0f;
    frame.heat = Read<int>(space, 0x278B4) / 15000.0f;
    const int wait = Read<int>(space, 0x278E8);
    frame.jump = max(0.0f, 1 - wait / 480.0f);
    const bool has_course = player >= 0 && player < SHIPS && Read<short>(space + player * SHIP_BYTES, 0x13B4) != Read<short>(space + player * SHIP_BYTES, 0x13B2);
    frame.jump_state = Read<int>(space, 0x278E4) ? 2 : !wait && has_course ? 1 : 0;
    frame.range = Read<int>(space, 0x279B4);
    frame.is_round_radar = Read<int>(space, 0x279B8) != 0;
    frame.is_on_target = *(const int*)0x52D2A0 && *(const BYTE*)0x522DFC;
    Fill_Nav(space, player);
    frame.has_one_weapons_panel = has_one_weapons_panel;
    if (has_one_weapons_panel) {
        frame.guns = Read_Weapons(0x52E384, 0x52E3D4, Read<int>(space, 0x1128), 0x4BC128, 7);
        frame.missiles = Read_Weapons(0x52E344, 0x52E3C4, Read<int>(space, 0x1124), 0x4BC098, 9);
    }
    frame.blips.clear();
    for (int i = 0; i < SHIPS; i++) {
        const BYTE* record = space + i * SHIP_BYTES;
        if (Read<BYTE>(record, 0x1297))
            frame.blips.push_back({ (float)Read<short>(record, 0x1290), (float)Read<short>(record, 0x1292), (float)Read<short>(record, 0x1294), Read<BYTE>(record, 0x1296), i == target });
    }
    frame.number++;
}


// A picture drawn by the game itself.
//____________________________________________________________
static bool Get_Shape_From(const BYTE* shapes, int number, HUD_PIXELS& to) {

    if (!shapes || number < 0 || number >= Read<int>(shapes, 4))
        return false;
    const BYTE* shape = shapes + Read<int>(shapes, 8 + number * 8);
    to.left = Read<int>(shape, 8);
    to.top = Read<int>(shape, 12);
    to.width = Read<int>(shape, 16) - to.left + 1;
    to.height = Read<int>(shape, 20) - to.top + 1;
    if (to.width < 1 || to.height < 1 || to.width > HUD_WIDTH || to.height > HUD_HEIGHT)
        return false;
    to.pixels.assign(to.width * to.height, 0);
    struct { BYTE* pixels; int right; int bottom; int more[4]; } image{ to.pixels.data(), to.width - 1, to.height - 1 };
    struct { void* image; int left; int top; int right; int bottom; } rect{ &image, 0, 0, to.width - 1, to.height - 1 };
    // The game keeps a list of what it has changed on the screen, and this is not on the screen.
    int* const keeps_list = (int*)0x4B60F0;
    const int was = *keeps_list;
    *keeps_list = 0;
    ((int(__cdecl*)(void*, const void*, int, int, int))0x41305A)(&rect, shapes, number, -to.left, -to.top);
    *keeps_list = was;
    return true;
}


// One of the pictures of the display.
//____________________________________________________________
static bool Get_Shape(int number, HUD_PIXELS& to) {
    return Get_Shape_From(*(const BYTE**)HUD_SHAPES, number, to);
}


//____________________________________________________________
void Hud_Set_Mod(const std::map<std::string, std::string>* settings, const std::map<std::string, std::string>* cockpit,
    const std::map<std::string, std::wstring>& pictures) {
    is_sharp = settings != nullptr;
    if (settings || cockpit)
        HudDraw_Begin(settings ? *settings : MODPACK_SETTINGS{}, Get_Shape);
    has_cockpit = cockpit && HudDraw_Cockpits(pictures, *cockpit);
}


//____________________________________________________________
void Hud_Draw_Sharp(ID3D11Texture2D* target, float left, float unit) {

    if ((is_sharp ? frame.items.empty() : !has_cockpit || !frame.ship) || ++shown > MOST_SHOWN)
        return;
    BYTE palette[768];
    Palette_Get_RGB(palette);
    if (!HudDraw_Show(target, frame, left, unit, palette)) {
        if (Display_Dx_Is_Lost())
            return;         // it is set up again when the picture is shown
        Debug_Info_Error("Flight display: sharp drawing failed, using the original");
        is_sharp = has_cockpit = false;
        frame.items.clear();
    }
}


// The game draws the reticle and the grid of the radar by mixing them with what is behind, with a table for each of their colours.
// The view is not in its picture, so what it would do is kept instead. One mix over another makes a third.
//____________________________________________________________
class Mixer {
    const BYTE* const table;
    std::map<int, WORD> known;
public:
    explicit Mixer(const BYTE* table) : table(table) {}
    // "under" is a mix already there, or 0.
    WORD Get(BYTE colour, WORD under) {
        WORD& mix = known[under << 8 | colour];
        if (!mix && glass.mixes.size() < 0xFFFF) {
            std::array<BYTE, 256> to;
            for (int i = 0; i < 256; i++)
                to[i] = table[colour * 256 + (under ? glass.mixes[under][i] : i)];
            mix = (WORD)glass.mixes.size();
            glass.mixes.push_back(to);
        }
        return mix;
    }
};


// In place of the game's drawing. FALSE: the game has to draw it.
//____________________________________________________________
static BOOL __cdecl Draw_Glass(const BYTE* shapes, int number, int x, int y) {

    if (!is_taking || is_noting || current_part < 0)
        return FALSE;
    HUD_PIXELS shape;
    if (!Get_Shape_From(shapes, number, shape))
        return FALSE;
    PART& part = parts[current_part];
    part.glass.resize(HUD_WIDTH * HUD_HEIGHT);
    part.has_glass = true;
    const BYTE* const table = (const BYTE*)0x4A5C90;
    Mixer mixer(table);
    x += shape.left;
    y += shape.top;
    for (int v = max(0, -y); v < min(shape.height, HUD_HEIGHT - y); v++)
        for (int u = max(0, -x); u < min(shape.width, HUD_WIDTH - x); u++) {
            const BYTE colour = shape.pixels[v * shape.width + u];
            if (!colour)
                continue;
            const int at = (v + y) * HUD_WIDTH + u + x;
            if (picture[at])
                picture[at] = table[colour * 256 + picture[at]];
            else
                part.glass[at] = mixer.Get(colour, part.glass[at]);
        }
    return TRUE;
}


// Puts it where the part is shown, over what is already there.
//____________________________________________________________
static void Glass_Place(const PART& part, int move_x, int move_y) {

    const int side = side_units, width = HUD_WIDTH + 2 * side;
    std::map<int, WORD> joined;
    for (int y = max(0, -move_y); y < min(HUD_HEIGHT, HUD_HEIGHT - move_y); y++)
        for (int x = max(0, -side - move_x); x < min(HUD_WIDTH, HUD_WIDTH + side - move_x); x++) {
            const WORD mix = part.glass[y * HUD_WIDTH + x];
            if (!mix)
                continue;
            const int to_x = x + move_x, to_y = y + move_y;
            const bool is_inside = to_x >= 0 && to_x < HUD_WIDTH;
            BYTE& solid = is_inside ? picture[to_y * HUD_WIDTH + to_x] : wide_picture[to_y * width + to_x + side];
            if (solid) {
                solid = glass.mixes[mix][solid];
                continue;
            }
            WORD& to = glass_pixels[to_y * width + to_x + side];
            if (to) {
                WORD& both = joined[to << 16 | mix];
                if (!both && glass.mixes.size() < 0xFFFF) {
                    std::array<BYTE, 256> colours;
                    for (int i = 0; i < 256; i++)
                        colours[i] = glass.mixes[mix][glass.mixes[to][i]];
                    both = (WORD)glass.mixes.size();
                    glass.mixes.push_back(colours);
                }
                to = both;
            }
            else
                to = mix;
            has_glass = true;
        }
}


//____________________________________________________________
const HUD_GLASS* Hud_Get_Glass() {
    // As with the sides, a screen which stops the flight has none.
    if (!has_glass || ++glass_shown > MOST_SHOWN)
        return nullptr;
    glass.pixels = glass_pixels.data();
    glass.side = side_units;
    return &glass;
}


// A mix is close to a colour added to a part of what is behind. This finds both, as the best fit over the palette.
//____________________________________________________________
void Hud_Glass_Colours(const HUD_GLASS& from, const BYTE* palette, std::vector<DWORD>& colours) {

    float behind[3]{}, spread = 0;
    for (int i = 0; i < 768; i++)
        behind[i % 3] += palette[i] / 256.0f;
    for (int i = 0; i < 768; i++)
        spread += (palette[i] - behind[i % 3]) * (palette[i] - behind[i % 3]);
    colours.assign(from.mixes.size(), 0xFF000000);
    for (size_t n = 1; n < from.mixes.size(); n++) {
        float mixed[3]{}, together = 0;
        for (int i = 0; i < 256; i++)
            for (int c = 0; c < 3; c++) {
                const float to = palette[from.mixes[n][i] * 3 + c];
                mixed[c] += to / 256;
                together += (palette[i * 3 + c] - behind[c]) * to;
            }
        const float stays = spread > 0 ? max(0.0f, min(together / spread, 1.0f)) : 0;
        DWORD colour = (DWORD)(stays * 255 + 0.5f) << 24;
        for (int c = 0; c < 3; c++)
            colour |= (DWORD)max(0.0f, min(mixed[c] - stays * behind[c] + 0.5f, 255.0f)) << (c * 8);
        colours[n] = colour;
    }
}


//____________________________________________________________
static void __cdecl Hud_End() {

    if (!is_taking)
        return;
    Hud_Cut(-2);
    is_taking = false;
    memcpy(picture, before.data(), HUD_WIDTH * HUD_HEIGHT);
    if (is_noting) {
        is_noting = false;
        Fill_Frame((const BYTE*)HUD_SPACE);
        return;
    }

    const int side = side_units;
    const int width = HUD_WIDTH + 2 * side_units;
    for (const PART& part : parts) {
        if (part.is_hidden)
            continue;
        const int move_x = part.x + part.side * side_units, move_y = part.y;
        if (part.has_glass)
            Glass_Place(part, move_x, move_y);
        if (part.right <= part.left)
            continue;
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
    Glass_Clear();
    frame.ship = 0;
    frame.items.clear();
}


//____________________________________________________________
void Hud_Set_Picture(BYTE* pixels, int side) {
    picture = pixels;
    side_units = pixels ? max(side, 0) : 0;
    frame.ship = 0;
    frame.items.clear();
    if (!pixels)
        HudDraw_Release_Target();
    wide_picture.assign((HUD_WIDTH + 2 * side_units) * HUD_HEIGHT, 0);
    glass_pixels.assign((HUD_WIDTH + 2 * side_units) * HUD_HEIGHT, 0);
    has_glass = false;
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


//____________________________________________________________
static void __cdecl Note_Text(int x, int y, const BYTE* font, const char* text, const BYTE* colours, int align) {

    if (!is_noting || current_part < 0 || !text || !*text)
        return;
    int width = 0;
    for (const BYTE* c = (const BYTE*)text; *c; c++)
        width += *(const short*)(font + *c * 2 + 4);
    HUD_ITEM item{ HUD_TEXT, (HUD_PART)current_part, x - (align == 2 ? width : align == 1 ? width / 2 : 0), y, *(const BYTE* const*)font == *(const BYTE**)(HUD_SPACE + 8) ? 0 : 1, width, align, colours ? colours[1] : (BYTE)15, text };
    items.push_back(item);
}


//____________________________________________________________
static void __cdecl Note_Shape(const BYTE* shapes, int number, int x, int y) {
    if (!is_noting || current_part < 0)
        return;
    HUD_ITEM item{ HUD_PICTURE, (HUD_PART)current_part, x, y, number };
    if (shapes != *(const BYTE**)HUD_SHAPES) {
        // The face of a pilot. The game may let go of it before it is shown.
        HUD_PIXELS photo;
        is_noting = false;              // the game's drawing comes here again
        const bool is_there = Get_Shape_From(shapes, number, photo);
        is_noting = true;
        if (!is_there)
            return;
        item.kind = HUD_PHOTO;
        item.photo = std::make_shared<const HUD_PIXELS>(std::move(photo));
    }
    items.push_back(item);
}


//____________________________________________________________
static void __cdecl Note_Line(int x1, int y1, int x2, int y2, int colour) {
    if (is_noting && current_part >= 0)
        items.push_back({ HUD_LINE, (HUD_PART)current_part, x1, y1, 0, x2, y2, (BYTE)colour });
}


static void* p_draw_hud = (void*)0x454B5C;
static void* p_draw_voice = (void*)0x43CA69;
static void* p_draw_shape = (void*)0x41305A;
static void* p_draw_text = (void*)0x4184EC;
static void* p_draw_mixed = (void*)0x4144E0;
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
HUD_CUT(cut_reticle, HUD_RETICLE, p_draw_mixed)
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
HUD_CUT(cut_target_shield, HUD_TARGET_SHIELD, p_draw_panel)
HUD_CUT(cut_target, HUD_TARGET, p_draw_panel)


// eax = rect, edx = x1, ebx = y1, ecx = x2, stack = y2, colour, and more.
//____________________________________________________
static void __declspec(naked) cut_arrow(void) {
    __asm {
        pushad
        push HUD_ARROW
        call Hud_Cut
        add esp, 4
        popad
        pushad
        push dword ptr ss:[esp + 0x28]
        push dword ptr ss:[esp + 0x28]
        push ecx
        push ebx
        push edx
        call Note_Line
        add esp, 0x14
        popad
        jmp p_draw_line
    }
}


// In front of the game's own drawing functions.
// eax = rect, edx = x, ebx = y, ecx = font, stack = text, colours, 0 left 1 centre 2 right.
//____________________________________________________
static void* p_draw_text_continue = (void*)0x4184F2;
static void __declspec(naked) draw_text_hook(void) {
    __asm {
        pushad
        push dword ptr ss:[esp + 0x2C]
        push dword ptr ss:[esp + 0x2C]
        push dword ptr ss:[esp + 0x2C]
        push ecx
        push ebx
        push edx
        call Note_Text
        add esp, 0x18
        popad
        //re-insert original code
        push esi
        push edi
        push ebp
        sub esp, 4
        jmp p_draw_text_continue
    }
}


// Stack = rect, pictures, number, x, y.
//____________________________________________________
#define NOTE_SHAPE(name, continue_at, room) \
static void* p_##name = (void*)continue_at; \
static void __declspec(naked) name(void) { \
    __asm { pushad } \
    __asm { push dword ptr ss:[esp + 0x34] } \
    __asm { push dword ptr ss:[esp + 0x34] } \
    __asm { push dword ptr ss:[esp + 0x34] } \
    __asm { push dword ptr ss:[esp + 0x34] } \
    __asm { call Note_Shape } \
    __asm { add esp, 0x10 } \
    __asm { popad } \
    __asm { push ebp } \
    __asm { mov ebp, esp } \
    __asm { add esp, room } \
    __asm { jmp p_##name } \
}

NOTE_SHAPE(draw_shape_hook, 0x413060, -0x50)
NOTE_SHAPE(draw_mixed_noted, 0x4144E6, -0x50)
NOTE_SHAPE(draw_sized_hook, 0x414AA1, -0xF0)


// The same for pictures which are mixed with what is behind them.
//____________________________________________________
static void __declspec(naked) draw_mixed_hook(void) {
    __asm {
        pushad
        push dword ptr ss:[esp + 0x34]
        push dword ptr ss:[esp + 0x34]
        push dword ptr ss:[esp + 0x34]
        push dword ptr ss:[esp + 0x34]
        call Draw_Glass
        add esp, 0x10
        test eax, eax
        popad
        jz draw_it
        xor eax, eax
        ret
        draw_it:
        jmp draw_mixed_noted
    }
}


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
    Replace_Call(0x454CD5, p_draw_mixed, &cut_reticle);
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
    for (DWORD address : { 0x456899, 0x4568DB, 0x456912 })
        Replace_Call(address, p_draw_line, &cut_arrow);
    MemWrite16(0x456917, 0x858B, 0xE890);
    FuncWrite32(0x456919, 0x000278B4, (DWORD)&cut_heat_bar);
    Replace_Call(0x4569B7, p_draw_panel, &cut_target_shield);
    Replace_Call(0x456C23, p_draw_panel, &cut_target);
    Replace_Call(0x456FDC, p_draw_text, &cut_speed_text);

    MemWrite8(0x4184EC, 0x56, 0xE9);
    FuncWrite32(0x4184ED, 0xEC835557, (DWORD)&draw_text_hook);
    MemWrite8(0x41305A, 0x55, 0xE9);
    FuncWrite32(0x41305B, 0xC483EC8B, (DWORD)&draw_shape_hook);
    MemWrite8(0x4144E0, 0x55, 0xE9);
    FuncWrite32(0x4144E1, 0xC483EC8B, (DWORD)&draw_mixed_hook);
    MemWrite8(0x414A98, 0x55, 0xE9);
    FuncWrite32(0x414A99, 0xC481EC8B, (DWORD)&draw_sized_hook);
}
