// A ship with surface maps from a mod: full colour, bumps, roughness, metal and lights.
// Worked out in linear light and turned into screen colours at the end.
#define PS_Space3D_Modern PS_Space3D_Modern_Unused
#include "PS_Space3D_Modern.hlsl"
#undef PS_Space3D_Modern

Texture2D<float4> colour_picture : register(t4);    // read as sRGB
Texture2D<float4> normal_picture : register(t5);    // green is towards the top edge of the picture
Texture2D<float4> surface_picture : register(t6);   // red: open to light, green: roughness, blue: metal
Texture2D<float4> glow_picture : register(t7);      // read as sRGB
SamplerState surface_sampler : register(s2);

static const float PI = 3.14159265f;

// The direction of growing u and v over the surface comes from the neighbouring pixels, so mirrored halves are right too.
float3 Bumped(float3 normal, float3 view, float2 uv) {
    float3 right = ddx(view), down = ddy(view);
    float2 uv_right = ddx(uv), uv_down = ddy(uv);
    float3 a = cross(down, normal), b = cross(normal, right);
    float side = dot(a, right) < 0.0f ? -1.0f : 1.0f;
    float3 along_u = (a * uv_right.x + b * uv_down.x) * side;
    float3 along_v = (a * uv_right.y + b * uv_down.y) * side;
    float longest = max(dot(along_u, along_u), dot(along_v, along_v));
    if (!(longest > 0.0f))
        return normal;
    float3 bump = normal_picture.Sample(surface_sampler, uv).xyz * 2.0f - 1.0f;
    float scale = 1.0f / sqrt(longest);
    return normalize(along_u * (bump.x * scale) - along_v * (bump.y * scale) + normal * max(bump.z, 0.05f));
}

// How much a metal or shiny surface mirrors its surroundings (Karis' fit).
float3 Mirrored(float3 face_on, float rough, float ahead) {
    float4 r = rough * float4(-1.0f, -0.0275f, -0.572f, 0.022f) + float4(1.0f, 0.0425f, 1.04f, -0.04f);
    float a = min(r.x * r.x, exp2(-9.28f * ahead)) * r.x + r.y;
    float2 ab = float2(-1.04f, 1.04f) * a + r.zw;
    return face_on * ab.x + ab.y;
}

// Faction paint, only in colour pictures made for it: their alpha is never 255. The lower it is, the more of the blue or red
// there is paint, which takes the colour the ship's own shade table gives it. At 254 it is bare metal. Greys follow the table
// too, because one table turns them blue.
float3 Ramp(uint first, float place, bool is_shaded, float level) {
    place = clamp(place, 1.0f, 30.0f);
    uint at = first + (uint)place, row = (uint)clamp(shade_base + shade_range * level, 0.0f, 63.0f);
    uint2 texel = uint2(at, at + 1);
    if (is_shaded)
        texel = uint2(Index(shade_table.Load(int3(texel.x, row, 0))), Index(shade_table.Load(int3(texel.y, row, 0))));
    return pow(abs(lerp(Palette(texel.x).rgb, Palette(texel.y).rgb, frac(place))), 2.2f);
}

bool Has_Paint(float4 picture) {
    return has_shade && picture.a <= 0.998f;
}

float Tone(float3 colour) {
    return pow(max(dot(colour, float3(0.2126f, 0.7152f, 0.0722f)), 0.0f), 1.0f / 2.2f);
}

float3 Paint(float4 picture, float level) {
    float tone = Tone(picture.rgb), blue = saturate((picture.b - picture.r) * 12.0f + 0.5f);
    return lerp(Ramp(96, tone * 38.5f - 3.2f, true, level), Ramp(64, tone * 54.3f - 4.1f, true, level), blue) * 0.92f;
}

float3 Faction(float4 picture) {
    if (!Has_Paint(picture))
        return picture.rgb;
    float tone = Tone(picture.rgb), painted = 1.0f - picture.a;
    float3 grey = Ramp(224, tone * 31.0f, false, 0.75f), bare = picture.rgb * Ramp(224, tone * 31.0f, true, 0.75f) / max(grey, 0.0001f);
    if (painted < 0.004f)
        return bare;
    float3 metal = dot(bare, float3(0.2126f, 0.7152f, 0.0722f));      // under worn paint there is metal, not the paint of another faction
    return lerp(lerp(bare, metal, saturate(painted * 4.0f)), Paint(picture, 0.75f), painted);
}

