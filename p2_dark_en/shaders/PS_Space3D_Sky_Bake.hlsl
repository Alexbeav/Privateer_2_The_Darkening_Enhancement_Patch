#include "Space3D_Sky.hlsli"

// The clouds and the Milky Way, made once for a place in space, on the six sides of a cube.
// Alpha is how much of the stars behind gets through.

float Noise(float3 p) {
    const float3 cell = floor(p);
    float3 f = p - cell;
    f = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
    const float2 o = float2(0.0f, 1.0f);
    return lerp(lerp(lerp(Hash(cell + o.xxx), Hash(cell + o.yxx), f.x), lerp(Hash(cell + o.xyx), Hash(cell + o.yyx), f.x), f.y),
        lerp(lerp(Hash(cell + o.xxy), Hash(cell + o.yxy), f.x), lerp(Hash(cell + o.xyy), Hash(cell + o.yyy), f.x), f.y), f.z);
}

float Layers(float3 p, int count) {
    float sum = 0.0f, part = 0.5f, all = 0.0f;
    [loop] for (int i = 0; i < count; i++) {
        sum += Noise(p) * part;
        all += part;
        part *= 0.52f;
        p = p.yzx * 2.03f + 17.17f;
    }
    return sum / all;
}

float3 Direction(float2 at) {
    switch (face) {
    case 0: return float3(1.0f, -at.y, -at.x);
    case 1: return float3(-1.0f, -at.y, at.x);
    case 2: return float3(at.x, 1.0f, at.y);
    case 3: return float3(at.x, -1.0f, -at.y);
    case 4: return float3(at.x, -at.y, 1.0f);
    default: return float3(-at.x, -at.y, -1.0f);
    }
}

float4 PS_Space3D_Sky_Bake(float4 position : SV_Position) : SV_Target {
    const float3 dir = normalize(Direction(position.xy / size * 2.0f - 1.0f));

    // The Milky Way: a band of stars too faint to see one by one, with dark dust along its middle.
    const float height = dot(dir, GALAXY_POLE) + (Layers(dir * 2.3f + 5.0f, 3) - 0.5f) * 0.12f;
    const float heart = saturate(dot(dir, GALAXY_HEART) * 0.5f + 0.5f);
    const float band = exp(-height * height / lerp(0.012f, 0.045f, heart * heart));
    const float patches = Layers(dir * 7.0f + 31.0f, 6);
    const float lane = exp(-height * height / 0.0035f) * smoothstep(0.38f, 0.62f, Layers(dir * 5.0f + 77.0f, 6));
    float3 colour = lerp(float3(0.30f, 0.36f, 0.50f), float3(0.62f, 0.50f, 0.38f), pow(heart, 5.0f));
    colour *= band * (0.24f + 0.62f * pow(heart, 4.0f)) * smoothstep(0.15f, 0.85f, patches) * (1.0f - 0.85f * lane);
    float through = 1.0f - 0.6f * lane * band;

    [loop] for (uint i = 0; i < cloud_count; i++) {
        const float inside = cloud_info[i].x, strength = cloud_info[i].y;
        const float3 at = dir + cloud_info[i].z * 13.7f;
        // Bent by itself, so it has streaks and curls and not just lumps.
        const float3 bend = float3(Layers(at * 1.7f, 4), Layers(at * 1.7f + 9.2f, 4), Layers(at * 1.7f + 21.4f, 4)) - 0.5f;
        const float thick = Layers(at * 2.1f + bend * 2.6f, 7);
        const float fine = Layers(at * 6.0f + bend * 4.5f + 3.0f, 6);
        const float facing = dot(dir, cloud_place[i].xyz) + (thick - 0.5f) * 0.55f;
        const float edge = cloud_place[i].w;
        const float mask = max(smoothstep(edge, lerp(edge, 1.0f, 0.75f), facing), inside * 0.85f);
        const float gas = smoothstep(0.40f, 0.80f, thick) * mask;
        const float dust = smoothstep(0.50f, 0.72f, fine) * smoothstep(0.35f, 0.6f, thick) * mask;
        const float mixed = smoothstep(0.32f, 0.68f, Layers(at * 1.3f + bend * 1.5f + 50.0f, 4));
        float3 light = lerp(cloud_colour[i * 2].rgb, cloud_colour[i * 2 + 1].rgb, mixed) * gas * (0.35f + 1.3f * gas * fine);
        light += float3(1.0f, 0.9f, 0.85f) * pow(gas, 5.0f) * fine * 0.35f;
        colour = colour * (1.0f - 0.75f * dust * strength) + light * strength * (1.0f - 0.7f * dust);
        through *= 1.0f - saturate(0.55f * gas + 0.75f * dust) * strength;
    }
    return float4(colour, through);
}
