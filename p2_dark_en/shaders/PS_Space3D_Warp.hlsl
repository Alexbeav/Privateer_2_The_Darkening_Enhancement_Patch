#include "Space3D_Weapon.hlsli"
// Light of a jump. style 0: a ship jumps away. The box is centred on the ship, along the axes of the world. size.x: radius of the ship,
// tint: where it went, length 1. style 1: the surface inside a jump gate, which lies flat in x and y. size.x: its radius.
// Only adds light. The bending of what is behind is done in PS_Space3D_Finish.hlsl.

Texture3D<float2> noise : register(t0);
SamplerState repeat : register(s0);             // linear, wrap in all three directions

float4 Gate(float3 ray) {
    if (abs(ray.z) < 0.0001f)
        return 0.0f;
    const float hit = -eye.z / ray.z;
    if (hit <= 0.0f)
        return 0.0f;
    const float2 p = (eye.xy + ray.xy * hit) / size.x;
    const float r = length(p);
    if (r > 1.0f)
        return 0.0f;
    // Drawn into a slow whirl, finer near the middle.
    const float turn = 0.9f / (0.25f + r) + time * 0.22f;
    const float2 q = float2(p.x * cos(turn) - p.y * sin(turn), p.x * sin(turn) + p.y * cos(turn));
    const float large = noise.Sample(repeat, float3(q * 0.55f, time * 0.035f)).x;
    const float fine = noise.Sample(repeat, float3(q * 1.9f, 0.4f - time * 0.06f)).x;
    const float threads = pow(saturate(1.0f - abs(large + 0.45f * (fine - 0.5f) - 0.5f) * 5.0f), 3.0f);
    const float edge = smoothstep(1.0f, 0.93f, r);
    const float rim = exp(-(1.0f - r) * 14.0f);
    const float light = (0.05f + 0.34f * threads * (0.35f + 0.65f * r) + 0.55f * rim) * edge;
    // Calm for a pilot about to fly through it.
    const float near = smoothstep(0.02f, 0.5f, hit / size.x);
    return float4(lerp(float3(0.16f, 0.42f, 1.0f), float3(0.62f, 0.85f, 1.0f), threads * 0.7f) * light * lerp(0.4f, 1.0f, near), light * 0.5f);
}

struct WARP {
    float4 light : SV_Target0;
    float4 through : SV_Target1;
};

WARP PS_Space3D_Warp(float4 position : SV_Position, float3 at : TEXCOORD0) {
    WARP output;
    output.through = 1.0f;
    const float3 ray = normalize(at - eye);
    if (style > 0.5f) {
        output.light = Gate(ray);
        return output;
    }
    const float R = size.x, pixel = Pixel(ray), middle = -dot(eye, ray);
    const float miss = length(eye + ray * max(middle, 0.0f));

    // The flash where the ship was.
    const float flash = exp(-time * 11.0f);
    const float wide = R * (0.55f + 0.9f * saturate(time * 5.0f)) + pixel;
    const float core = exp(-miss * miss / (wide * wide)) * flash * 3.2f;
    float3 light = float3(0.62f, 0.82f, 1.0f) * core + float3(0.20f, 0.45f, 1.0f) * flash * 0.5f / (1.0f + miss * miss / (R * R * 2.0f));

    // A thread of light runs off the way it went.
    const float head = R * 22.0f * (1.0f - exp(-time * 14.0f)), tail = min(R * 24.0f * smoothstep(0.05f, 0.42f, time), head);
    const float b = dot(ray, tint), d = dot(ray, eye), e = dot(tint, eye);
    const float along = clamp((e - b * d) / max(1.0f - b * b, 0.0001f), tail, head);
    const float ahead = max(dot(tint * along - eye, ray), 0.0f);
    const float aside = length(eye + ray * ahead - tint * along);
    const float thin = R * 0.10f * (1.0f - 0.7f * saturate(time * 2.4f)) + pixel;
    const float left = saturate(1.0f - time / 0.45f);
    light += (float3(0.80f, 0.92f, 1.0f) * exp(-aside * aside / (thin * thin)) * 1.8f + float3(0.18f, 0.42f, 1.0f) * 0.30f / (1.0f + aside * aside / (thin * thin * 16.0f))) * left * left;

    // A ring across it, closing the hole.
    const float run = saturate(time / 0.75f), slope = dot(ray, tint);
    const float hit = -dot(eye, tint) / (abs(slope) < 0.02f ? (slope < 0.0f ? -0.02f : 0.02f) : slope);
    if (hit > 0.0f && run < 1.0f) {
        const float3 p = eye + ray * hit;
        const float front = R * (0.5f + 2.6f * (1.0f - pow(1.0f - run, 2.6f))), width = R * (0.05f + 0.22f * run) + pixel;
        const float o = (length(p) - front) / width;
        const float uneven = 0.35f + 1.3f * noise.SampleLevel(repeat, normalize(p) * 0.8f + seed, 0.5f).x;
        light += float3(0.32f, 0.58f, 1.0f) * (o > 0.0f ? exp(-o * o * 20.0f) : exp(o * 1.3f)) * uneven * (1.0f - run) * (1.0f - run) * 1.1f;
    }
    // Nothing is cut at the sides of the box.
    light *= smoothstep(24.0f, 18.0f, miss / R) * strength * smoothstep(0.3f, 2.5f, length(eye) / R);
    const float3 bright = 1.0f - exp(-light);
    output.light = float4(bright, saturate(bright.b * 0.7f));
    return output;
}
