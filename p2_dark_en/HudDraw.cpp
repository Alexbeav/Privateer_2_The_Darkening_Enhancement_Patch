#include <windows.h>
#include <d3d11.h>
#include <d2d1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <algorithm>
#include <cmath>
#include "HudDraw.h"
#include "ModPack.h"
#include "P2Script.h"
#include <wrl/client.h>
#include <wincodec.h>
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

using std::string;
using std::vector;
using std::wstring;

namespace {

const float PI = 3.14159265f;
const int GROWTH = 4;
const float HEADER_CAPS = 7, HEADER_TOP = 4, SMALL_CAPS = 5, SMALL_TOP = 3;     // height of the letters, and where they start

enum COLOUR { C_PANEL, C_EDGE, C_GOLD, C_GOLD_EDGE, C_HEADER, C_TEXT, C_LINE, C_SHIELD, C_ARMOUR, C_GOOD, C_WARN, C_BAD, COLOUR_COUNT };
const struct { const char* name; UINT32 classic, minimal; } colour_info[COLOUR_COUNT]{
    { "panel", 0x07404B, 0x0B1418 }, { "edge", 0x1D8391, 0x5C7C86 }, { "gold", 0x4A390C, 0x0B1418 }, { "gold_edge", 0x8A6A18, 0x5C7C86 },
    { "header", 0xFFF1D2, 0x9FB4BB }, { "text", 0xD2D8D8, 0xEAF1F3 }, { "line", 0x2F7F9C, 0x8FC7D6 }, { "shield", 0x2BA6B8, 0x7FD4E6 },
    { "armour", 0xD9B023, 0xE9EEF0 }, { "good", 0x58C23A, 0xBFE3EA }, { "warn", 0xFF8A1E, 0xFFB454 }, { "bad", 0xE03A2C, 0xFF5A4A },
};

typedef vector<vector<D2D1_POINT_2F>> LINES;

template <class T> void Release(T*& p) {
    if (p)
        p->Release();
    p = nullptr;
}

struct SHARP {
    HUD_GET_PICTURE get_picture;
    std::map<int, wstring> cockpits;
    P2Script::Program instruments;
    ID2D1Bitmap* canopy = nullptr;
    int active_ship = 0;
    bool is_minimal = false;
    D2D1_COLOR_F colours[COLOUR_COUNT]{};
    ID2D1Factory* factory = nullptr;
    IDWriteFactory* write = nullptr;
    IDWriteTextFormat* fonts[2]{};
    float cap_part = 0.7f;              // height of the capitals for a font of size 1
    ID2D1StrokeStyle* round = nullptr;
    // These go with the picture drawn to.
    ID3D11Texture2D* target = nullptr;
    ID2D1RenderTarget* screen = nullptr;
    ID2D1BitmapRenderTarget* rt = nullptr;
    ID2D1SolidColorBrush* brushes[2]{};
    int brush = 0;
    std::map<int, ID2D1Bitmap*> bitmaps;
    std::map<int, LINES> wires;
    std::map<int, HUD_PIXELS> pictures;
    vector<BYTE> photo;                 // what the bitmap of the photo shows
    BYTE palette[768]{};
    int palette_sum = 0;
    float fade = 1;
    int drawn = -1;
    float left = 0, unit = 1;
} H;

ID2D1SolidColorBrush* Paint(D2D1_COLOR_F colour, float strength = 1) {
    colour.a = strength;
    // Two in turn, as a shape needs one for its inside and one for its edge.
    ID2D1SolidColorBrush* brush = H.brushes[H.brush ^= 1];
    brush->SetColor(colour);
    return brush;
}

ID2D1SolidColorBrush* Paint(COLOUR colour, float strength = 1) { return Paint(H.colours[colour], strength); }

D2D1_COLOR_F Mix(D2D1_COLOR_F a, D2D1_COLOR_F b, float t) {
    return { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1 };
}

D2D1_COLOR_F Palette(int i) { return { H.palette[i * 3] / 255.f, H.palette[i * 3 + 1] / 255.f, H.palette[i * 3 + 2] / 255.f, 1 }; }

void Line(float x1, float y1, float x2, float y2, COLOUR colour, float width, float strength = 1) {
    H.rt->DrawLine({ x1, y1 }, { x2, y2 }, Paint(colour, strength), width, H.round);
}

void Box(float x1, float y1, float x2, float y2, COLOUR colour, float strength = 1) {
    if (x2 > x1)
        H.rt->FillRectangle({ x1, y1, x2, y2 }, Paint(colour, strength));
}

void Shape(const D2D1_POINT_2F* points, int count, ID2D1Brush* fill, ID2D1Brush* line = nullptr, float width = 1, bool is_closed = true) {
    ID2D1PathGeometry* path = nullptr;
    ID2D1GeometrySink* sink = nullptr;
    if (SUCCEEDED(H.factory->CreatePathGeometry(&path)) && SUCCEEDED(path->Open(&sink))) {
        sink->BeginFigure(points[0], fill ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddLines(points + 1, count - 1);
        sink->EndFigure(is_closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
        sink->Close();
        if (fill)
            H.rt->FillGeometry(path, fill);
        if (line)
            H.rt->DrawGeometry(path, line, width, H.round);
    }
    Release(sink);
    Release(path);
}

void Triangle(float x1, float y1, float x2, float y2, float x3, float y3, COLOUR colour, float strength = 1) {
    const D2D1_POINT_2F p[]{ { x1, y1 }, { x2, y2 }, { x3, y3 } };
    Shape(p, 3, Paint(colour, strength));
}

// Rounded bar like those of the game, the left half in one colour and the right one in another.
void Pill(float x1, float y1, float x2, float y2, bool has_gold) {
    const float r = (y2 - y1) / 2;
    const D2D1_ROUNDED_RECT shape{ { x1, y1, x2, y2 }, r, r };
    const float middle = has_gold ? (x1 + x2) / 2 : x2;
    for (int half = 0; half < (has_gold ? 2 : 1); half++) {
        H.rt->PushAxisAlignedClip(half ? D2D1_RECT_F{ middle + 0.4f, y1 - 1, x2 + 1, y2 + 1 } : D2D1_RECT_F{ x1 - 1, y1 - 1, middle - (has_gold ? 0.4f : -1), y2 + 1 }, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        H.rt->FillRoundedRectangle(shape, Paint(half ? C_GOLD : C_PANEL, 0.82f));
        // Light from above.
        H.rt->PushAxisAlignedClip({ x1, y1, x2, y1 + r }, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        H.rt->FillRoundedRectangle(shape, Paint(half ? C_GOLD_EDGE : C_EDGE, 0.22f));
        H.rt->PopAxisAlignedClip();
        H.rt->DrawRoundedRectangle(shape, Paint(half ? C_GOLD_EDGE : C_EDGE, 0.95f), 0.7f);
        H.rt->PopAxisAlignedClip();
    }
}

void Slot(float x1, float y1, float x2, float y2) {
    H.rt->FillRectangle({ x1, y1, x2, y2 }, Paint(D2D1_COLOR_F{ 0, 0.02f, 0.03f, 1 }, 0.8f));
}

wstring Wide(const string& text) {
    wstring out(text.size(), 0);
    out.resize(MultiByteToWideChar(1252, 0, text.c_str(), (int)text.size(), &out[0], (int)out.size()));
    CharUpperBuffW(&out[0], (DWORD)out.size());
    return out;
}

// Never wider than the game's own text, so that everything still fits.
void Text(const HUD_ITEM& item, COLOUR colour, float strength = 1, float size = 1) {
    const bool is_header = item.number != 0;
    const wstring text = Wide(item.text);
    IDWriteTextLayout* layout = nullptr;
    if (text.empty() || FAILED(H.write->CreateTextLayout(text.c_str(), (UINT32)text.size(), H.fonts[is_header], 2000, 100, &layout)))
        return;
    const float caps = (is_header ? HEADER_CAPS : SMALL_CAPS) * size;
    const DWRITE_TEXT_RANGE all{ 0, (UINT32)text.size() };
    layout->SetFontSize(caps / H.cap_part, all);
    DWRITE_TEXT_METRICS metrics{};
    DWRITE_LINE_METRICS line{};
    UINT32 lines = 0;
    layout->GetMetrics(&metrics);
    layout->GetLineMetrics(&line, 1, &lines);
    const float natural = max(metrics.width, 0.1f);
    const float squeeze = max(0.55f, min(item.width * max(size, 1.f) / natural, 1.f));
    const float room = item.width - natural * squeeze;
    const float x = item.x + (item.height == 2 ? room : item.height == 1 ? room / 2 : 0);
    const float base = item.y + (is_header ? HEADER_TOP + HEADER_CAPS : SMALL_TOP + SMALL_CAPS);
    D2D1_MATRIX_3X2_F now;
    H.rt->GetTransform(&now);
    H.rt->SetTransform(D2D1::Matrix3x2F::Scale(squeeze, 1) * D2D1::Matrix3x2F::Translation(x, 0) * *D2D1::Matrix3x2F::ReinterpretBaseType(&now));
    // A dark edge keeps it readable in front of a bright planet.
    H.rt->DrawTextLayout({ 0.45f, base - line.baseline + 0.45f }, layout, Paint(D2D1_COLOR_F{}, 0.75f * strength));
    H.rt->DrawTextLayout({ 0, base - line.baseline }, layout, Paint(colour, strength));
    H.rt->SetTransform(now);
    layout->Release();
}

//------------------------------ the game's pictures ------------------------------
const HUD_PIXELS* Get_Picture(int number) {
    auto found = H.pictures.find(number);
    if (found == H.pictures.end()) {
        HUD_PIXELS picture{};
        if (!H.get_picture || !H.get_picture(number, picture) || picture.width < 1 || picture.height < 1 || (int)picture.pixels.size() < picture.width * picture.height)
            picture = {};
        found = H.pictures.emplace(number, std::move(picture)).first;
    }
    return found->second.width ? &found->second : nullptr;
}

// Four times the size with soft shades and a clean edge. "colours" is red, green, blue and how solid it is.
void Grow(const vector<D2D1_COLOR_F>& from, int width, int height, vector<DWORD>& to) {
    const int G = GROWTH, W = width * G, H4 = height * G;
    auto weight = [](float t) {         // cubic, sums to 1 over four neighbours
        t = fabsf(t);
        return t < 1 ? (1.25f * t - 2.25f) * t * t + 1 : t < 2 ? ((-0.75f * t + 3.75f) * t - 6) * t + 3 : 0;
    };
    to.assign(W * H4, 0);
    for (int y = 0; y < H4; y++)
        for (int x = 0; x < W; x++) {
            const float fx = (x + 0.5f) / G - 0.5f, fy = (y + 0.5f) / G - 0.5f;
            const int cx = (int)floorf(fx), cy = (int)floorf(fy);
            D2D1_COLOR_F sum{};
            for (int v = cy - 1; v <= cy + 2; v++)
                for (int u = cx - 1; u <= cx + 2; u++) {
                    if (u < 0 || v < 0 || u >= width || v >= height || !from[v * width + u].a)
                        continue;
                    const float k = weight(fx - u) * weight(fy - v);
                    const D2D1_COLOR_F& c = from[v * width + u];
                    sum = { sum.r + c.r * k, sum.g + c.g * k, sum.b + c.b * k, sum.a + k };
                }
            const float solid = max(0.f, min(1.f, (sum.a - 0.5f) * 2.5f + 0.5f));
            if (solid <= 0)
                continue;
            auto part = [&](float c) { return (DWORD)(max(0.f, min(1.f, c / sum.a)) * solid * 255); };
            to[y * W + x] = (DWORD)(solid * 255) << 24 | part(sum.r) << 16 | part(sum.g) << 8 | part(sum.b);
        }
}

void Show_Pixels(const HUD_PIXELS* picture, ID2D1Bitmap*& bitmap, float x, float y, float strength, bool is_grey) {
    if (!bitmap) {
        const int width = picture->width * GROWTH, height = picture->height * GROWTH;
        vector<D2D1_COLOR_F> shades(picture->pixels.size());
        for (size_t i = 0; i < shades.size(); i++) {
            if (!picture->pixels[i])
                continue;
            D2D1_COLOR_F& c = shades[i] = Palette(picture->pixels[i]);
            if (is_grey) {
                const float light = min(1.f, max(c.r, max(c.g, c.b)) * 1.15f);
                const D2D1_COLOR_F& tint = H.colours[C_TEXT];
                c = { tint.r * light, tint.g * light, tint.b * light, 1 };
            }
        }
        vector<DWORD> colours;
        Grow(shades, picture->width, picture->height, colours);
        const D2D1_BITMAP_PROPERTIES kind = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        if (FAILED(H.rt->CreateBitmap({ (UINT32)width, (UINT32)height }, colours.data(), width * 4, kind, &bitmap)))
            return;
    }
    x += picture->left;
    y += picture->top;
    H.rt->DrawBitmap(bitmap, { x, y, x + picture->width, y + picture->height }, strength, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
}

void Icon(int number, float x, float y, float strength = 1, bool is_grey = false) {
    if (const HUD_PIXELS* picture = Get_Picture(number))
        Show_Pixels(picture, H.bitmaps[number + (is_grey ? 10000 : 0)], x, y, strength, is_grey);
}

// There is one at a time. Its number says nothing: each pilot is the first picture of a file.
void Photo(const HUD_ITEM& item) {
    if (!item.photo)
        return;
    ID2D1Bitmap*& bitmap = H.bitmaps[-1];
    if (H.photo != item.photo->pixels) {
        Release(bitmap);
        H.photo = item.photo->pixels;
    }
    Show_Pixels(item.photo.get(), bitmap, (float)item.x, (float)item.y, 1, false);
}

void Simplify(const vector<D2D1_POINT_2F>& from, size_t first, size_t last, vector<D2D1_POINT_2F>& to) {
    const D2D1_POINT_2F a = from[first], b = from[last];
    const float dx = b.x - a.x, dy = b.y - a.y, length = sqrtf(dx * dx + dy * dy);
    float most = 0.85f;
    size_t at = 0;
    for (size_t i = first + 1; i < last; i++) {
        const float x = from[i].x - a.x, y = from[i].y - a.y;
        const float away = length > 0.01f ? fabsf(x * dy - y * dx) / length : sqrtf(x * x + y * y);
        if (away > most) {
            most = away;
            at = i;
        }
    }
    if (at) {
        Simplify(from, first, at, to);
        Simplify(from, at, last, to);
    }
    else
        to.push_back(b);
}

// The game's drawings of ships are thin lines of pixels. Follows them from one meeting point to the next.
const LINES& Get_Wires(int number) {
    auto found = H.wires.find(number);
    if (found != H.wires.end())
        return found->second;
    LINES& lines = H.wires[number];
    const HUD_PIXELS* picture = Get_Picture(number);
    if (!picture)
        return lines;
    const int w = picture->width, h = picture->height;
    auto lit = [&](int x, int y) { return x >= 0 && y >= 0 && x < w && y < h && picture->pixels[y * w + x]; };
    static const int step[8][2]{ { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 }, { 1, 1 }, { -1, 1 }, { -1, -1 }, { 1, -1 } };
    vector<BYTE> links(w * h);      // a bit for each direction
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            for (int k = 0; lit(x, y) && k < 8; k++) {
                const int dx = step[k][0], dy = step[k][1];
                if (lit(x + dx, y + dy) && (k < 4 || (!lit(x + dx, y) && !lit(x, y + dy))))
                    links[y * w + x] |= 1 << k;
            }
    auto count = [&](int i) { int n = 0; for (int k = 0; k < 8; k++) n += links[i] >> k & 1; return n; };
    vector<BYTE> degree(w * h);
    for (int i = 0; i < w * h; i++)
        degree[i] = (BYTE)count(i);
    auto follow = [&](int x, int y, int k) {
        vector<D2D1_POINT_2F> path{ { x + 0.5f, y + 0.5f } };
        while (true) {
            links[y * w + x] &= ~(1 << k);
            x += step[k][0];
            y += step[k][1];
            const int back = k < 4 ? (k + 2) % 4 : 4 + (k - 4 + 2) % 4;
            links[y * w + x] &= ~(1 << back);
            path.push_back({ x + 0.5f, y + 0.5f });
            if (degree[y * w + x] != 2 || !links[y * w + x])
                break;
            for (k = 0; !(links[y * w + x] >> k & 1); k++);
        }
        vector<D2D1_POINT_2F> simple{ path[0] };
        // A loop needs a point far away from where it starts.
        size_t far_at = path.size() - 1;
        if (fabsf(path[0].x - path.back().x) + fabsf(path[0].y - path.back().y) < 1.5f)
            far_at = path.size() / 2;
        Simplify(path, 0, far_at, simple);
        if (far_at + 1 < path.size())
            Simplify(path, far_at, path.size() - 1, simple);
        lines.push_back(simple);
    };
    for (int pass = 0; pass < 2; pass++)        // meeting points and ends first, then loops
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                for (int k = 0; k < 8; k++)
                    if ((pass || degree[y * w + x] != 2) && links[y * w + x] >> k & 1)
                        follow(x, y, k);
    return lines;
}

void Wires(int number, float x, float y, float width, const D2D1_COLOR_F* own_colour) {
    const HUD_PIXELS* picture = Get_Picture(number);
    if (!picture)
        return;
    int times[256]{}, most = 0;
    for (BYTE pixel : picture->pixels)
        if (pixel && ++times[pixel] > times[most])
            most = pixel;
    const D2D1_COLOR_F colour = own_colour ? *own_colour : Mix(Palette(most), { 1, 1, 1, 1 }, 0.2f);
    for (const auto& line : Get_Wires(number)) {
        vector<D2D1_POINT_2F> moved = line;
        for (auto& p : moved) {
            p.x += x + picture->left;
            p.y += y + picture->top;
        }
        if (moved.size() > 1)
            Shape(moved.data(), (int)moved.size(), nullptr, Paint(colour), width, false);
    }
}

//------------------------------------- parts -------------------------------------
D2D1_POINT_2F On_Ellipse(float x, float y, float rx, float ry, float degrees) {
    return { x + rx * sinf(degrees * PI / 180), y - ry * cosf(degrees * PI / 180) };
}

// The part of a ring between two angles, 0 is up, as pieces with gaps or as one line.
void Ring(float x, float y, float rx, float ry, float from, float to, float width, COLOUR colour, float strength) {
    vector<D2D1_POINT_2F> points;
    const int steps = max(2, (int)((to - from) / 4));
    for (int i = 0; i <= steps; i++)
        points.push_back(On_Ellipse(x, y, rx, ry, from + (to - from) * i / steps));
    Shape(points.data(), (int)points.size(), nullptr, Paint(colour, strength), width, false);
}

void Shields(const HUD_SHIELD_STATE& state, float x, float y, bool is_target) {
    for (int i = 0; i < 4; i++) {
        // The target is seen from its front, so its sides are the other way round.
        const float middle = (is_target ? 360 - i * 90 : i * 90) + 0.f;
        for (int ring = 0; ring < 2; ring++) {
            const float value = max(0.f, min(ring ? state.armour[i] : state.shield[i], 1.f));
            const COLOUR colour = ring ? C_ARMOUR : C_SHIELD;
            if (H.is_minimal) {
                const float rx = ring ? 35.f : 40.f, ry = ring ? 26.f : 30.5f;
                Ring(x, y, rx, ry, middle - 40, middle + 40, 0.7f, C_EDGE, 0.4f);
                if (value > 0)
                    Ring(x, y, rx, ry, middle - 40 * value, middle + 40 * value, ring ? 1.3f : 2.0f, value < 0.35f ? C_BAD : colour, 0.95f);
                continue;
            }
            const float rx = ring ? 37.5f : 48, ry = ring ? 27.f : 36, half = ring ? 2.6f : 3.4f;
            const int pieces = 13;
            for (int k = 0; k < pieces; k++) {
                const float a = middle - 42 + 84.f * k / pieces + 0.8f, b = middle - 42 + 84.f * (k + 1) / pieces - 0.8f;
                const bool is_lit = fabsf(k - (pieces - 1) / 2.f) < value * pieces / 2.f;
                const D2D1_POINT_2F p[]{ On_Ellipse(x, y, rx + half, ry + half, a), On_Ellipse(x, y, rx + half, ry + half, b),
                    On_Ellipse(x, y, rx - half, ry - half, b), On_Ellipse(x, y, rx - half, ry - half, a) };
                const float light = 0.72f + 0.28f * cosf((middle - 42 + 84.f * k / pieces + 40) * PI / 180);
                Shape(p, 4, is_lit ? Paint(Mix({ 0, 0, 0, 1 }, H.colours[colour], light)) : Paint(colour, 0.13f));
            }
        }
    }
}

void Radar(const HUD_FRAME& frame, const HUD_ITEM& item) {
    const HUD_PIXELS* picture = Get_Picture(item.number);
    if (!picture)
        return;
    const float rx = picture->width / 2.f, ry = picture->height / 2.f, x = item.x + picture->left + rx, y = item.y + picture->top + ry;
    const auto ellipse = [&](float part, float width, float strength) {
        H.rt->DrawEllipse({ { x, y }, rx * part, ry * part }, Paint(C_LINE, strength), width);
    };
    if (H.is_minimal) {
        H.rt->FillEllipse({ { x, y }, rx, ry }, Paint(C_PANEL, 0.35f));
        ellipse(0.985f, 0.7f, 0.75f);
        ellipse(0.5f, 0.5f, 0.35f);
        for (int side = -1; side <= 1; side += 2) {
            Line(x + rx * 0.985f * side, y, x + rx * 0.9f * side, y, C_LINE, 0.7f, 0.75f);
            Line(x, y + ry * 0.985f * side, x, y + ry * 0.88f * side, C_LINE, 0.7f, 0.75f);
        }
        Triangle(x, y - 2.4f, x - 1.8f, y + 1.8f, x + 1.8f, y + 1.8f, C_TEXT, 0.9f);
    }
    else {
        H.rt->FillEllipse({ { x, y }, rx, ry }, Paint(C_PANEL, 0.18f));
        ellipse(0.98f, 1.3f, 0.8f);
        ellipse(0.76f, 0.5f, 0.6f);
        ellipse(0.53f, 0.5f, 0.6f);
        ellipse(0.27f, 1.0f, 0.8f);
        for (int k = 0; k < 8; k++) {
            const float a = k % 2 ? (k / 2 * 90) + 50.f - (k / 2 % 2 ? 10 : 0) : k * 45.f;
            const D2D1_POINT_2F from = On_Ellipse(x, y, rx * 0.27f, ry * 0.27f, a), to = On_Ellipse(x, y, rx * 0.98f, ry * 0.98f, a);
            Line(from.x, from.y, to.x, to.y, C_LINE, k % 2 ? 0.6f : 1.0f, 0.65f);
        }
    }
    for (const HUD_BLIP& blip : frame.blips) {
        // As in the manual: red clans, green military, blue civilian, grey bases, yellow missiles and debris, white target.
        const D2D1_COLOR_F colour = Mix(Palette(blip.colour), { 1, 1, 1, 1 }, blip.is_target ? 0.6f : 0.15f);
        const float bx = blip.x + 0.5f, by = blip.y + 0.5f;
        if (!frame.is_round_radar && fabsf(blip.height) > 0.5f) {
            H.rt->DrawLine({ bx, by }, { bx, by - blip.height }, Paint(colour, 0.6f), 0.6f);
            H.rt->DrawLine({ bx - 1, by - blip.height }, { bx + 1, by - blip.height }, Paint(colour, 0.6f), 0.6f);
        }
        H.rt->FillEllipse({ { bx, by }, blip.is_target ? 1.6f : 1.25f, blip.is_target ? 1.6f : 1.25f }, Paint(colour));
        if (blip.is_target)
            H.rt->DrawEllipse({ { bx, by }, 3, 3 }, Paint(colour, 0.9f), 0.6f);
    }
}

void Reticle(const HUD_FRAME& frame, const HUD_ITEM& item) {
    const float x = 319.8f, y = 239.5f;
    const COLOUR colour = frame.is_on_target ? C_WARN : C_LINE;
    // Speed, set on the left and real on the right.
    if (H.is_minimal)
        Line(362, 214.5f, 362, 265.5f, C_LINE, 0.5f, 0.45f);
    else
        for (int i = 0; i <= 20; i++) {
            const float wide = i % 10 ? i % 5 ? 0.9f : 1.5f : 2.2f;
            Line(362 - wide, 214.5f + i * 2.55f, 362 + wide, 214.5f + i * 2.55f, C_LINE, 0.5f, 0.65f);
        }
    if (H.is_minimal) {
        H.rt->FillEllipse({ { x, y }, 0.8f, 0.8f }, Paint(frame.is_on_target ? C_WARN : C_TEXT, 0.95f));
        for (int k = 0; k < 4; k++) {
            const float a = k * 90 + 45.f;
            Ring(x, y, 11, 11, a - 14, a + 14, 0.8f, frame.is_on_target ? C_WARN : C_TEXT, 0.8f);
        }
        return;
    }
    for (int sx = -1; sx <= 1; sx += 2)
        for (int sy = -1; sy <= 1; sy += 2) {
            Triangle(x + sx * 17, y + sy * 31.5f, x + sx * 24, y + sy * 24, x + sx * 8.6f, y + sy * 10, colour, 0.5f);
            Triangle(x + sx * 24, y + sy * 24, x + sx * 31.5f, y + sy * 17, x + sx * 8.6f, y + sy * 10, colour, 0.28f);
        }
    for (int side = -1; side <= 1; side += 2) {
        Triangle(x - 2.4f, y + side * 12.5f, x + 2.4f, y + side * 12.5f, x, y + side * 3.5f, colour, 0.6f);
        Triangle(x + side * 12.5f, y - 1.8f, x + side * 12.5f, y + 1.8f, x + side * 3.5f, y, colour, 0.6f);
    }
}

// The scales beside the reticle, and what points at them.
void Reticle_Scale(const HUD_ITEM& item, bool is_upright) {
    const HUD_PIXELS* picture = Get_Picture(item.number);
    if (!picture || H.is_minimal)
        return;
    const float x = (float)item.x + picture->left, y = (float)item.y + picture->top, length = (float)(is_upright ? picture->height : picture->width);
    for (int i = 0; i <= 20; i++) {
        const float at = 0.5f + (length - 1) * i / 20, tick = i % 10 ? i % 5 ? 1.8f : 2.8f : 4.5f;
        if (is_upright)
            Line(x + 0.5f, y + at, x + 0.5f + tick, y + at, C_LINE, 0.5f, 0.65f);
        else
            Line(x + at, y + 0.5f, x + at, y + 0.5f + tick, C_LINE, 0.5f, 0.65f);
    }
}

void Pointer(const HUD_ITEM& item, int direction) {
    const HUD_PIXELS* picture = Get_Picture(item.number);
    // The minimal look shows the speed only, not how far the stick is pushed.
    if (!picture || (H.is_minimal && item.x < 340))
        return;
    const float x = item.x + picture->left + picture->width / 2.f, y = item.y + picture->top + picture->height / 2.f, r = 2.1f;
    if (direction == 0)
        Triangle(x + r, y, x - r, y - r * 0.8f, x - r, y + r * 0.8f, C_LINE, 0.95f);
    else if (direction == 1)
        Triangle(x - r, y, x + r, y - r * 0.8f, x + r, y + r * 0.8f, C_LINE, 0.95f);
    else
        Triangle(x, y - r, x - r * 0.8f, y + r, x + r * 0.8f, y + r, C_LINE, 0.95f);
}

void Segments(float x1, float y1, float x2, float y2, float value, int count, const std::function<D2D1_COLOR_F(float)>& colour) {
    const float step = (x2 - x1) / count;
    for (int i = 0; i < count; i++) {
        const bool is_lit = (i + 0.5f) / count <= value;
        const D2D1_COLOR_F c = colour((i + 0.5f) / count);
        H.rt->FillRectangle({ x1 + i * step + step * 0.14f, y1, x1 + (i + 1) * step - step * 0.14f, y2 }, Paint(c, is_lit ? 1.f : 0.12f));
    }
}

D2D1_COLOR_F Health(float t) {
    return t < 0.5f ? Mix(H.colours[C_BAD], H.colours[C_WARN], t * 2) : Mix(H.colours[C_WARN], H.colours[C_GOOD], min(1.f, (t - 0.5f) * 2.4f));
}

// A thin line that fills up, for the minimal look.
void Thin_Bar(float x1, float y, float x2, float value, COLOUR colour) {
    Line(x1, y, x2, y, C_EDGE, 0.9f, 0.35f);
    if (value > 0.01f)
        Line(x1, y, x1 + (x2 - x1) * min(value, 1.f), y, colour, 1.5f);
}

void Speed(const HUD_FRAME& frame) {
    const COLOUR jump = frame.jump_state == 2 ? C_BAD : frame.jump_state == 1 ? C_GOOD : C_WARN;
    if (H.is_minimal) {
        Thin_Bar(278, 27, 362, frame.burner, frame.burner < 0.2f ? C_WARN : C_LINE);
        Thin_Bar(300, 32, 340, frame.jump, jump);
        return;
    }
    Pill(239, 9.5f, 401, 21, true);
    Pill(265.5f, 26, 374.5f, 38, true);
    Pill(295.5f, 42.5f, 344.5f, 54.5f, false);
    Slot(277, 29, 367, 35.2f);
    Slot(299.5f, 45.5f, 340.5f, 51.6f);
    Segments(277.5f, 29.8f, 366.5f, 34.4f, frame.burner, 45, [](float t) { return Mix(Mix({ 0, 0, 0, 1 }, H.colours[C_GOOD], 0.45f), H.colours[C_GOOD], t); });
    Segments(300, 46.3f, 340, 50.8f, frame.jump, 20, [&](float) { return H.colours[jump]; });
}

void Heat(const HUD_FRAME& frame) {
    if (H.is_minimal) {
        Thin_Bar(278, 462, 362, frame.heat, frame.heat > 0.75f ? C_BAD : frame.heat > 0.45f ? C_WARN : C_LINE);
        return;
    }
    Pill(256.5f, 456.3f, 383.5f, 468.3f, true);
    Slot(264.5f, 459.3f, 377.5f, 465.4f);
    Segments(265, 460.1f, 377, 464.6f, frame.heat, 56, [](float t) { return Mix(H.colours[C_BAD], H.colours[C_WARN], t * 0.6f); });
}

void Range(const HUD_FRAME& frame) {
    if (H.is_minimal) {
        for (int i = 0; i < 4; i++)
            H.rt->FillEllipse({ { 311 + i * 6.f, 447 }, 1, 1 }, Paint(C_LINE, i <= 3 - frame.range ? 0.95f : 0.25f));
        return;
    }
    Pill(276.5f, 441.5f, 363.5f, 453.5f, true);
    static const float pieces[7][3]{ { 0, 5, 0 }, { 6, 14, 1 }, { 15, 27, 2 }, { 28, 45, 3 }, { 46, 58, 2 }, { 59, 67, 1 }, { 68, 73, 0 } };
    Slot(283, 444, 358, 451);
    for (const auto& piece : pieces)
        Box(284 + piece[0], 445, 284 + piece[1], 450, C_WARN, piece[2] >= frame.range ? 0.95f : 0.13f);
}

// Heads of the panels come with their opening and closing.
void Header(const HUD_ITEM& item) {
    const int base = 250 + (item.number - 250) / 8 * 8, stage = item.number - base;
    const HUD_PIXELS* picture = Get_Picture(base + 7);
    if (!picture)
        return;
    const float open = (stage + 1) / 8.f, w = picture->width * open, x = item.x + picture->left + picture->width / 2.f, y = (float)item.y + picture->top;
    if (H.is_minimal)
        Line(x - w / 2, y + picture->height, x + w / 2, y + picture->height, C_EDGE, 0.6f, 0.6f);
    else
        Pill(x - max(w, 12.f) / 2, y + 0.4f, x + max(w, 12.f) / 2, y + picture->height - 0.4f, false);
    // The whole panel lights up for a moment.
    if (const HUD_PIXELS* now = stage < 7 ? Get_Picture(item.number) : nullptr) {
        const D2D1_RECT_F all{ (float)item.x + now->left, (float)item.y + now->top, (float)item.x + now->left + now->width, (float)item.y + now->top + now->height };
        H.rt->DrawRectangle(all, Paint(C_EDGE, 0.5f * (1 - open)), 0.6f);
    }
}

void Damage_Bar(const HUD_ITEM& item) {
    const HUD_PIXELS* picture = Get_Picture(item.number);
    if (!picture)
        return;
    const float level = (245 - item.number) / 25.f, x = (float)item.x + picture->left, y = (float)item.y + picture->top;
    if (H.is_minimal) {
        const float middle = y + picture->height / 2.f;
        Line(x, middle, x + picture->width, middle, C_EDGE, 0.9f, 0.35f);
        if (level > 0)
            H.rt->DrawLine({ x, middle }, { x + picture->width * level, middle }, Paint(level > 0.95f ? H.colours[C_LINE] : Health(level)), 1.6f, H.round);
        return;
    }
    H.rt->DrawRectangle({ x + 0.3f, y + 0.3f, x + picture->width - 0.3f, y + picture->height - 0.3f }, Paint(C_EDGE, 0.55f), 0.5f);
    Segments(x + 1.2f, y + 1.3f, x + picture->width - 1.2f, y + picture->height - 1.3f, level, 25, Health);
}

void Warning(const HUD_ITEM& item) {
    if (!H.is_minimal) {
        Icon(item.number, (float)item.x, (float)item.y);
        return;
    }
    // A triangle which beats.
    const HUD_PIXELS* picture = Get_Picture(item.number);
    if (!picture)
        return;
    const float x = item.x + picture->left + picture->width / 2.f, y = item.y + picture->top + picture->height / 2.f, beat = 0.55f + 0.45f * cosf((item.number - 214) * PI / 3);
    const D2D1_POINT_2F p[]{ { x, y - 10 }, { x + 11.5f, y + 9 }, { x - 11.5f, y + 9 } };
    Shape(p, 3, Paint(C_BAD, 0.25f * beat), Paint(C_BAD, 0.5f + 0.5f * beat), 1.4f);
    Line(x, y - 3, x, y + 3.2f, C_BAD, 1.8f);
    H.rt->FillEllipse({ { x, y + 6.2f }, 1.1f, 1.1f }, Paint(C_BAD));
}

void Ship(const HUD_FRAME& frame, const HUD_ITEM& item, bool is_target) {
    // The rings are there once the panel is open.
    for (const HUD_ITEM& other : frame.items)
        if (other.kind == HUD_PICTURE && other.part == item.part && other.number >= 355 && other.number <= 402) {
            Shields(is_target ? frame.target : frame.own, is_target ? 196.f : 443.f, 431, is_target);
            break;
        }
    if (!H.is_minimal) {
        Icon(item.number, (float)item.x, (float)item.y);
        return;
    }
    const float x = is_target ? 196.f : 443.f, y = 431;
    const D2D1_POINT_2F p[]{ { x, y - 13 }, { x + 3, y - 2 }, { x + 12, y + 7 }, { x + 3.5f, y + 6 }, { x + 2.5f, y + 10 }, { x - 2.5f, y + 10 }, { x - 3.5f, y + 6 }, { x - 12, y + 7 }, { x - 3, y - 2 } };
    Shape(p, 9, Paint(is_target ? C_BAD : C_LINE, 0.18f), Paint(is_target ? C_BAD : C_LINE, 0.95f), 0.8f);
}

void Picture(const HUD_FRAME& frame, const HUD_ITEM& item, int turned) {
    const int n = item.number;
    const float x = (float)item.x, y = (float)item.y;
    if (n >= 69 && n <= 192) {
        const D2D1_COLOR_F colour = Mix(Palette(253), H.colours[C_LINE], 0.7f);
        Wires(n, x, y, H.is_minimal ? 0.55f : 0.7f, H.is_minimal && n >= 69 ? &colour : nullptr);
    }
    else if (n == 195)
        Reticle(frame, item);
    else if (n == 196 || n == 197 || n == 198)
        Pointer(item, n - 196);
    else if (n == 199 || n == 200)
        Reticle_Scale(item, n == 200);
    else if (n == 213)
        Range(frame);
    else if (n >= 214 && n <= 219)
        Warning(item);
    else if (n >= 220 && n <= 245)
        Damage_Bar(item);
    else if (n == 246)
        Speed(frame);
    else if (n == 247) {
        if (H.is_minimal)
            Triangle(274, 25, 274, 29, 270.5f, 27, C_WARN);
        else {
            H.rt->FillEllipse({ { 271.8f, 32.2f }, 3.2f, 3.2f }, Paint(C_WARN, 0.35f));
            H.rt->FillEllipse({ { 271.8f, 32.2f }, 2.1f, 2.1f }, Paint(C_WARN));
        }
    }
    else if (n == 248)
        Heat(frame);
    else if (n >= 250 && n <= 281)
        Header(item);
    else if (n == 282 || n == 283)
        Radar(frame, item);
    else if (n == 316 || n == 317) {
        const HUD_PIXELS* picture = Get_Picture(n);
        if (!picture)
            return;
        const float cx = x + picture->left + picture->width / 2.f, cy = y + picture->top + picture->height / 2.f, d = n == 316 ? 2.2f : -2.2f;
        if (H.is_minimal)
            Line(cx - 4, cy - d * 0.4f, cx + 4, cy - d * 0.4f, C_WARN, 1);
        else
            Triangle(cx - 3, cy - d, cx + 3, cy - d, cx, cy + d, C_GOOD);
    }
    else if (n >= 328 && n <= 348) {
        // The large picture of the chosen weapon. Its name is there as well.
        if (!H.is_minimal)
            Icon(n, x, y);
    }
    else if (n >= 355 && n <= 402)
        return;                         // drawn from the values, with the ship
    else if (n >= 349 && n <= 354)
        Icon(n, x, y, 0.8f);
    else if (n >= 403 && n <= 409) {
        const HUD_PIXELS* picture = Get_Picture(409);
        if (!picture)
            return;
        const float rx = picture->width / 2.f, ry = picture->height / 2.f, part = (n - 402) / 7.f;
        H.rt->DrawEllipse({ { x + picture->left + rx, y + picture->top + ry }, rx * part, ry * 0.9f }, Paint(C_SHIELD, 0.9f), 1.2f);
    }
    else if (n == 410)
        return;
    else if (n == 411 || n == 416)
        Ship(frame, item, n == 416);
    else if (n >= 412 && n <= 420) {
        // Hit on one side.
        Icon(n, x, y, 1, H.is_minimal);
    }
    else
        // Weapons which go off with the trigger are red in the game's own pictures.
        Icon(n, x, y, 1, H.is_minimal && !(n >= 293 && n <= 301) && !(n >= 309 && n <= 315) && !(n >= 323 && n <= 327) && !(n >= 201 && n <= 210));
}

// Guns and missiles in one list. A red lamp: goes off with the trigger, red as the game has it. A bar: the keys switch this one.
void Weapons(const HUD_FRAME& frame) {
    float open = 0;
    for (const HUD_ITEM& item : frame.items)
        if (item.part == HUD_MISSILES || item.part == HUD_GUNS) {
            if (item.kind == HUD_TEXT)
                open = 1;
            else if (item.kind == HUD_PICTURE && item.number >= 250 && item.number <= 281)
                open = max(open, ((item.number - 250) % 8 + 1) / 8.f);
        }
    if (open <= 0)
        return;
    const float left = 537, right = 635, middle = (left + right) / 2, w = (right - left) * open;
    if (H.is_minimal)
        Line(middle - w / 2, 22, middle + w / 2, 22, C_EDGE, 0.6f, 0.6f);
    else
        Pill(middle - max(w, 12.f) / 2, 9.4f, middle + max(w, 12.f) / 2, 21.6f, false);
    if (open < 1)
        return;
    auto text = [](const string& words, float x, float y, float width, int side, COLOUR colour, float strength, int number = 0, float size = 1) {
        Text({ HUD_TEXT, HUD_MISSILES, (int)x, (int)y, number, (int)width, side, 0, words }, colour, strength, size);
    };
    text("Weapons", left, 8, right - left, 1, C_HEADER, 1, 1, H.is_minimal ? 0.8f : 1);
    float y = 24;
    for (int kind = 0; kind < 2; kind++) {
        const vector<HUD_WEAPON>& weapons = kind ? frame.missiles : frame.guns;
        text(kind ? "Missiles" : "Guns", left + 1, y, 60, 0, C_HEADER, 0.75f);
        Line(left + 1, y + 10.2f, right - 1, y + 10.2f, C_EDGE, 0.5f, 0.6f);
        y += 11;
        if (weapons.empty()) {
            text("None", left + 9, y, 60, 0, C_TEXT, 0.5f);
            y += 10;
        }
        for (const HUD_WEAPON& weapon : weapons) {
            if (weapon.is_selected) {
                Box(left, y + 0.6f, right, y + 10.4f, C_EDGE, 0.35f);
                Box(left, y + 0.6f, left + 1.2f, y + 10.4f, C_WARN, 0.95f);
            }
            const D2D1_ELLIPSE lamp{ { left + 5, y + 5.5f }, 1.9f, 1.9f };
            if (weapon.is_armed) {
                H.rt->FillEllipse({ lamp.point, 3.2f, 3.2f }, Paint(C_BAD, 0.3f));
                H.rt->FillEllipse(lamp, Paint(C_BAD));
            }
            else
                H.rt->DrawEllipse(lamp, Paint(C_TEXT, 0.45f), 0.6f);
            const float strength = weapon.is_armed ? 1 : 0.55f;
            text(weapon.name, left + 10, y, 72, 0, C_TEXT, strength);
            text("\xD7" + std::to_string(weapon.count), right - 17, y, 15, 2, C_TEXT, strength);
            y += 10;
        }
        y += 3;
    }
}

// In the upper left corner, or next to the comms while they are open.
void Navigation(const HUD_FRAME& frame) {
    const auto& comms = frame.places[HUD_COMMS];
    float x = 12, y = 9;
    for (const HUD_ITEM& item : frame.items)
        if (item.part == HUD_COMMS && !comms.is_hidden) {
            x += 104;
            // On a narrow screen that is where the game warns of missiles.
            if (comms.x > -60)
                y += 68;
            break;
        }
    H.rt->SetTransform(D2D1::Matrix3x2F::Scale(H.unit, H.unit) * D2D1::Matrix3x2F::Translation(H.left + (comms.x + x) * H.unit, (comms.y + y) * H.unit));
    const float width = 98;
    if (H.is_minimal)
        Line(0, 13, width, 13, C_EDGE, 0.6f, 0.6f);
    else
        Pill(0, 0.4f, width, 12.6f, false);
    auto text = [](const string& words, int x, int y, int width, int side, COLOUR colour, float strength, int number = 0, float size = 1) {
        Text({ HUD_TEXT, HUD_COMMS, x, y, number, width, side, 0, words }, colour, strength, size);
    };
    text("Navigation", 0, -1, (int)width, 1, C_HEADER, 1, 1, H.is_minimal ? 0.8f : 1);
    text("At", 2, 15, 16, 0, C_HEADER, 0.75f);
    text(frame.place, 20, 15, 76, 0, C_TEXT, 1);
    text("To", 2, 25, 16, 0, C_HEADER, 0.75f);
    if (frame.destination.empty()) {
        text("No course", 20, 25, 76, 0, C_TEXT, 0.55f);
        return;
    }
    text(frame.destination, 20, 25, 76, 0, C_TEXT, 1);
    text("Jumps left", 2, 35, 60, 0, C_HEADER, 0.75f);
    text(frame.jumps < 0 ? "No way" : std::to_string(frame.jumps), 56, 35, 40, 2, C_WARN, 1);
}

// Load only the picture for the active ship, once per device or ship change.
// Use the PNG decoder explicitly. The mod loader checks the header before caching.
void Load_Cockpit(const wstring& path) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    UINT width = 0, height = 0;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(factory->CreateStream(&stream)) &&
        SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_READ)) &&
        SUCCEEDED(CoCreateInstance(CLSID_WICPngDecoder, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&decoder))) &&
        SUCCEEDED(decoder->Initialize(stream.Get(), WICDecodeMetadataCacheOnDemand)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(frame->GetSize(&width, &height)) &&
        width && height && width <= 2048 && height <= 2048 &&
        SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
        SUCCEEDED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
            nullptr, 0, WICBitmapPaletteTypeCustom))) {
        H.rt->CreateBitmapFromWicBitmap(converter.Get(), nullptr, &H.canopy);
    }
}

