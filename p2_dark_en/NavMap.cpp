#include "NavMap.h"

#include <d2d1.h>
#include <dwrite.h>
#include <algorithm>
#include <cmath>
#include <cwctype>
#include <memory>
#include <set>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

using std::max;
using std::min;
using std::string;
using std::vector;
using std::wstring;

namespace {

template <class T> void Release(T*& p) {
    if (p)
        p->Release();
    p = nullptr;
}

const int KIND_COUNT = 5;
const int GLOBE_SIZE = 128;
const float PI = 3.14159265f;

// The layout of the chart printed on the game's reference card: rows of point number, column.
const short chart_layout[][40]{
    { 32,3, 31,5, 30,6, 29,7, 28,8, 27,9, 26,10, 25,12, 0,14, 22,15, 23,16, 24,17, 6,18, -1 },
    { 62,0, 61,1, 66,3, 67,5, 169,9, 217,13, 21,14, 3,15, 20,16, 19,17, 50,18, -1 },
    { 1,1, 60,2, 74,3, 170,4, 53,5, 131,6, 129,7, 157,8, 156,9, 155,10, 220,11, 219,12, 218,13, 132,16, 44,17, 36,18, -1 },
    { 8,1, 97,2, 65,3, 69,4, 68,5, 130,6, 103,7, 104,8, 105,9, 101,10, 102,11, 52,13, 72,14, 51,15, 192,16, 193,17, 45,18, -1 },
    { 9,1, 96,2, 95,3, 93,4, 212,6, 98,7, 99,8, 100,9, 11,12, 10,13, 4,14, 171,15, 172,16, 46,17, 161,18, -1 },
    { 2,1, 148,2, 203,3, 205,4, 211,6, 210,7, 209,8, 153,9, 12,11, 18,13, 49,14, 48,15, 47,16, 168,17, 162,18, -1 },
    { 185,0, 33,1, 149,2, 204,4, 71,6, 59,7, 154,8, 174,9, 38,10, 7,11, 13,12, 17,13, 189,15, 188,16, 167,17, 163,18, -1 },
    { 186,0, 144,2, 34,3, 35,4, 54,6, 176,7, 175,8, 173,9, 37,10, 14,11, 15,12, 16,13, 190,15, 187,16, 166,17, 164,18, -1 },
    { 94,0, 43,1, 147,2, 80,3, 81,4, 42,6, 41,7, 40,8, 39,9, 146,11, 5,12, 143,13, 191,15, 165,18, -1 },
    { 91,0, 158,1, 177,2, 79,3, 78,4, 77,5, 122,7, 123,8, 124,9, 114,10, 115,11, 202,12, 142,13, 145,14, 150,15, 75,18, -1 },
    { 92,0, 159,1, 178,2, 179,3, 136,4, 137,5, 138,6, 120,7, 121,8, 111,9, 63,10, 73,11, 55,16, 56,17, 57,18, -1 },
    { 86,0, 160,1, 83,2, 82,3, 108,4, 107,5, 106,6, 76,7, 109,8, 110,9, 112,10, 200,11, 201,12, 197,13, 198,15, 135,16, 213,17, 90,18, -1 },
    { 87,0, 64,1, 84,2, 85,3, 117,4, 113,5, 116,9, 199,10, 195,11, 196,12, 133,15, 134,16, 214,17, 89,18, -1 },
    { 58,0, 70,1, 119,2, 118,3, 126,4, 125,5, 222,6, 223,7, 224,8, 225,9, 194,10, 216,15, 215,16, 139,17, 88,18, -1 },
    { 127,3, 128,4, 221,5, 184,6, 183,7, 182,8, 180,9, 181,10, 151,11, 152,12, 140,17, 141,18, -1 },
    { 208,0, 207,2, 206,13, -1 },
};
const int CHART_COLUMNS = 19, CHART_ROWS = 16;

enum LAYER { L_PLANETS, L_BASES, L_JUMPS, L_POINTS, L_NUMBERS, L_LINKS, L_GRID, L_STARS, L_MOTION, LAYER_COUNT };
const wchar_t* const layer_names[LAYER_COUNT]{ L"Planets", L"Bases", L"System jumps", L"Nav points", L"Numbers", L"Links", L"Grid", L"Stars", L"Motion" };
const wchar_t* const kind_names[KIND_COUNT]{ L"Nav point", L"Planet", L"Minor planet", L"Base", L"System jump" };

enum COLOUR { C_BACKGROUND, C_NEBULA, C_STAR, C_PANEL, C_BUTTON, C_EDGE, C_TEXT, C_MUTED, C_LINK, C_GRID, C_ROUTE, C_HERE, C_DESTINATION,
    C_PLANET, C_MINOR, C_BASE, C_JUMP, C_NAV, COLOUR_COUNT };
// The defaults follow the game's own space screens: teal and bronze bars, orange lights, blue line work.
const struct { const char* name; DWORD value; } colour_info[COLOUR_COUNT]{
    { "background", 0x02050A }, { "nebula", 0x12405A }, { "stars", 0xBFD4E6 }, { "panel", 0x07181E }, { "button", 0x0C4A55 }, { "edge", 0x1D8391 },
    { "text", 0xF4F7F7 }, { "muted", 0x8FB0B6 }, { "links", 0x3B6A8C }, { "grid", 0x1E4E70 }, { "route", 0xFF7A1C }, { "here", 0x67E07F },
    { "destination", 0xFFC83D }, { "planets", 0x58A6FF }, { "minor_planets", 0x8AA6C0 }, { "bases", 0xD8A640 }, { "jumps", 0xC79BFF }, { "points", 0x86A0B2 },
};
const COLOUR kind_colours[KIND_COUNT]{ C_NAV, C_PLANET, C_MINOR, C_BASE, C_JUMP };

struct VIEW {
    float x, y, z;              // the point looked at
    float distance, yaw, pitch;
};
const VIEW home_view{ 0, 0, 0, 112000, 0.6f, 0.42f };

struct SCREEN_POINT {
    float x, y, depth, radius;
    bool visible;
};

struct BUTTON {
    D2D1_RECT_F rect;
    int id;
};
enum BUTTON_ID { B_LAYER = 0, B_RESET = 100, B_CHART, B_CLOSE, B_ROUTE, B_SEARCH, B_HIT = 200, B_PANEL = 999 };

struct MAP {
    NAVMAP_DATA data;
    NavMap_Code code = nullptr;
    vector<std::pair<int, int>> links, jump_pairs;
    vector<D2D1_POINT_2F> chart;
    vector<SCREEN_POINT> screen;
    vector<int> path;           // from here to the destination
    vector<BUTTON> buttons;
    vector<int> hits;
    int hit = 0;
    wstring query, message;
    unsigned layers = 0xFFFFFFFF;
    VIEW view{}, goal{};
    bool is_moving = false;
    bool chart_on = false;
    float chart_part = 0;       // 0 = 3D, 1 = flat chart
    float chart_x = 0, chart_y = 0, chart_zoom = 1;
    int mouse_x = 0, mouse_y = 0, hover = -1;
    int drag = 0;               // 0 = none, 1 = left, 2 = right
    int drag_x = 0, drag_y = 0;
    float drag_length = 0;
    bool finished = false;
    float width = 0, height = 0, scale = 1, centre_x = 0, focus = 1;
    double last_time = -1, start_time = 0;
    D2D1_COLOR_F colours[COLOUR_COUNT]{};
    vector<float> stars;        // direction x, y, z and brightness
    vector<BYTE> globe_light;
    vector<int> globe_u, globe_v;