float4 PS_Space3D_Surface(VS_OUT input, bool is_front : SV_IsFrontFace) : SV_Target {
    float3 flat_normal = normalize(input.normal);
    if (!is_front)
        flat_normal = -flat_normal;
    float3 normal = Bumped(flat_normal, input.view, input.uv);
    float3 eye = normalize(-input.view);

    float4 picture = colour_picture.Sample(surface_sampler, input.uv);
    float3 paint = Faction(picture);
    float3 parts = surface_picture.Sample(surface_sampler, input.uv).rgb;
    float open = parts.r, rough = clamp(parts.g, 0.05f, 1.0f), metal = parts.b;
    float3 matt = paint * (1.0f - metal), face_on = lerp(0.04f, paint, metal);
    float ahead = saturate(dot(normal, eye)) + 0.0001f;

    float level = surface.x;
    float3 light = 0.0f, to_main = float3(0.0f, 1.0f, 0.0f);
    float a = max(rough * rough, 0.012f), k = (rough + 1.0f) * (rough + 1.0f) * 0.125f;
    for (uint i = 0; i < light_count; i++) {
        float3 direction = lights[i].direction;
        float intensity = lights[i].intensity;
        if (lights[i].type != 1.0f) {
            float3 offset = lights[i].position - input.view;
            float distance = max(length(offset), 0.0001f);
            offset /= distance;
            intensity = 1.0f / max(dot(lights[i].attenuation, float3(1.0f, distance, distance * distance)), 0.0001f);
            if (lights[i].type == 2.0f)
                intensity *= saturate((dot(offset, normalize(direction)) - lights[i].cos_outer) / max(lights[i].cos_inner - lights[i].cos_outer, 0.0001f));
            direction = offset;
        }
        else
            direction = normalize(direction);
        if (i == main_light)
            to_main = direction;
        float facing = dot(normal, direction);
        if (facing <= 0.0f)
            continue;
        if (i == main_light)
            intensity *= Shadow(input.view, flat_normal) * saturate(dot(flat_normal, direction) * 8.0f);
        level += facing * surface.y * intensity;
        float3 middle = normalize(direction + eye);
        float across = saturate(dot(normal, middle));
        float spread = across * across * (a * a - 1.0f) + 1.0f;
        float shine = a * a / (spread * spread) * 0.25f / ((facing * (1.0f - k) + k) * (ahead * (1.0f - k) + k));
        float3 mirrored = face_on + (1.0f - face_on) * pow(1.0f - saturate(dot(eye, middle)), 5.0f);
        light += (matt * (1.0f - mirrored) * surface.y + mirrored * min(shine, 60.0f)) * (facing * intensity) * float3(3.0f, 2.75f, 2.4f);
    }

    // What little light comes from everywhere else, and what the surface mirrors of it.
    light += matt * open * (surface.x + float3(0.030f, 0.040f, 0.062f) * (1.0f + 0.5f * normal.y));
    float3 seen = pow(max(Surroundings(reflect(-eye, normal), to_main), 0.0f), 2.2f);
    float3 blurred = lerp(float3(0.02f, 0.03f, 0.05f), float3(0.10f, 0.14f, 0.21f), dot(reflect(-eye, normal), to_main) * 0.5f + 0.5f);
    light += lerp(seen, blurred, saturate(rough * 1.8f)) * Mirrored(face_on, rough, ahead) * lerp(open, 1.0f, 0.3f) * 1.6f;

    for (uint p = 0; p < point_count; p++) {
        float3 offset = points[p].position - input.view;
        float distance = max(length(offset), 0.0001f);
        float near = saturate(1.0f - distance / points[p].reach);
        light += paint * points[p].colour * (near * near * saturate(dot(normal, offset / distance) * 0.8f + 0.2f) * 1.5f);
    }

    float3 lamps = glow_picture.Sample(surface_sampler, input.uv).rgb;
    light += lamps * 2.5f;

    float3 screen = saturate(light * (2.51f * light + 0.03f) / (light * (2.43f * light + 0.59f) + 0.14f));
    screen = pow(screen, 1.0f / 2.2f);
    // Some tables keep paint bright in the dark. It is never darker here than with the game's own pictures.
    [branch] if (Has_Paint(picture) && picture.a < 0.9f) {
        float fill = 0.05f + 0.09f * ahead + 0.12f * pow(saturate(1.0f - ahead), 3.0f), total = saturate(level * 1.15f + fill * saturate(1.0f - level));
        float3 own = pow(abs(Paint(picture, total)), 1.0f / 2.2f) * float3(0.80f, 0.92f, 1.18f);
        screen = max(screen, own * (open * (1.0f - picture.a)));
    }
    float glow = max(Glow(lamps, 0.02f, 0.5f) * 0.8f, 0.4f * Glow(light, 2.0f, 8.0f));
    return float4(screen, glow);
}