void Draw_Cockpit(const HUD_FRAME& frame) {
    if (frame.ship < 1 || H.cockpits.empty())
        return;
    if (frame.ship != H.active_ship) {
        Release(H.canopy);
        H.active_ship = frame.ship;
        auto found = H.cockpits.find(frame.ship);
        if (found == H.cockpits.end()) found = H.cockpits.find(0);
        if (found == H.cockpits.end()) return;
        const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(co) || co == RPC_E_CHANGED_MODE)
            Load_Cockpit(found->second);
        if (SUCCEEDED(co)) CoUninitialize();
    }
    if (!H.canopy) return;
    const auto size = H.rt->GetSize();
    const float w = size.width, h = size.height;
    H.rt->SetTransform(D2D1::Matrix3x2F::Identity());
    H.rt->DrawBitmap(H.canopy, D2D1::RectF(0, 0, w, h));
    P2Script::Inputs input;
    input.ship = (float)frame.ship;
    input.fuel = frame.burner;
    input.heat = frame.heat;
    input.jump = frame.jump;
    input.shield = *std::min_element(frame.own.shield, frame.own.shield + 4);
    input.armour = *std::min_element(frame.own.armour, frame.own.armour + 4);
    input.locked = frame.is_on_target ? 1.f : 0.f;
    P2Script::Outputs meters;
    if (!H.instruments.run(input, meters)) return;
    for (int side = 0; side != 2; ++side) {
        const float value = side ? meters.y : meters.x;
        const float x = w * (side ? .981f : .012f);
        for (int i = 0; i != 20; ++i) {
            const float bottom = h * (.61f - .0115f * i);
            auto ink = i >= value * 20 ? 0x213340u : value < .20f ? 0xFF684Fu : side ? 0xFFB046u : 0x47DCDDu;
            H.rt->FillRectangle(D2D1::RectF(x, bottom - h * .008f, x + w * .007f, bottom), Paint(D2D1::ColorF(ink)));
        }
    }
}

