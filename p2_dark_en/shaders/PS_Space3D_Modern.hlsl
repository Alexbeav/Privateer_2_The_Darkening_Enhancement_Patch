// The game's own colours with newer lighting: shadows, some light on the dark side, shine, light from explosions.
// The alpha it writes is how much the pixel glows.
#define PS_Space3D PS_Space3D_Classic
#include "PS_Space3D.hlsl"
#undef PS_Space3D

Texture2D<float> shadow_map : register(t3);
SamplerComparisonState shadow_sampler : register(s0);

struct POINT_LIGHT {
    float3 position;
    float reach;
    float3 colour;
    float pad;
};

cbuffer Scene : register(b1) {
    POINT_LIGHT points[8];
    uint point_count;
    uint has_mirrors;       // cockpit glass mirrors its surroundings
    uint2 scene_pad;
};

float Shadow(float3 view, float3 normal) {
    if (!has_shadow)
        return 1.0f;
    float4 from = float4(view + normal * shadow_area.w, 1.0f);
    float2 at = float2(dot(from, shadow_u), dot(from, shadow_v));
    if (any(abs(at) >= 1.0f))
        return 1.0f;
    float2 low = shadow_area.xy + shadow_texel * 2.0f, high = shadow_area.xy + shadow_area.z - shadow_texel * 2.0f;
    float2 uv = shadow_area.xy + float2(at.x * 0.5f + 0.5f, 0.5f - at.y * 0.5f) * shadow_area.z;
    float depth = dot(from, shadow_z) + 0.0015f;
    float sum = 0.0f;
    [unroll] for (int y = 0; y < 4; y++)
        [unroll] for (int x = 0; x < 4; x++)
            sum += shadow_map.SampleCmpLevelZero(shadow_sampler, clamp(uv + (float2(x, y) - 1.5f) * shadow_texel, low, high), depth);
    return sum / 16.0f;
}

float Glow(float3 colour, float from, float to) {
    return smoothstep(from, to, max(colour.r, max(colour.g, colour.b)));
}

// A mirror picture of empty space, made from where the main light is, so it stays in place as a ship turns.
float3 Surroundings(float3 to, float3 to_light) {
    float t = dot(to, to_light);
    return lerp(float3(0.015f, 0.025f, 0.05f), float3(0.34f, 0.44f, 0.60f), smoothstep(-0.35f, 0.95f, t))
        + float3(0.42f, 0.50f, 0.60f) * exp(-pow(abs(t - 0.22f) / 0.085f, 2.0f))
        + float3(1.6f, 1.5f, 1.35f) * pow(saturate(t), 160.0f);
}

float4 PS_Space3D_Modern(VS_OUT input, bool is_front : SV_IsFrontFace) : SV_Target {
    if (!is_lit || !is_main) {
        float4 plain = PS_Space3D_Classic(input, is_front);
        return float4(plain.rgb, is_main ? Glow(plain.rgb, 0.35f, 0.9f) : 0.0f);
    }

    float3 normal = normalize(input.normal);
    if (!is_front)
        normal = -normal;
    float3 eye = normalize(-input.view);

    float level = surface.x, shine = 0.0f;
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
        float facing = dot(normal, direction);
        if (facing <= 0.0f)
            continue;
        if (i == main_light)
            intensity *= Shadow(input.view, normal);
        level += facing * surface.y * intensity;
        shine += intensity * pow(saturate(dot(normal, normalize(direction + eye))), 48.0f);
    }

    float ahead = saturate(dot(normal, eye));
    float fill = 0.05f + 0.09f * ahead + 0.12f * pow(1.0f - ahead, 3.0f);
    float total = saturate(level * 1.15f + fill * saturate(1.0f - level));
    // The dark side is cool and dim, the lit side warm and half as bright again.
    float3 tint = lerp(float3(0.80f, 0.92f, 1.18f), float3(1.66f, 1.58f, 1.47f), smoothstep(0.1f, 0.9f, level / (level + fill)));

    float light = shade_base + shade_range * total, full = shade_base + shade_range * 0.75f;
    float3 colour, albedo;
    if (has_texture) {
        colour = Surface_Colour(input.uv, clamp(light, 0.0f, 63.0f));
        albedo = Surface_Colour(input.uv, clamp(full, 0.0f, 63.0f));
    }
    else {
        colour = Plain_Colour(light);
        albedo = Plain_Colour(full);
    }
    colour *= tint;
    colour += min(shine, 1.0f) * 0.35f * (0.25f + dot(albedo, float3(0.3f, 0.5f, 0.2f)));

    [branch] if (has_mirrors) {
    // Our own ships mark their cockpit glass with this shine.
    if (main_light < light_count && surface.z > 0.96f && surface.z < 0.98f && abs(surface.w - 97.0f) < 0.5f) {
        float3 hue = albedo / max(max(albedo.r, max(albedo.g, albedo.b)), 0.05f);
        float3 tinted = 0.25f + 0.75f * hue;
        tinted += (1.0f - tinted) * pow(1.0f - ahead, 3.0f);
        float3 seen = Surroundings(reflect(-eye, normal), normalize(lights[main_light].direction));
        colour = colour * 0.55f + seen * tinted * (0.55f + 0.45f * pow(1.0f - ahead, 4.0f));
    }
    }

    for (uint p = 0; p < point_count; p++) {
        float3 offset = points[p].position - input.view;
        float distance = max(length(offset), 0.0001f);
        float near = saturate(1.0f - distance / points[p].reach);
        colour += albedo * points[p].colour * (near * near * saturate(dot(normal, offset / distance) * 0.8f + 0.2f));
    }
    // Above 0.7 it levels off, so that bright hulls keep their detail.
    float3 over = max(colour - 0.7f, 0.0f);
    float glow = 0.5f * Glow(colour, 1.0f, 1.4f);
    return float4(min(colour, 0.7f) + 0.3f * over / (over + 0.45f), glow);
}