    ID2D1Factory* factory = nullptr;
    IDWriteFactory* write = nullptr;
    ID2D1RenderTarget* rt = nullptr;
    ID3D11Texture2D* target = nullptr;
    ID2D1SolidColorBrush* brush = nullptr;
    ID2D1StrokeStyle* dashes = nullptr;
    ID2D1Bitmap* nebula = nullptr;
    vector<ID2D1Bitmap*> globes;
    IDWriteTextFormat* formats[4]{};   // small, normal, strong, title

    int Count() const { return (int)data.points.size(); }
    bool On(LAYER layer) const { return layers >> layer & 1; }

    ~MAP() {
        Release_Target();
        for (auto& format : formats)
            Release(format);
        Release(dashes);
        Release(write);
        Release(factory);
    }
    void Release_Target() {
        for (auto& globe : globes)
            Release(globe);
        globes.clear();
        Release(nebula);
        Release(brush);
        Release(rt);
        target = nullptr;
    }
};

std::unique_ptr<MAP> map_;
#define M (*map_)


//_____________________________________________________
DWORD Read_Colour(const string& text, DWORD otherwise) {
    if (text.size() != 7 || text[0] != '#')
        return otherwise;
    char* end = nullptr;
    const DWORD value = strtoul(text.c_str() + 1, &end, 16);
    return *end ? otherwise : value;
}

string Setting(const char* name) {
    auto setting = M.data.settings.find(name);
    return setting == M.data.settings.end() ? string() : setting->second;
}

vector<int> Get_Path(int from, int to) {
    vector<int> path{ from };
    while (from != to && (int)path.size() <= M.Count()) {
        const int next = M.data.route[from * M.Count() + to];
        if (next >= M.Count() || next == from)
            break;
        path.push_back(from = next);
    }
    return path;
}

wstring Name(int i) {
    const wstring& name = M.data.points[i].name;
    return name.empty() ? L"Nav point " + std::to_wstring(i) : name;
}

wstring Lower(wstring text) {
    for (wchar_t& c : text)
        c = towlower(c);
    return text;
}

bool Is_Shown(int i) {
    static const LAYER layers[KIND_COUNT]{ L_POINTS, L_PLANETS, L_PLANETS, L_BASES, L_JUMPS };
    return i == M.data.here || i == M.data.destination || M.On(layers[(int)M.data.points[i].kind]);
}

void Move_To(const VIEW& goal) {
    M.goal = goal;
    M.is_moving = true;
}

void Look_At(int i) {
    const NAVMAP_POINT& p = M.data.points[i];
    VIEW view = M.is_moving ? M.goal : M.view;
    view.x = p.x;
    view.y = p.y;
    view.z = p.z;
    view.distance = min(view.distance, 36000.f);
    Move_To(view);
}

void Look_At_Path() {
    float low[3]{ 1e9f, 1e9f, 1e9f }, high[3]{ -1e9f, -1e9f, -1e9f };
    for (int i : M.path) {
        const float p[3]{ M.data.points[i].x, M.data.points[i].y, M.data.points[i].z };
        for (int k = 0; k < 3; k++) {
            low[k] = min(low[k], p[k]);
            high[k] = max(high[k], p[k]);
        }
    }
    VIEW view = M.view;
    view.x = (low[0] + high[0]) / 2;
    view.y = (low[1] + high[1]) / 2;
    view.z = (low[2] + high[2]) / 2;
    const float size = sqrtf((high[0] - low[0]) * (high[0] - low[0]) + (high[1] - low[1]) * (high[1] - low[1]) + (high[2] - low[2]) * (high[2] - low[2]));
    view.distance = max(16000.f, size * 1.3f);
    Move_To(view);
}

void Set_Destination(int i) {
    M.data.destination = i;
    M.path = Get_Path(M.data.here, i);
}

void Reset_View() {
    Move_To(home_view);
    M.chart_x = M.chart_y = 0;
    M.chart_zoom = 1;
}

// A number finds points starting with it, anything else finds names containing it.
void Search() {
    M.hits.clear();
    M.hit = 0;
    M.message.clear();
    const size_t first = M.query.find_first_not_of(L' ');
    if (first == wstring::npos)
        return;
    const wstring text = Lower(M.query.substr(first, M.query.find_last_not_of(L' ') - first + 1));
    vector<int> begins, contains;
    if (iswdigit(text[0])) {
        for (int i = 0; i < M.Count(); i++) {
            const wstring number = std::to_wstring(i);
            if (number == text)
                M.hits.push_back(i);
            else if (number.compare(0, text.size(), text) == 0)
                begins.push_back(i);
        }
    }
    for (int i = 0; i < M.Count(); i++) {
        const size_t at = M.data.points[i].name.empty() ? wstring::npos : Lower(M.data.points[i].name).find(text);
        if (at == 0)
            begins.push_back(i);
        else if (at != wstring::npos)
            contains.push_back(i);
    }
    M.hits.insert(M.hits.end(), begins.begin(), begins.end());
    M.hits.insert(M.hits.end(), contains.begin(), contains.end());
    if (M.hits.size() > 10)
        M.hits.resize(10);
}

void Choose_Hit(int k) {
    if (k < 0 || k >= (int)M.hits.size())
        return;
    const int i = M.hits[k];
    M.query.clear();
    Search();
    Set_Destination(i);
    Look_At(i);
}

void Get_Axes(float right[3], float up[3], float front[3]) {
    const float cy = cosf(M.view.yaw), sy = sinf(M.view.yaw), cp = cosf(M.view.pitch), sp = sinf(M.view.pitch);
    right[0] = cy;       right[1] = 0;   right[2] = -sy;
    up[0] = -sy * sp;    up[1] = cp;     up[2] = -cy * sp;
    front[0] = sy * cp;  front[1] = sp;  front[2] = cy * cp;
}

bool Project(float x, float y, float z, SCREEN_POINT& out) {
    float r[3], u[3], f[3];
    Get_Axes(r, u, f);
    x -= M.view.x;
    y -= M.view.y;
    z -= M.view.z;
    out.depth = M.view.distance - (x * f[0] + y * f[1] + z * f[2]);
    out.visible = out.depth > 900;
    if (!out.visible)
        return false;
    out.x = M.centre_x + (x * r[0] + y * r[1] + z * r[2]) * M.focus / out.depth;
    out.y = M.height / 2 - (x * u[0] + y * u[1] + z * u[2]) * M.focus / out.depth;
    return true;
}

// Strength of a point by distance: near ones are clear, far ones are dim.
float Fade(float depth) {
    return max(0.25f, min(1.f, 1.25f - (depth - M.view.distance + 30000) / 80000)) * (1 - M.chart_part) + M.chart_part;
}

D2D1_POINT_2F Chart_Position(int i) {
    const float left = 40 * M.scale, right = 2 * (M.centre_x) - left, top = 84 * M.scale, bottom = M.height - 96 * M.scale;
    const float x = left + (right - left) * (M.chart[i].x + 0.5f) / CHART_COLUMNS, y = top + (bottom - top) * (M.chart[i].y + 0.5f) / CHART_ROWS;
    return { M.centre_x + (x - M.centre_x + M.chart_x) * M.chart_zoom, M.height / 2 + (y - M.height / 2 + M.chart_y) * M.chart_zoom };
}


//---------------------------------- drawing ------------------------------------
ID2D1SolidColorBrush* Paint(COLOUR colour, float strength = 1) {
    M.brush->SetColor(M.colours[colour]);
    M.brush->SetOpacity(max(0.f, min(1.f, strength)));
    return M.brush;
}

float Text(const wstring& text, int format, float x, float y, COLOUR colour, float strength = 1, bool shadow = false, float max_width = 4000, bool measure_only = false) {
    IDWriteTextLayout* layout = nullptr;
    if (FAILED(M.write->CreateTextLayout(text.c_str(), (UINT32)text.size(), M.formats[format], max_width, 4000, &layout)))
        return 0;
    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    if (!measure_only) {
        if (shadow) {
            const float d = max(1.f, M.scale);
            M.rt->DrawTextLayout({ x + d, y + d }, layout, Paint(C_BACKGROUND, strength));
            M.rt->DrawTextLayout({ x - d, y }, layout, Paint(C_BACKGROUND, strength * 0.8f));
        }
        M.rt->DrawTextLayout({ x, y }, layout, Paint(colour, strength));
    }
    layout->Release();
    return max_width < 4000 ? metrics.height : metrics.widthIncludingTrailingWhitespace;
}

float Text_Width(const wstring& text, int format) {
    return Text(text, format, 0, 0, C_TEXT, 1, false, 4000, true);
}

void Panel(const D2D1_RECT_F& rect, float strength = 0.9f) {
    const D2D1_ROUNDED_RECT shape{ rect, 10 * M.scale, 10 * M.scale };
    M.rt->FillRoundedRectangle(shape, Paint(C_PANEL, strength));
    M.rt->DrawRoundedRectangle(shape, Paint(C_EDGE, 0.7f), 1.5f * M.scale);
    M.buttons.push_back({ rect, B_PANEL });
}

bool Is_Inside(const D2D1_RECT_F& r, int x, int y) {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

// Pill shaped, like the bars in the cockpit. Returns the right edge.
float Button(const wstring& text, float x, float y, int id, bool is_on, float* height = nullptr) {
    const float s = M.scale, h = 28 * s, w = Text_Width(text, 1) + 28 * s;
    const D2D1_RECT_F rect{ x, y, x + w, y + h };
    const D2D1_ROUNDED_RECT shape{ rect, h / 2, h / 2 };
    const bool is_hot = !M.drag && Is_Inside(rect, M.mouse_x, M.mouse_y);
    M.rt->FillRoundedRectangle(shape, Paint(is_on ? C_BUTTON : C_PANEL, 0.95f));
    M.rt->DrawRoundedRectangle(shape, Paint(is_hot ? C_TEXT : C_EDGE, is_on || is_hot ? 1.f : 0.45f), 1.5f * s);
    Text(text, 1, x + 14 * s, y + 5.5f * s, is_on || is_hot ? C_TEXT : C_MUTED);
    M.buttons.push_back({ rect, id });
    if (height)
        *height = h;
    return x + w;
}

void Line(float x1, float y1, float x2, float y2, COLOUR colour, float width, float strength, ID2D1StrokeStyle* style = nullptr) {
    M.rt->DrawLine({ x1, y1 }, { x2, y2 }, Paint(colour, strength), width * M.scale, style);
}

bool Create_Target(ID3D11Texture2D* target) {
    M.Release_Target();
    IDXGISurface* surface = nullptr;
    if (FAILED(target->QueryInterface(__uuidof(IDXGISurface), (void**)&surface)))
        return false;
    const D2D1_RENDER_TARGET_PROPERTIES properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
    HRESULT hr = M.factory->CreateDxgiSurfaceRenderTarget(surface, &properties, &M.rt);
    surface->Release();
    if (FAILED(hr) || FAILED(M.rt->CreateSolidColorBrush(D2D1::ColorF(0), &M.brush)))
        return false;
    M.rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

    const D2D1_SIZE_F size = M.rt->GetSize();
    M.width = size.width;
    M.height = size.height;
    M.scale = max(0.75f, min(M.height / 900, M.width / 1300));
    for (auto& format : M.formats)
        Release(format);
    const float sizes[]{ 11, 13.5f, 15.5f, 23 };
    const DWRITE_FONT_WEIGHT weights[]{ DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_WEIGHT_SEMI_BOLD };
    // Bahnschrift comes with Windows 10 and later. DirectWrite picks a standard font where it is missing.
    for (int i = 0; i < 4; i++)
        if (FAILED(M.write->CreateTextFormat(L"Bahnschrift", nullptr, weights[i], DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, sizes[i] * M.scale, L"en-us", &M.formats[i])))
            return false;

    // The nebula: a few layers of soft noise.
    const int W = 256, H = 144;
    vector<DWORD> pixels(W * H);
    auto noise = [](int x, int y, int seed) {
        unsigned n = x * 374761393u + y * 668265263u + seed * 974711u;
        n = (n ^ (n >> 13)) * 1274126177u;
        return ((n ^ (n >> 16)) & 0xFFFF) / 65535.f;
    };
    const D2D1_COLOR_F colour = M.colours[C_NEBULA];
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            float sum = 0, part = 0.5f;
            for (int octave = 0, step = 64; octave < 5; octave++, step /= 2, part /= 2) {
                const int cx = x / step, cy = y / step;
                float fx = (float)(x % step) / step, fy = (float)(y % step) / step;
                fx = fx * fx * (3 - 2 * fx);
                fy = fy * fy * (3 - 2 * fy);
                const float top = noise(cx, cy, octave) * (1 - fx) + noise(cx + 1, cy, octave) * fx;
                const float bottom = noise(cx, cy + 1, octave) * (1 - fx) + noise(cx + 1, cy + 1, octave) * fx;
                sum += (top * (1 - fy) + bottom * fy) * part;
            }
            const float a = max(0.f, sum - 0.42f) * 1.5f;
            const BYTE alpha = (BYTE)(min(a, 1.f) * 255);
            pixels[y * W + x] = (DWORD)alpha << 24 | (DWORD)(colour.r * alpha) << 16 | (DWORD)(colour.g * alpha) << 8 | (DWORD)(colour.b * alpha);
        }
    }
    const D2D1_BITMAP_PROPERTIES bitmap = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(M.rt->CreateBitmap({ (UINT32)W, (UINT32)H }, pixels.data(), W * 4, bitmap, &M.nebula)))
        return false;
    M.globes.assign(M.data.pictures.size(), nullptr);
    for (auto& globe : M.globes)
        if (FAILED(M.rt->CreateBitmap({ (UINT32)GLOBE_SIZE, (UINT32)GLOBE_SIZE }, bitmap, &globe)))
            return false;
    M.target = target;
    return true;
}