bool Draw(const HUD_FRAME& frame) {
    H.rt->BeginDraw();
    H.rt->Clear(D2D1_COLOR_F{});
    Draw_Cockpit(frame);
    D2D1_POINT_2F arrow[3]{};
    int arrow_lines = 0;
    for (const HUD_ITEM& item : frame.items) {
        const auto& place = frame.places[item.part];
        if (place.is_hidden || (frame.has_one_weapons_panel && (item.part == HUD_MISSILES || item.part == HUD_GUNS)))
            continue;
        H.rt->SetTransform(D2D1::Matrix3x2F::Scale(H.unit, H.unit) * D2D1::Matrix3x2F::Translation(H.left + place.x * H.unit, place.y * H.unit));
        if (item.kind == HUD_PICTURE)
            Picture(frame, item, 0);
        else if (item.kind == HUD_PHOTO)
            Photo(item);
        else if (item.kind == HUD_TEXT) {
            // The minimal look has the speed large and needs no word for it.
            const bool is_speed = H.is_minimal && item.part == HUD_SPEED;
            if (is_speed && isdigit((unsigned char)item.text[0])) {
                HUD_ITEM large = item;
                large.x = 290;
                large.width = 60;
                large.height = 1;
                large.y = 13;
                Text(large, C_TEXT, 1, 1.7f);
            }
            else if (!is_speed && item.number && item.part != HUD_SPEED && item.text.size() > 2) {
                HUD_ITEM heading = item;
                heading.y++;                // the middle of its bar
                for (const HUD_ITEM& other : frame.items)
                    if (other.kind == HUD_PICTURE && other.part == item.part && other.number >= 250 && other.number <= 281)
                        if (const HUD_PIXELS* picture = Get_Picture(other.number)) {
                            heading.x = other.x + picture->left + (picture->width - item.width) / 2;
                            heading.height = 1;
                        }
                Text(heading, C_HEADER, 1, H.is_minimal ? 0.8f : 1);
            }
            else if (!is_speed)
                Text(item, item.number ? C_HEADER : C_TEXT, 1, H.is_minimal && item.number && item.text.size() > 2 ? 0.8f : 1);
        }
        else {
            // Two lines from the tip, then the one across.
            if (++arrow_lines <= 2) {
                arrow[0] = { (float)item.x, (float)item.y };
                arrow[arrow_lines] = { (float)item.width, (float)item.height };
            }
            else {
                arrow_lines = 0;
                Shape(arrow, 3, Paint(C_WARN, 0.35f), Paint(C_WARN), 0.9f);
            }
        }
    }
    if (frame.has_nav_panel)
        Navigation(frame);
    if (frame.has_one_weapons_panel && !frame.places[HUD_MISSILES].is_hidden) {
        const auto& place = frame.places[HUD_MISSILES];
        H.rt->SetTransform(D2D1::Matrix3x2F::Scale(H.unit, H.unit) * D2D1::Matrix3x2F::Translation(H.left + place.x * H.unit, place.y * H.unit));
        Weapons(frame);
    }
    H.rt->SetTransform(D2D1::Matrix3x2F::Identity());
    return SUCCEEDED(H.rt->EndDraw());
}

