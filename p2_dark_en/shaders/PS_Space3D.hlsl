#include "Space3D.hlsli"

// The game's own colour method: texture colour number and light level pick a colour number from a shade table, which
// the palette turns into a colour. Here neighbouring texels and light levels are blended after that, not before.
Texture2D<float> colour_map : register(t0);
Texture2D<float> shade_table : register(t1);
Texture2D<float4> palette : register(t2);

uint Index(float value) {
    return (uint)(value * 255.0f + 0.5f);
}

float4 Palette(uint index) {
    return float4(palette.Load(int3(index, 0, 0)).rgb, 1.0f);
}

float4 Shaded(uint texel, float light) {
    float4 colour = Palette(texel);
    if (has_shade) {
        uint row = (uint)light;
        uint next = min(row + 1, 63);
        float4 dark = Palette(Index(shade_table.Load(int3(texel, row, 0))));
        float4 bright = Palette(Index(shade_table.Load(int3(texel, next, 0))));
        colour = lerp(dark, bright, light - row);
    }
    return colour;
}

float4 Texel(int2 at, float light) {
    // Textures repeat. "at" is never more than one texel outside.
    int2 size = (int2)texture_size;
    at += size * (at < 0) - size * (at >= size);
    uint texel = Index(colour_map.Load(int3(at, 0)));
    // Colour 0 is see-through.
    return texel == 0 ? float4(0.0f, 0.0f, 0.0f, 0.0f) : Shaded(texel, light);
}

float4 Bilinear(float2 uv, float light) {
    float2 at = frac(uv) * texture_size - 0.5f;
    int2 corner = (int2)floor(at);
    float2 part = at - corner;
    return lerp(lerp(Texel(corner, light), Texel(corner + int2(1, 0), light), part.x),
        lerp(Texel(corner + int2(0, 1), light), Texel(corner + int2(1, 1), light), part.x), part.y);
}

float Light_Level(float3 normal, float3 view) {
    float level = surface.x;
    float3 eye = normalize(-view);
    for (uint i = 0; i < light_count; i++) {
        float3 direction = lights[i].direction;
        float intensity = lights[i].intensity;
        if (lights[i].type != 1.0f) {
            float3 offset = lights[i].position - view;
            float distance = max(length(offset), 0.0001f);
            offset /= distance;
            intensity = 1.0f / max(dot(lights[i].attenuation, float3(1.0f, distance, distance * distance)), 0.0001f);
            if (lights[i].type == 2.0f)
                intensity *= saturate((dot(offset, normalize(direction)) - lights[i].cos_outer) / max(lights[i].cos_inner - lights[i].cos_outer, 0.0001f));
            direction = offset;
        }
        else
            direction = normalize(direction);

        float facing = dot(normal, direction);
        if (facing <= 0.0f)
            continue;
        level += facing * surface.y * intensity;
        float shine = dot(normal, normalize(direction + eye));
        if (surface.z > 0.0f && shine > 0.6172f)
            level += shine * surface.z * intensity / (surface.w - surface.w * shine + shine);
    }
    return saturate(level);
}

// When the texture is smaller on screen than its own size, average several places in the pixel.
float3 Surface_Colour(float2 uv, float light) {
    float2 dx = ddx(uv), dy = ddy(uv);
    float size = max(length(dx * texture_size), length(dy * texture_size));
    float4 colour;
    [branch] if (size > 1.0f) {
        colour = 0.0f;
        [unroll] for (int y = 0; y < 3; y++)
            [unroll] for (int x = 0; x < 3; x++)
                colour += Bilinear(uv + dx * ((x - 1) / 3.0f) + dy * ((y - 1) / 3.0f), light);
        colour /= 9.0f;
    }
    else
        colour = Bilinear(uv, light);

    clip(colour.a - 0.5f);
    return colour.rgb / colour.a;
}

float3 Plain_Colour(float light) {
    return (has_shade ? Shaded((uint)shade_base, light) : lerp(Palette((uint)light), Palette((uint)light + 1), frac(light))).rgb;
}

float4 PS_Space3D(VS_OUT input, bool is_front : SV_IsFrontFace) : SV_Target {
    float3 normal = normalize(input.normal);
    if (!is_front)
        normal = -normal;

    float light = shade_base;
    if (is_lit)
        light += shade_range * Light_Level(normal, input.view);
    if (!has_texture)
        return float4(Plain_Colour(light), 1.0f);
    return float4(Surface_Colour(input.uv, clamp(light, 0.0f, 63.0f)), 1.0f);
}