// Works out once which part of a planet's surface each globe pixel shows, and how it is lit.
void Prepare_Globe() {
    const int N = GLOBE_SIZE;
    M.globe_light.assign(N * N * 2, 0);
    M.globe_u.assign(N * N, 0);
    M.globe_v.assign(N * N, 0);
    for (int y = 0; y < N; y++) {
        for (int x = 0; x < N; x++) {
            const float px = (x + 0.5f) / N * 2 - 1, py = 1 - (y + 0.5f) / N * 2, d = px * px + py * py;
            const float edge = max(0.f, min(1.f, (1 - sqrtf(d)) * N / 2));
            if (edge <= 0)
                continue;
            const float pz = sqrtf(max(0.f, 1 - d));
            const float light = max(0.f, px * -0.5f + py * 0.5f + pz * 0.707f);
            const int k = y * N + x;
            M.globe_light[k * 2] = (BYTE)(min(1.f, 0.10f + light * 1.05f) * 255);
            M.globe_light[k * 2 + 1] = (BYTE)(edge * 255);
            M.globe_u[k] = (int)((atan2f(px, pz) / (2 * PI) + 0.5f) * 65536);
            M.globe_v[k] = (int)((0.5f - asinf(max(-1.f, min(1.f, py))) / PI) * 65535);
        }
    }
}