void Release_Target() {
    Release(H.canopy);
    H.active_ship = 0;
    for (auto& bitmap : H.bitmaps)
        Release(bitmap.second);
    H.bitmaps.clear();
    for (auto& brush : H.brushes)
        Release(brush);
    Release(H.rt);
    Release(H.screen);
    Release(H.target);
    H.drawn = -1;
}

bool Create_Target(ID3D11Texture2D* target) {
    Release_Target();
    IDXGISurface* surface = nullptr;
    if (FAILED(target->QueryInterface(__uuidof(IDXGISurface), (void**)&surface)))
        return false;
    const D2D1_RENDER_TARGET_PROPERTIES properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
    HRESULT hr = H.factory->CreateDxgiSurfaceRenderTarget(surface, &properties, &H.screen);
    surface->Release();
    if (FAILED(hr) || FAILED(H.screen->CreateCompatibleRenderTarget(&H.rt)) || FAILED(H.rt->CreateSolidColorBrush(D2D1::ColorF(0), &H.brushes[0])) || FAILED(H.rt->CreateSolidColorBrush(D2D1::ColorF(0), &H.brushes[1]))) {
        Release_Target();
        return false;
    }
    H.rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    H.target = target;
    target->AddRef();
    return true;
}

bool Create_Fonts() {
    if (H.fonts[0])
        return true;
    if ((!H.factory && FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &H.factory))) ||
        (!H.write && FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&H.write))) ||
        (!H.round && FAILED(H.factory->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND), nullptr, 0, &H.round))))
        return false;
    // Bahnschrift comes with Windows 10 and later. DirectWrite picks a standard font where it is missing.
    IDWriteFontCollection* collection = nullptr;
    UINT32 index = 0;
    BOOL exists = FALSE;
    if (SUCCEEDED(H.write->GetSystemFontCollection(&collection))) {
        collection->FindFamilyName(L"Bahnschrift", &index, &exists);
        IDWriteFontFamily* family = nullptr;
        IDWriteFont* font = nullptr;
        if (exists && SUCCEEDED(collection->GetFontFamily(index, &family)) && SUCCEEDED(family->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &font))) {
            DWRITE_FONT_METRICS metrics;
            font->GetMetrics(&metrics);
            if (metrics.capHeight && metrics.designUnitsPerEm)
                H.cap_part = (float)metrics.capHeight / metrics.designUnitsPerEm;
        }
        Release(font);
        Release(family);
        Release(collection);
    }
    for (int i = 0; i < 2; i++) {
        const DWRITE_FONT_WEIGHT weight = H.is_minimal ? DWRITE_FONT_WEIGHT_LIGHT : i ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
        if (FAILED(H.write->CreateTextFormat(exists ? L"Bahnschrift" : L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 10, L"en-us", &H.fonts[i])))
            return false;
        H.fonts[i]->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    return true;
}

} // namespace

