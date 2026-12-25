#pragma once
// Everything an explosion needs besides its shader. Plain C++, no other files. All places are measured from the explosion's
// centre, in the same axes as the box and the camera ("eye"). Everything follows from radius, age and seed: nothing is stored.
#include <vector>
#include <cmath>
#include <cstdint>

namespace Blast {

struct Vec { float x, y, z; };
inline Vec operator+(Vec a, Vec b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline Vec operator-(Vec a, Vec b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline Vec operator*(Vec a, float s) { return { a.x * s, a.y * s, a.z * s }; }
inline float Dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec Cross(Vec a, Vec b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
inline Vec Unit(Vec a) { const float l = std::sqrt(Dot(a, a)); return l > 1e-9f ? a * (1.0f / l) : Vec{ 0, 1, 0 }; }
inline float Clamp(float x, float low, float high) { return x < low ? low : x > high ? high : x; }

// 0 to 1, always the same for the same seed and number.
inline float Dice(float seed, int number) {
    uint32_t h = (uint32_t)(seed * 65521.0f) * 2654435761u + (uint32_t)number * 40503u + 12345u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13; h *= 3266489917u; h ^= h >> 16;
    return (h & 0xFFFFFF) / 16777216.0f;
}
inline Vec Way(float seed, int number) {
    const float z = 2.0f * Dice(seed, number) - 1.0f, turn = 6.2831853f * Dice(seed, number + 1), flat = std::sqrt(1.0f - z * z);
    return { flat * std::cos(turn), z, flat * std::sin(turn) };
}

// ---- timing
inline float Pace(float radius) { return Clamp(std::sqrt(radius / 3.0f), 0.55f, 2.2f); }                    // large ships blow up slower
inline float Life(float radius, bool is_missile) { return Pace(radius) * (is_missile ? 1.6f : 2.9f); }     // seconds until nothing is left
inline float Box(float radius) { return radius * 4.3f; }                                                   // half the side of the box

// ---- light on the ships around: colour already scaled, reach in units
struct Glow { float colour[3]; float reach; };
inline Glow Light(float radius, float age) {
    const float t = age / Pace(radius), power = 3.2f * std::exp(-t * 7.0f) + 1.3f * std::exp(-t * 2.4f);
    return { { power, power * 0.56f, power * 0.24f }, radius * 9.0f };
}

// ---- large ships: smaller explosions after the first, in the first one's cloud
struct Part { Vec at; float radius, start, seed; bool is_first; };      // only the first has a shockwave, splinters and smoking pieces
inline std::vector<Part> Parts(float radius, bool is_missile, float seed) {
    std::vector<Part> parts{ { { 0, 0, 0 }, radius, 0.0f, seed, true } };
    if (is_missile || radius < 6.0f)
        return parts;
    const int more = (int)Clamp(2.0f + radius / 8.0f, 2.0f, 6.0f);
    for (int i = 0; i < more; i++)
        parts.push_back({ Way(seed, 500 + i * 7) * (radius * (0.55f + 0.5f * Dice(seed, 503 + i * 7))), radius * (0.28f + 0.2f * Dice(seed, 504 + i * 7)),
            Pace(radius) * (0.14f + 0.75f * (i + Dice(seed, 505 + i * 7)) / more), Dice(seed, 506 + i * 7), false });
    return parts;
}

// ---- ribbons: 8 floats a corner (place 3, side, strength, colour 3), triangle list, layout of VS_Space3D_Trail
inline void Corner(std::vector<float>& to, Vec p, float side, float strength, Vec c) { to.insert(to.end(), { p.x, p.y, p.z, side, strength, c.x, c.y, c.z }); }

// How far something thrown out has come after "age" seconds.
inline float Thrown(float speed, float slowing, float age) { return speed / slowing * (1.0f - std::exp(-slowing * age)); }

// Glowing splinters. Draw with PS_Space3D_Trail and trail_blend. "pixel": what one pixel covers at distance 1.
inline void Splinters(std::vector<float>& to, float radius, bool is_missile, float seed, float age, Vec eye, float pixel) {
    const float pace = Pace(radius), near_ = Clamp(std::sqrt(Dot(eye, eye)) / radius * 0.45f - 0.2f, 0.15f, 1);       // fewer lights in the player's face
    const int count = is_missile ? 34 : radius < 6.0f ? 110 : 170;
    for (int i = 0; i < count; i++) {
        const int n = 1000 + i * 8;
        const float life = pace * (0.5f + 2.0f * Dice(seed, n + 2) * Dice(seed, n + 3)), t = age / life;
        if (t >= 1.0f)
            continue;
        const Vec way = Way(seed, n);
        const float pick = Dice(seed, n + 4), speed = radius * (2.4f + 7.5f * pick * pick) / pace, slowing = 1.7f / pace;
        const float head = radius * 0.25f + Thrown(speed, slowing, age), now = speed * std::exp(-slowing * age);
        const Vec p = way * head;
        const float away = std::sqrt(Dot(p - eye, p - eye)), one = away * pixel;
        const float thick = radius * (0.009f + 0.020f * Dice(seed, n + 5) * Dice(seed, n + 6)), half = thick > one * 1.4f ? thick : one * 1.4f;
        const float length = Clamp(now * 0.055f, half * 2.5f, head);
        // White hot, then yellow, orange and dull red. It flickers as it tumbles.
        const float heat = (1.0f - t) * (0.75f + 0.25f * std::sin(age * (30.0f + 50.0f * pick) + pick * 40.0f));
        const Vec colour = Vec{ Clamp(heat * 3.4f, 0, 1.6f), Clamp(heat * heat * 2.4f, 0, 1.3f), Clamp(heat * heat * heat * heat * 1.3f, 0, 0.9f) } * 1.8f;
        const float thinner = Clamp(thick / half + 0.35f, 0, 1), strength = near_ * thinner * Clamp((1.0f - t) * 5.0f, 0, 1) * Clamp((away / radius - 0.3f) * 1.5f, 0, 1);
        const Vec side = Unit(Cross(way, eye - p)) * half, middle = p - way * (length * 0.30f), tail = p - way * length, tip = p + way * half;
        Corner(to, tip - side, -1, 0, colour); Corner(to, tip + side, 1, 0, colour); Corner(to, middle - side, -1, strength, colour);
        Corner(to, middle - side, -1, strength, colour); Corner(to, tip + side, 1, 0, colour); Corner(to, middle + side, 1, strength, colour);
        Corner(to, middle - side, -1, strength, colour); Corner(to, middle + side, 1, strength, colour); Corner(to, tail - side, -1, 0, colour);
        Corner(to, tail - side, -1, 0, colour); Corner(to, middle + side, 1, strength, colour); Corner(to, tail + side, 1, 0, colour);
    }
}

// Burning pieces that drag smoke behind them. Draw with PS_Space3D_Debris_Smoke and trail_blend. Not for missiles.
inline void Smoking_Pieces(std::vector<float>& to, float radius, float seed, float age, Vec eye) {
    const float pace = Pace(radius), smoke_life = pace * 1.05f;
    const int count = radius < 6.0f ? 6 : 10, STEPS = 18;
    for (int i = 0; i < count; i++) {
        const int n = 5000 + i * 8;
        const float burn = pace * (0.7f + 0.9f * Dice(seed, n + 2)), speed = radius * (4.2f + 4.4f * Dice(seed, n + 3)) / pace, slowing = 2.1f / pace;
        const Vec way = Way(seed, n), bend = Way(seed, n + 4) * (radius * 0.30f);
        const float wide = radius * (0.055f + 0.055f * Dice(seed, n + 6));
        struct { Vec left, right; float strength, along, old; } last{};
        for (int k = 0; k <= STEPS; k++) {
            const float back = smoke_life * k / STEPS, then = Clamp(age - back, 0.0f, 1e9f), old = back / smoke_life;
            const float s = Clamp(then, 0, burn), far_ = radius * 0.2f + Thrown(speed, slowing, then), curve = then / pace;
            const Vec p = way * far_ + bend * (curve * curve);
            const Vec next = way * (radius * 0.2f + Thrown(speed, slowing, then + 0.01f)) + bend * ((then + 0.01f) / pace * (then + 0.01f) / pace);
            const Vec side = Unit(Cross(next - p, eye - p)) * (wide * (0.25f + 1.2f * Clamp(old * 9.0f, 0, 1) + 2.4f * old));
            // It stops smoking when it has burnt out; nothing hangs inside the fireball's first moment.
            const float strength = (then < burn ? 1.0f : 0.0f) * std::pow(1.0f - old, 0.9f) * Clamp((age - back) / (0.05f * pace), 0, 1) * (1.0f - 0.55f * s / burn);
            const float fresh = old * 0.9f + 0.13f * Clamp(age / burn, 0, 1);          // its flame dies down
            if (k && (strength > 0.0f || last.strength > 0.0f)) {
                const Vec a{ last.along / radius, last.old, Dice(seed, n + 7) }, b{ far_ / radius, fresh, Dice(seed, n + 7) };
                Corner(to, last.left, -1, last.strength, a); Corner(to, last.right, 1, last.strength, a); Corner(to, p - side, -1, strength, b);
                Corner(to, p - side, -1, strength, b); Corner(to, last.right, 1, last.strength, a); Corner(to, p + side, 1, strength, b);
            }
            last = { p - side, p + side, strength, far_, fresh };
            if (then <= 0.0f)
                break;
        }
    }
}

// ---- the noise volume: 64 x 64 x 64, DXGI_FORMAT_R8G8_UNORM, repeats in all directions. Let the card make its smaller sizes.
const int NOISE_SIZE = 64;
inline std::vector<uint8_t> Noise() {
    const int S = NOISE_SIZE;
    std::vector<uint8_t> out(S * S * S * 2);
    auto dice = [](int x, int y, int z, int n) { return Dice(0.37f, x + y * 64 + z * 4096 + n * 262144); };
    for (int z = 0; z < S; z++) for (int y = 0; y < S; y++) for (int x = 0; x < S; x++) {
        float soft = 0, puff = 0, weight = 0;
        for (int o = 0; o < 3; o++) {
            const int cells = 4 << o;
            const float w = 1.0f / (1 << o), px = (float)x * cells / S, py = (float)y * cells / S, pz = (float)z * cells / S;
            const int cx = (int)px, cy = (int)py, cz = (int)pz;
            const float fx = px - cx, fy = py - cy, fz = pz - cz, sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy), sz = fz * fz * (3 - 2 * fz);
            float value = 0, nearest = 9;
            for (int k = -1; k <= 1; k++) for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) {
                const int gx = (cx + i + cells) % cells, gy = (cy + j + cells) % cells, gz = (cz + k + cells) % cells;
                if (i >= 0 && j >= 0 && k >= 0)
                    value += dice(gx, gy, gz, o * 4) * (i ? sx : 1 - sx) * (j ? sy : 1 - sy) * (k ? sz : 1 - sz);
                const float dx = i + dice(gx, gy, gz, o * 4 + 1) - fx, dy = j + dice(gx, gy, gz, o * 4 + 2) - fy, dz = k + dice(gx, gy, gz, o * 4 + 3) - fz;
                const float d = dx * dx + dy * dy + dz * dz;
                if (d < nearest) nearest = d;
            }
            soft += value * w; puff += (1.0f - std::sqrt(nearest)) * w; weight += w;
        }
        out[(z * S * S + y * S + x) * 2] = (uint8_t)(255 * Clamp((soft / weight - 0.5f) * 1.7f + 0.5f, 0, 1));
        out[(z * S * S + y * S + x) * 2 + 1] = (uint8_t)(255 * Clamp((puff / weight - 0.48f) * 1.9f + 0.5f, 0, 1));
    }
    return out;
}

}