void Turn_Globes(float turn) {
    const int N = GLOBE_SIZE;
    vector<DWORD> pixels(N * N);
    for (size_t g = 0; g < M.globes.size(); g++) {
        const NAVMAP_PICTURE& picture = M.data.pictures[g];
        const int offset = (int)((turn - floorf(turn)) * 65536);
        for (int k = 0; k < N * N; k++) {
            const DWORD edge = M.globe_light[k * 2 + 1], light = M.globe_light[k * 2] * edge / 255;
            if (!edge) {
                pixels[k] = 0;
                continue;
            }
            const int u = (M.globe_u[k] + offset & 0xFFFF) * picture.width >> 16, v = M.globe_v[k] * picture.height >> 16;
            const DWORD c = picture.pixels[v * picture.width + u];
            pixels[k] = edge << 24 | (c >> 16 & 255) * light / 255 << 16 | (c >> 8 & 255) * light / 255 << 8 | (c & 255) * light / 255;
        }
        M.globes[g]->CopyFromMemory(nullptr, pixels.data(), N * 4);
    }
}

void Draw_Background() {
    M.rt->Clear(M.colours[C_BACKGROUND]);
    if (!M.On(L_STARS))
        return;
    const float shift_x = sinf(M.view.yaw) * 0.08f * M.width, shift_y = M.view.pitch * 0.06f * M.height;
    M.rt->DrawBitmap(M.nebula, { -0.15f * M.width + shift_x, -0.15f * M.height + shift_y, 1.15f * M.width + shift_x, 1.15f * M.height + shift_y }, 0.55f);
    float r[3], u[3], f[3];
    Get_Axes(r, u, f);
    for (size_t i = 0; i < M.stars.size(); i += 4) {
        const float* s = &M.stars[i];
        const float z = -(s[0] * f[0] + s[1] * f[1] + s[2] * f[2]);
        if (z < 0.2f)
            continue;
        const float x = M.width / 2 + (s[0] * r[0] + s[1] * r[1] + s[2] * r[2]) / z * M.focus, y = M.height / 2 - (s[0] * u[0] + s[1] * u[1] + s[2] * u[2]) / z * M.focus;
        const float size = (0.9f + 1.3f * s[3]) * M.scale;
        M.rt->FillRectangle({ x, y, x + size, y + size }, Paint(C_STAR, (0.28f + 0.7f * s[3]) * (1 - 0.6f * M.chart_part)));
    }
}

// Rings and spokes like the radar, with a drop line to each planet and base.
void Draw_Grid() {
    const float strength = (1 - M.chart_part) * min(1.f, fabsf(sinf(M.view.pitch)) * 3);
    if (!M.On(L_GRID) || strength <= 0.02f)
        return;
    const float size = 36000;
    const int SIDES = 96;
    SCREEN_POINT a, b;
    for (int ring = 1; ring <= 6; ring++) {
        const float radius = size * ring / 6;
        for (int i = 0; i < SIDES; i++) {
            const float t1 = 2 * PI * i / SIDES, t2 = 2 * PI * (i + 1) / SIDES;
            if (Project(cosf(t1) * radius, 0, sinf(t1) * radius, a) && Project(cosf(t2) * radius, 0, sinf(t2) * radius, b))
                Line(a.x, a.y, b.x, b.y, C_GRID, ring == 6 ? 1.6f : 1.f, strength * (ring == 6 ? 0.6f : 0.38f) * Fade((a.depth + b.depth) / 2));
        }
    }
    for (int i = 0; i < 8; i++) {
        const float t = 2 * PI * i / 8;
        for (int part = 1; part < 6; part++)
            if (Project(cosf(t) * size * part / 6, 0, sinf(t) * size * part / 6, a) && Project(cosf(t) * size * (part + 1) / 6, 0, sinf(t) * size * (part + 1) / 6, b))
                Line(a.x, a.y, b.x, b.y, C_GRID, 1, strength * 0.38f * Fade((a.depth + b.depth) / 2));
    }
    for (int i = 0; i < M.Count(); i++) {
        const NAVMAP_POINT& p = M.data.points[i];
        if ((p.kind == NAVMAP_KIND::nav && i != M.data.destination && i != M.data.here) || p.kind == NAVMAP_KIND::jump || !Is_Shown(i))
            continue;
        if (Project(p.x, p.y, p.z, a) && Project(p.x, 0, p.z, b)) {
            Line(a.x, a.y, b.x, b.y, C_GRID, 1, strength * 0.8f * Fade(a.depth));
            const float w = 4 * M.scale;
            M.rt->DrawEllipse({ { b.x, b.y }, w, w * max(0.15f, fabsf(sinf(M.view.pitch))) }, Paint(C_GRID, strength * 0.8f * Fade(b.depth)), M.scale);
        }
    }
}

void Link(int from, int to, COLOUR colour, float width, float strength, ID2D1StrokeStyle* style = nullptr) {
    const SCREEN_POINT &a = M.screen[from], &b = M.screen[to];
    if (a.visible && b.visible)
        Line(a.x, a.y, b.x, b.y, colour, width, strength * (Fade(a.depth) + Fade(b.depth)) / 2, style);
}