//____________________________________________________________
void HudDraw_Begin(const std::map<string, string>& settings, HUD_GET_PICTURE get_picture) {
    HudDraw_Release();
    H.get_picture = std::move(get_picture);
    auto setting = [&](const string& name) { auto found = settings.find(name); return found == settings.end() ? string() : found->second; };
    H.is_minimal = setting("style") == "minimal";
    for (int i = 0; i < COLOUR_COUNT; i++) {
        const string text = setting(string("colour_") + colour_info[i].name);
        char* end = nullptr;
        const unsigned long given = text.size() == 7 && text[0] == '#' ? strtoul(text.c_str() + 1, &end, 16) : 0;
        H.colours[i] = D2D1::ColorF(end && !*end ? (UINT32)given : H.is_minimal ? colour_info[i].minimal : colour_info[i].classic);
    }
}

//____________________________________________________________
bool HudDraw_Show(ID3D11Texture2D* target, const HUD_FRAME& frame, float left, float unit, const BYTE* palette) {

    if (!target || !Create_Fonts() || (target != H.target && !Create_Target(target)))
        return false;

    // The game fades by changing its palette. Colours are taken from the brightest one.
    int sum = 0;
    for (int i = 0; i < 768; i++)
        sum += palette[i];
    if (sum > H.palette_sum) {
        H.palette_sum = sum;
        memcpy(H.palette, palette, sizeof(H.palette));
        for (auto& bitmap : H.bitmaps)
            Release(bitmap.second);
        H.bitmaps.clear();
        H.drawn = -1;
    }
    H.fade = H.palette_sum ? (float)sum / H.palette_sum : 1;

    if (H.drawn != frame.number || H.left != left || H.unit != unit) {
        H.left = left;
        H.unit = unit;
        if (!Draw(frame)) {
            Release_Target();
            return false;
        }
        H.drawn = frame.number;
    }
    ID2D1Bitmap* bitmap = nullptr;
    if (FAILED(H.rt->GetBitmap(&bitmap)))
        return false;
    H.screen->BeginDraw();
    H.screen->DrawBitmap(bitmap, nullptr, H.fade, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    const bool is_good = SUCCEEDED(H.screen->EndDraw());
    bitmap->Release();
    if (!is_good)
        Release_Target();
    return is_good;
}

//____________________________________________________________
void HudDraw_Release_Target() {
    Release_Target();
}

//____________________________________________________________
bool HudDraw_Cockpits(const std::map<string, wstring>& pictures, const std::map<string, string>& settings) {
    const string prefix = MODPACK_COCKPIT;
    for (const auto& entry : pictures) {
        if (entry.first.compare(0, prefix.size(), prefix)) continue;
        const auto id = entry.first.substr(prefix.size());
        if (id == "default.png")
            H.cockpits[0] = entry.second;
        else if (atoi(id.c_str()) > 0)
            H.cockpits[atoi(id.c_str())] = entry.second;
    }
    auto script = settings.find(".cockpit");
    string error;
    if (script != settings.end())
        H.instruments.compile(script->second, P2Script::Event::Cockpit, error);
    return !H.cockpits.empty();
}

void HudDraw_Release() {
    Release_Target();
    H.cockpits.clear();
    H.instruments = {};
    for (auto& font : H.fonts)
        Release(font);
    Release(H.round);
    Release(H.write);
    Release(H.factory);
    H.pictures.clear();
    H.photo.clear();
    H.wires.clear();
    H.palette_sum = 0;
}