void Draw_Path(double seconds) {
    const vector<int>& path = M.path;
    static const float widths[]{ 13, 7, 2.6f }, strengths[]{ 0.10f, 0.22f, 1 };
    for (int pass = 0; pass < 3; pass++)
        for (size_t i = 1; i < path.size(); i++) {
            const SCREEN_POINT &a = M.screen[path[i - 1]], &b = M.screen[path[i]];
            if (a.visible && b.visible)
                Line(a.x, a.y, b.x, b.y, C_ROUTE, widths[pass], strengths[pass]);
        }
    if (!M.On(L_MOTION) || path.size() < 2)
        return;
    // Lights running along the route, in the direction of travel.
    for (double at = fmod(seconds * 1.6, 3.0); at < path.size() - 1; at += 3) {
        const int i = (int)at;
        const float t = (float)(at - i);
        const SCREEN_POINT &a = M.screen[path[i]], &b = M.screen[path[i + 1]];
        if (!a.visible || !b.visible)
            continue;
        const D2D1_POINT_2F p{ a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t };
        M.rt->FillEllipse({ p, 7 * M.scale, 7 * M.scale }, Paint(C_ROUTE, 0.35f));
        M.rt->FillEllipse({ p, 3 * M.scale, 3 * M.scale }, Paint(C_TEXT, 0.95f));
    }
}

void Draw_Points(double seconds) {
    static const float radii[KIND_COUNT]{ 2.6f, 11, 8, 5.5f, 5.5f };
    std::set<int> on_path(M.path.begin(), M.path.end());
    vector<int> order;
    for (int i = 0; i < M.Count(); i++)
        if (M.screen[i].visible && Is_Shown(i))
            order.push_back(i);
    std::sort(order.begin(), order.end(), [](int a, int b) { return M.screen[a].depth > M.screen[b].depth; });
    for (int i : order) {
        SCREEN_POINT& s = M.screen[i];
        const NAVMAP_KIND kind = M.data.points[i].kind;
        const float zoom = max(0.55f, min(3.2f, 75000 / s.depth)) * (1 - M.chart_part) + max(0.8f, min(2.f, M.chart_zoom)) * M.chart_part;
        const float r = s.radius = radii[(int)kind] * zoom * M.scale, strength = on_path.count(i) ? 1.f : Fade(s.depth);
        const COLOUR colour = on_path.count(i) && kind == NAVMAP_KIND::nav ? C_ROUTE : kind_colours[(int)kind];
        const int picture = M.data.points[i].picture;
        if (picture >= 0) {
            M.rt->FillEllipse({ { s.x, s.y }, r * 1.35f, r * 1.35f }, Paint(colour, 0.10f * strength));
            M.rt->FillEllipse({ { s.x, s.y }, r * 1.15f, r * 1.15f }, Paint(colour, 0.16f * strength));
            M.rt->FillEllipse({ { s.x, s.y }, r, r }, Paint(C_BACKGROUND));
            M.rt->DrawBitmap(M.globes[picture], { s.x - r, s.y - r, s.x + r, s.y + r }, max(0.5f, strength));
        }
        else if (kind == NAVMAP_KIND::base) {
            const D2D1_RECT_F box{ s.x - r * 0.8f, s.y - r * 0.8f, s.x + r * 0.8f, s.y + r * 0.8f };
            M.rt->FillRectangle(box, Paint(C_BACKGROUND));
            M.rt->FillRectangle(box, Paint(colour, 0.45f * strength));
            M.rt->DrawRectangle(box, Paint(colour, strength), 1.5f * M.scale);
        }
        else if (kind == NAVMAP_KIND::jump) {
            const D2D1_POINT_2F p[4]{ { s.x, s.y - r }, { s.x + r, s.y }, { s.x, s.y + r }, { s.x - r, s.y } };
            for (int k = 0; k < 4; k++)
                M.rt->DrawLine(p[k], p[(k + 1) % 4], Paint(colour, strength), 1.8f * M.scale);
            M.rt->FillEllipse({ { s.x, s.y }, r * 0.35f, r * 0.35f }, Paint(colour, strength));
        }
        else
            M.rt->FillEllipse({ { s.x, s.y }, r, r }, Paint(colour, strength));
        if (i == M.data.here || i == M.data.destination || i == M.hover) {
            const float pulse = i == M.data.destination && M.On(L_MOTION) ? 2 * sinf((float)fmod(seconds, 2.0) * PI) : 0;
            const float ring = r + (6 + pulse) * M.scale;
            M.rt->DrawEllipse({ { s.x, s.y }, ring, ring }, Paint(i == M.data.here ? C_HERE : i == M.data.destination ? C_DESTINATION : C_TEXT), 2 * M.scale);
        }
    }

    // Names, the most important first. A name which would cover another is left out.
    auto rank = [&](int i) {
        const NAVMAP_KIND kind = M.data.points[i].kind;
        if (i == M.data.here || i == M.data.destination)
            return 0;
        if (i == M.hover)
            return 1;
        return kind == NAVMAP_KIND::planet ? 2 : kind == NAVMAP_KIND::nav ? (on_path.count(i) ? 4 : 6) : kind == NAVMAP_KIND::jump ? 5 : 3;
    };
    std::sort(order.begin(), order.end(), [&](int a, int b) { return rank(a) != rank(b) ? rank(a) < rank(b) : M.screen[a].depth < M.screen[b].depth; });
    vector<D2D1_RECT_F> taken;
    const bool all_numbers = M.view.distance < 60000 || M.chart_part > 0.5f;
    for (int i : order) {
        const SCREEN_POINT& s = M.screen[i];
        const NAVMAP_POINT& p = M.data.points[i];
        const bool is_big = i == M.data.here || i == M.data.destination || i == M.hover;
        if (p.name.empty() && !is_big && !(M.On(L_NUMBERS) && (all_numbers || on_path.count(i))))
            continue;
        wstring text = p.name;
        if (text.empty() || M.On(L_NUMBERS) || is_big)
            text += (text.empty() ? L"" : L"  ") + std::to_wstring(i);
        if (i == M.data.here)
            text += L"  you are here";
        const int format = is_big ? 2 : p.name.empty() ? 0 : 1;
        const float w = Text_Width(text, format), h = (format == 2 ? 19 : format == 1 ? 16 : 13) * M.scale;
        float x = s.x + s.radius + 7 * M.scale, y = s.y - h / 2;
        if (M.chart_part > 0.5f) {      // under the point, as on the printed chart
            x = s.x - w / 2;
            y = s.y + s.radius + 2 * M.scale;
        }
        if (x > M.width || y < -h || y > M.height || x + w < 0)
            continue;
        const D2D1_RECT_F box{ x - 2, y, x + w + 2, y + h };
        if (!is_big && std::any_of(taken.begin(), taken.end(), [&](const D2D1_RECT_F& o) { return box.left < o.right && box.right > o.left && box.top < o.bottom && box.bottom > o.top; }))
            continue;
        taken.push_back(box);
        Text(text, format, x, y, i == M.data.here ? C_HERE : i == M.data.destination ? C_DESTINATION : p.name.empty() && !is_big ? C_MUTED : C_TEXT, is_big ? 1.f : max(0.5f, Fade(s.depth)), true);
    }
}

void Draw_Search(double seconds) {
    const float s = M.scale, x = 16 * s, y = 16 * s, w = 320 * s, h = 42 * s;
    const D2D1_RECT_F box{ x, y, x + w, y + h };
    const D2D1_ROUNDED_RECT shape{ box, h / 2, h / 2 };
    M.rt->FillRoundedRectangle(shape, Paint(C_PANEL, 0.95f));
    M.rt->DrawRoundedRectangle(shape, Paint(C_EDGE, M.query.empty() ? 0.7f : 1.f), 2 * s);
    M.buttons.push_back({ box, B_SEARCH });
    const float text_x = x + 18 * s, text_y = y + 11 * s;
    const float end = M.query.empty() ? 0 : Text(M.query, 2, text_x, text_y, C_TEXT);
    if (M.query.empty())
        Text(M.message.empty() ? L"Type a name or number, such as 93" : M.message, 1, text_x + 6 * s, text_y + 1.5f * s, C_MUTED);
    if (fmod(seconds, 1.0) < 0.55)
        Line(text_x + end + 2 * s, y + 11 * s, text_x + end + 2 * s, y + h - 11 * s, C_TEXT, 1.6f, 1);
    if (M.query.empty())
        return;
    const float row = 30 * s, top = y + h + 6 * s;
    const int rows = max(1, (int)M.hits.size());
    Panel({ x, top, x + w, top + rows * row + 12 * s }, 0.95f);
    if (M.hits.empty())
        Text(L"No match", 1, text_x, top + 13 * s, C_MUTED);
    for (int k = 0; k < (int)M.hits.size(); k++) {
        const D2D1_RECT_F line{ x + 6 * s, top + 6 * s + k * row, x + w - 6 * s, top + 6 * s + (k + 1) * row };
        const int i = M.hits[k];
        if (Is_Inside(line, M.mouse_x, M.mouse_y) && !M.drag)
            M.hit = k;
        if (k == M.hit)
            M.rt->FillRoundedRectangle({ line, row / 2, row / 2 }, Paint(C_BUTTON));
        Text(Name(i), 1, text_x, line.top + 6.5f * s, C_TEXT);
        if (!M.data.points[i].name.empty()) {
            const wstring kind = wstring(kind_names[(int)M.data.points[i].kind]) + L"  " + std::to_wstring(i);
            Text(kind, 1, line.right - 12 * s - Text_Width(kind, 1), line.top + 6.5f * s, C_MUTED);
        }
        M.buttons.push_back({ line, B_HIT + k });
    }
}

void Draw_Info() {
    const float s = M.scale, w = 290 * s, x = M.width - w - 16 * s, y = 16 * s, inner = w - 32 * s;
    const int to = M.data.destination;
    const NAVMAP_POINT& p = M.data.points[to];
    const size_t jumps = M.path.size() - 1;
    const bool is_reached = M.path.back() == to;
    wstring links;
    for (auto& link : M.links)
        if (link.first == to || link.second == to)
            links += (links.empty() ? L"" : L", ") + Name(link.first == to ? link.second : link.first);
    wstring stops;
    int hidden = 0;
    for (size_t i = 0; i < M.path.size(); i++) {
        const NAVMAP_POINT& stop = M.data.points[M.path[i]];
        if (M.path.size() > 24 && stop.name.empty() && i > 6 && i + 6 < M.path.size()) {
            hidden++;
            continue;
        }
        if (hidden) {
            stops += L"  >  " + std::to_wstring(hidden) + L" more";
            hidden = 0;
        }
        stops += (i ? L"  >  " : L"") + (stop.name.empty() ? std::to_wstring(M.path[i]) : stop.name);
    }
    const wstring kind = wstring(kind_names[(int)p.kind]) + L", number " + std::to_wstring(to);
    const wstring length = to == M.data.here ? L"You are here" : !is_reached ? L"No route from " + Name(M.data.here) :
        std::to_wstring(jumps) + (jumps == 1 ? L" jump from " : L" jumps from ") + Name(M.data.here);
    int system_jumps = 0;
    for (size_t i = 1; i < M.path.size(); i++)
        for (auto& pair : M.jump_pairs)
            system_jumps += (pair.first == M.path[i - 1] && pair.second == M.path[i]) || (pair.second == M.path[i - 1] && pair.first == M.path[i]);
    wstring through = system_jumps ? L"Uses " + std::to_wstring(system_jumps) + (system_jumps == 1 ? L" system jump" : L" system jumps") + L", " + std::to_wstring(system_jumps * 200) + L" credits" : L"";
    const float through_height = system_jumps ? 22 * s : 0;
    const float links_height = Text(L"Linked to: " + links, 1, 0, 0, C_MUTED, 1, false, inner, true), stops_height = Text(stops, 1, 0, 0, C_MUTED, 1, false, inner, true);
    Panel({ x, y, x + w, y + 160 * s + through_height + links_height + stops_height });

    // Title bar in two halves, like the speed bar in the cockpit.
    const D2D1_RECT_F title{ x + 8 * s, y + 8 * s, x + w - 8 * s, y + 46 * s };
    M.rt->FillRoundedRectangle({ title, 19 * s, 19 * s }, Paint(C_BUTTON));
    M.rt->DrawRoundedRectangle({ title, 19 * s, 19 * s }, Paint(C_EDGE), 1.5f * s);
    float at = y + 13 * s;
    Text(Name(to), Text_Width(Name(to), 3) < inner - 16 * s ? 3 : 2, x + 24 * s, at, C_TEXT);
    at = y + 58 * s;
    Text(kind, 1, x + 18 * s, at, C_MUTED);
    Text(length, 2, x + 18 * s, at += 22 * s, C_DESTINATION);
    if (system_jumps)
        Text(through, 1, x + 18 * s, (at += through_height) + 4 * s, C_JUMP);
    Text(L"Linked to: " + links, 1, x + 18 * s, at += 28 * s, C_MUTED, 1, false, inner);
    Text(stops, 1, x + 18 * s, at += links_height + 10 * s, C_TEXT, 0.85f, false, inner);
    Button(L"Show route", x + 16 * s, at + stops_height + 8 * s, B_ROUTE, false);
}

void Draw_Bar() {
    const float s = M.scale;
    // Lay the buttons out from the bottom left, on a second row if they do not fit.
    float x = 16 * s, y = M.height - 44 * s;
    const float limit = M.width - 16 * s;
    x = Button(L"Close  Esc", x, y, B_CLOSE, true) + 8 * s;
    x = Button(L"Flat chart  Tab", x, y, B_CHART, M.chart_on) + 8 * s;
    x = Button(L"Reset view  Home", x, y, B_RESET, false) + 8 * s;
    const wstring help = L"Drag: turn     Right-drag: move     Wheel: zoom     Click: set course";
    const float help_width = Text_Width(help, 1);
    if (x + help_width + 20 * s < limit)
        Text(help, 1, limit - help_width, y + 5.5f * s, C_MUTED, 0.9f, true);
    x = 16 * s;
    y -= 36 * s;
    for (int i = 0; i < LAYER_COUNT; i++)
        x = Button(layer_names[i], x, y, B_LAYER + i, M.On((LAYER)i)) + 6 * s;
}

int Find_Button(int x, int y) {
    for (auto button = M.buttons.rbegin(); button != M.buttons.rend(); ++button)
        if (Is_Inside(button->rect, x, y))
            return button->id;
    return -1;
}

int Find_Point(int x, int y) {
    int best = -1;
    float nearest = 18 * M.scale * 18 * M.scale;
    for (int i = 0; i < (int)M.screen.size(); i++) {
        const SCREEN_POINT& s = M.screen[i];
        const float d = (s.x - x) * (s.x - x) + (s.y - y) * (s.y - y);
        if (s.visible && Is_Shown(i) && d < max(nearest, best < 0 ? s.radius * s.radius : 0.f)) {
            nearest = d;
            best = i;
        }
    }
    return best;
}

void Zoom(float amount, int x, int y) {
    if (M.chart_on) {
        const float old = M.chart_zoom;
        M.chart_zoom = max(0.8f, min(5.f, old * expf(-amount)));
        const float change = 1 / M.chart_zoom - 1 / old;
        M.chart_x += (x - M.centre_x) * change;
        M.chart_y += (y - M.height / 2) * change;
        return;
    }
    VIEW view = M.is_moving ? M.goal : M.view;
    const float old = view.distance;
    view.distance = max(5000.f, min(190000.f, old * expf(amount)));
    float r[3], u[3], f[3];
    Get_Axes(r, u, f);
    const float part = (old - view.distance) / M.focus, dx = x - M.centre_x, dy = y - M.height / 2;
    view.x += (dx * r[0] - dy * u[0]) * part;
    view.y += (dx * r[1] - dy * u[1]) * part;
    view.z += (dx * r[2] - dy * u[2]) * part;
    Move_To(view);
}

void Press(int id) {
    if (id >= B_LAYER && id < B_LAYER + LAYER_COUNT)
        M.layers ^= 1u << id;
    else if (id >= B_HIT && id < B_HIT + (int)M.hits.size())
        Choose_Hit(id - B_HIT);
    else if (id == B_RESET)
        Reset_View();
    else if (id == B_CHART)
        M.chart_on = !M.chart_on;
    else if (id == B_CLOSE)
        M.finished = true;
    else if (id == B_ROUTE)
        Look_At_Path();
}

void Key(int key) {
    const float middle_x = M.centre_x, middle_y = M.height / 2;
    switch (key) {
    case VK_ESCAPE:
        if (M.query.empty())
            M.finished = true;
        M.query.clear();
        Search();
        return;
    case VK_BACK:
        if (!M.query.empty())
            M.query.pop_back();
        Search();
        return;
    case VK_RETURN: {
        if (!M.hits.empty())
            return Choose_Hit(M.hit);
        string text;
        for (wchar_t c : M.query)
            text += (char)c;
        if (!text.empty() && M.code && M.code(text.c_str())) {
            M.query.clear();
            Search();
            M.message = L"Code accepted";
        }
        return;
    }
    case VK_TAB:
        return Press(B_CHART);
    case VK_HOME:
        return Reset_View();
    case VK_DOWN:
    case VK_UP:
        if (!M.hits.empty())
            M.hit = (M.hit + (key == VK_DOWN ? 1 : (int)M.hits.size() - 1)) % (int)M.hits.size();
        return;
    case VK_ADD:
    case VK_OEM_PLUS:
        return Zoom(-0.25f, (int)middle_x, (int)middle_y);
    case VK_SUBTRACT:
    case VK_OEM_MINUS:
        return Zoom(0.25f, (int)middle_x, (int)middle_y);
    }
    if (key >= VK_NUMPAD0 && key <= VK_NUMPAD9)
        key = '0' + key - VK_NUMPAD0;
    if (((key >= '0' && key <= '9') || (key >= 'A' && key <= 'Z') || (key == VK_SPACE && !M.query.empty())) && M.query.size() < 24) {
        M.query += (wchar_t)key;
        Search();
    }
}

} // namespace


//__________________________________________________________
bool NavMap_Open(NAVMAP_DATA&& data, NavMap_Code code) {

    NavMap_Close();
    const int count = (int)data.points.size();
    if (count < 1 || count > 255 || !data.route || data.here < 0 || data.here >= count || data.destination < 0 || data.destination >= count)
        return false;
    for (NAVMAP_PICTURE& picture : data.pictures)
        if (picture.width < 1 || picture.height < 1 || picture.pixels.size() != (size_t)picture.width * picture.height)
            return false;
    map_ = std::make_unique<MAP>();
    M.data = std::move(data);
    M.code = code;
    for (NAVMAP_POINT& point : M.data.points)
        if (point.picture >= (int)M.data.pictures.size())
            point.picture = -1;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &M.factory)) ||
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&M.write)) ||
        FAILED(M.factory->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_MITER, 10, D2D1_DASH_STYLE_DASH), nullptr, 0, &M.dashes))) {
        NavMap_Close();
        return false;
    }

    for (int i = 0; i < COLOUR_COUNT; i++)
        M.colours[i] = D2D1::ColorF(Read_Colour(Setting((string("colour_") + colour_info[i].name).c_str()), colour_info[i].value));
    M.layers = M.data.layers;
    if (M.layers == 0xFFFFFFFF) {
        if (Setting("grid") == "false")
            M.layers &= ~(1u << L_GRID);
        if (Setting("stars") == "false")
            M.layers &= ~(1u << L_STARS);
        if (Setting("motion") == "false")
            M.layers &= ~(1u << L_MOTION);
    }
    for (int a = 0; a < count; a++)
        for (int b = a + 1; b < count; b++)
            if ((M.data.links ? M.data.links : M.data.route)[a * count + b] == b)
                M.links.push_back({ a, b });
    // "System Jump 1a" and "System Jump 1b" belong together.
    for (int a = 0; a < count; a++)
        for (int b = 0; b < count; b++) {
            const wstring &n = M.data.points[a].name, &m = M.data.points[b].name;
            if (M.data.points[a].kind == NAVMAP_KIND::jump && M.data.points[b].kind == NAVMAP_KIND::jump && n.size() == m.size() && !n.empty() &&
                n.compare(0, n.size() - 1, m, 0, m.size() - 1) == 0 && towlower(n.back()) == 'a' && towlower(m.back()) == 'b')
                M.jump_pairs.push_back({ a, b });
        }
    M.chart.assign(count, { 0, 0 });
    for (int row = 0; row < CHART_ROWS; row++)
        for (int k = 0; chart_layout[row][k] >= 0; k += 2)
            if (chart_layout[row][k] < count)
                M.chart[chart_layout[row][k]] = { (float)chart_layout[row][k + 1], (float)row };
    unsigned seed = 1996;
    auto random = [&seed] {
        seed = seed * 214013 + 2531011;
        return (seed >> 16 & 0x7FFF) / 32767.f;
    };
    for (int i = 0; i < 2400; i++) {
        const float z = random() * 2 - 1, t = random() * 2 * PI, r = sqrtf(1 - z * z), light = random();
        M.stars.insert(M.stars.end(), { r * cosf(t), z, r * sinf(t), light * light * light });
    }
    Prepare_Globe();
    M.screen.resize(count);
    M.chart_on = M.data.chart;
    M.chart_part = M.chart_on ? 1.f : 0.f;
    M.view = home_view;
    if (M.On(L_MOTION)) {               // a short zoom in at the start
        M.view.distance *= 1.7f;
        M.view.yaw -= 0.35f;
    }
    Move_To(home_view);
    Set_Destination(M.data.destination);
    return true;
}


//___________________
void NavMap_Release_Target() {
    if (map_)
        M.Release_Target();
}


//___________________
void NavMap_Close() {
    map_.reset();
}


//_______________________________
void NavMap_Mouse(int x, int y) {

    if (!map_)
        return;
    const int dx = x - M.mouse_x, dy = y - M.mouse_y;
    M.mouse_x = x;
    M.mouse_y = y;
    if (!M.drag || (!dx && !dy))
        return;
    M.drag_length += (float)(abs(dx) + abs(dy));
    if (M.drag_length < 5 * M.scale)
        return;
    if (M.chart_on) {
        M.chart_x += dx / M.chart_zoom;
        M.chart_y += dy / M.chart_zoom;
        return;
    }
    M.is_moving = false;
    if (M.drag == 1) {
        M.view.yaw -= dx * 0.006f / M.scale;
        M.view.pitch = max(-1.55f, min(1.55f, M.view.pitch + dy * 0.006f / M.scale));
    }
    else {
        float r[3], u[3], f[3];
        Get_Axes(r, u, f);
        const float part = M.view.distance / M.focus;
        M.view.x += (-dx * r[0] + dy * u[0]) * part;
        M.view.y += (-dx * r[1] + dy * u[1]) * part;
        M.view.z += (-dx * r[2] + dy * u[2]) * part;
    }
}


//________________________________________________________________
void NavMap_Event(NAVMAP_EVENT type, int value, int x, int y) {

    if (!map_)
        return;
    if (type != NAVMAP_EVENT::key)
        NavMap_Mouse(x, y);
    switch (type) {
    case NAVMAP_EVENT::left_down:
    case NAVMAP_EVENT::right_down: {
        const int id = Find_Button(x, y);
        if (id >= 0) {
            if (type == NAVMAP_EVENT::left_down)
                Press(id);
            return;
        }
        M.drag = type == NAVMAP_EVENT::left_down ? 1 : 2;
        M.drag_length = 0;
        return;
    }
    case NAVMAP_EVENT::left_up:
    case NAVMAP_EVENT::right_up:
        if (M.drag == 1 && type == NAVMAP_EVENT::left_up && M.drag_length < 5 * M.scale) {
            const int i = Find_Point(x, y);
            if (i >= 0)
                Set_Destination(i);
        }
        M.drag = 0;
        return;
    case NAVMAP_EVENT::wheel:
        Zoom(-value / 120.f * 0.16f, x, y);
        return;
    case NAVMAP_EVENT::key:
        Key(value);
        return;
    }
}


//___________________________________________________________
bool NavMap_Draw(ID3D11Texture2D* target, double seconds) {

    if (!map_ || !target)
        return false;
    if (target != M.target && !Create_Target(target))
        return false;

    const float passed = M.last_time < 0 ? 0.f : (float)max(0.0, min(0.1, seconds - M.last_time));
    M.last_time = seconds;
    M.centre_x = M.width > 1000 * M.scale ? (M.width - 306 * M.scale) / 2 : M.width / 2;
    M.focus = min(M.width, M.height) * 1.15f;
    const float ease = 1 - expf(-passed * 7);
    if (M.is_moving) {
        float* now = &M.view.x;
        const float* goal = &M.goal.x;
        float left = 0;
        for (int i = 0; i < 6; i++) {
            const float change = goal[i] - now[i];
            now[i] += change * ease;
            left = max(left, fabsf(change) / (i < 4 ? 30.f : 0.002f));
        }
        if (left < 1) {
            M.view = M.goal;
            M.is_moving = false;
        }
    }
    M.chart_part += ((M.chart_on ? 1.f : 0.f) - M.chart_part) * ease;
    if (fabsf(M.chart_part - (M.chart_on ? 1.f : 0.f)) < 0.002f)
        M.chart_part = M.chart_on ? 1.f : 0.f;

    for (int i = 0; i < M.Count(); i++) {
        const NAVMAP_POINT& p = M.data.points[i];
        SCREEN_POINT& s = M.screen[i];
        Project(p.x, p.y, p.z, s);
        if (M.chart_part > 0) {
            const D2D1_POINT_2F flat = Chart_Position(i);
            if (!s.visible) {
                s.x = flat.x;
                s.y = flat.y;
                s.depth = M.view.distance;
                s.visible = M.chart_part > 0.5f;
            }
            s.x += (flat.x - s.x) * M.chart_part;
            s.y += (flat.y - s.y) * M.chart_part;
        }
    }
    M.hover = M.drag || Find_Button(M.mouse_x, M.mouse_y) >= 0 ? -1 : Find_Point(M.mouse_x, M.mouse_y);
    Turn_Globes(M.On(L_MOTION) ? (float)fmod(seconds / 60, 1.0) : 0);

    M.buttons.clear();
    M.rt->BeginDraw();
    M.rt->SetTransform(D2D1::Matrix3x2F::Identity());
    Draw_Background();
    Draw_Grid();
    if (M.On(L_LINKS))
        for (auto& link : M.links)
            if (Is_Shown(link.first) && Is_Shown(link.second))
                Link(link.first, link.second, C_LINK, 1.1f, 0.6f);
    if (M.On(L_JUMPS))
        for (auto& pair : M.jump_pairs)
            Link(pair.first, pair.second, C_JUMP, 1.2f, 0.35f, M.dashes);
    Draw_Path(seconds);
    Draw_Points(seconds);
    Draw_Info();
    Draw_Bar();
    Draw_Search(seconds);

    // The mouse pointer
    const float s = M.scale, x = (float)M.mouse_x, y = (float)M.mouse_y;
    ID2D1PathGeometry* arrow = nullptr;
    ID2D1GeometrySink* sink = nullptr;
    if (SUCCEEDED(M.factory->CreatePathGeometry(&arrow)) && SUCCEEDED(arrow->Open(&sink))) {
        sink->BeginFigure({ x, y }, D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine({ x + 15 * s, y + 8 * s });
        sink->AddLine({ x + 7.5f * s, y + 9.5f * s });
        sink->AddLine({ x + 4 * s, y + 17 * s });
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        sink->Close();
        M.rt->FillGeometry(arrow, Paint(C_TEXT));
        M.rt->DrawGeometry(arrow, Paint(C_BACKGROUND), 1.2f * s);
    }
    Release(sink);
    Release(arrow);
    return SUCCEEDED(M.rt->EndDraw());
}

bool NavMap_Is_Finished() {
    return !map_ || M.finished;
}

int NavMap_Destination() {
    return map_ ? M.data.destination : -1;
}

unsigned NavMap_Layers() {
    return map_ ? M.layers & (1u << LAYER_COUNT) - 1 : 0xFFFFFFFF;
}

bool NavMap_Is_Chart() {
    return map_ && M.chart_on;
}
