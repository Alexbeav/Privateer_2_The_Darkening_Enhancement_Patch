#include "Space3D_Weapon.hlsli"
// One explosion: flash, fireball that cools into smoke, shockwave. The box is centred on the explosion, along any fixed axes.
// size.x: radius of what blew up. size.y: pace in seconds (Blast_Pace). time: age in seconds. value: 0 ship, 1 missile (less smoke).
// style: 0 with shockwave, 1 without (the later parts of a large explosion).
// tint: direction to the sun in the box's axes, length 1. strength: 1, or 0 for no light at all (still smoke).
// Two outputs: light to add, and how much of what is behind still shows. Blend ONE / SRC1_COLOR, alpha ONE / SRC1_ALPHA.

Texture3D<float2> noise : register(t0);         // Blast_Noise: soft noise, puffs
SamplerState repeat : register(s0);             // linear, wrap in all three directions

struct BLAST {
    float4 light : SV_Target0;
    float4 through : SV_Target1;
};

float3 Fire(float heat) {
    const float h = saturate(heat);
    return float3(smoothstep(0.04f, 0.55f, h), 0.80f * pow(abs(h), 1.9f), 0.55f * pow(abs(h), 4.2f)) * (0.35f + 3.6f * h * h * h);
}

BLAST PS_Space3D_Explosion(float4 position : SV_Position, float3 at : TEXCOORD0) {
    BLAST output;
    const float3 ray = normalize(at - eye);
    const float R = size.x, age = time / size.y;
    const float grown = 1.0f - exp(-5.0f * age);
    const float ball = R * (0.50f + 0.72f * grown + 0.20f * age);                // radius of the fireball, later of the smoke
    const float away = length(eye), pixel = Pixel(ray);
    const float middle = -dot(eye, ray);                                         // distance along the ray to the point nearest the centre
    const float3 near = eye + ray * middle;
    const float miss = length(near);
    const float seen = lerp(0.045f, 1.0f, smoothstep(0.6f, 3.4f, away / R));      // an explosion at the camera must not blind the player

    // ---- fire and smoke, front to back through a ball a little larger than the fireball
    float3 fire = 0.0f, smoke = 0.0f;
    float through = 1.0f, through_middle = 1.0f;
    const float reach = ball * 1.50f + pixel;
    const float half_way = sqrt(max(reach * reach - miss * miss, 0.0f));
    const float from = max(middle - half_way, 0.0f), to = middle + half_way;
    if (half_way > 0.0f && to > 0.0f) {
        const int STEPS = 30;
        const float step_size = (to - from) / STEPS;
        const float often = 0.40f * pow(max(R, 0.01f) / 3.0f, 0.22f) * (1.0f - 0.32f * style);                        // larger explosions have finer puffs for their size
        const float level = max(log2(pixel / ball * often * 64.0f), 0.0f);
        const float3 offset = float3(seed * 7.3f, seed * 3.7f, seed * 5.9f), drift = float3(0.05f, 0.09f, -0.04f) * age;
        const float cooling = exp(-(2.1f + 0.9f * value) * age);
        const float torn = smoothstep(0.55f, 2.9f - 1.3f * value, age);
        const float hollow = 0.55f * smoothstep(0.35f, 1.8f, age);
        const float thick = (7.5f - 3.5f * value) / ball * lerp(0.09f, 1.0f, smoothstep(0.7f, 1.7f, away / ball)) * (1.0f - torn * torn);
        const float shake = frac(52.9829189f * frac(dot(position.xy, float2(0.06711056f, 0.00583715f))));
        [loop] for (int i = 0; i < STEPS; i++) {
            const float along = from + (i + shake) * step_size;
            const float3 q = (eye + ray * along) / ball;
            // Uneven from the start: some sides are thrown further than others.
            const float lump = noise.SampleLevel(repeat, q / max(length(q), 0.3f) * 0.17f + offset.zxy, 1.0f).x;
            const float u = length(q) / (0.66f + 0.62f * lump);
            const float2 large = noise.SampleLevel(repeat, q * often + offset + drift, level);
            const float2 fine = noise.SampleLevel(repeat, q * often * 3.3f - offset + drift * 2.5f, level + 1.72f);
            const float puffs = 0.72f * large.y + 0.28f * fine.y;
            const float edge = u + (0.5f - puffs) * 1.05f + (0.5f - fine.x) * 0.22f;
            float dense = smoothstep(1.0f, 0.70f, edge) * smoothstep(hollow - 0.45f, hollow + 0.25f, u + 0.25f * large.x);
            dense = saturate(dense - torn * (1.25f - 0.9f * puffs)) * smoothstep(1.48f, 1.25f, length(q));       // nothing is cut at the end of the ball
            if (dense > 0.003f) {
                // The gaps between the puffs stay hot longest.
                const float heat = cooling * (1.18f + 0.55f * (1.0f - u) + (0.52f - puffs) * 2.3f + (fine.x - 0.5f) * 0.5f);
                const float shade = noise.SampleLevel(repeat, (q + tint * 0.30f) * often + offset + drift, level).y;
                const float sun = saturate(1.35f - 1.5f * smoothstep(1.05f, 0.55f, length(q + tint * 0.30f) + (0.5f - shade) * 1.05f)) * (0.5f + 0.5f * saturate(dot(q, tint) + 0.5f));
                const float3 lit = float3(0.36f, 0.335f, 0.315f) * (float3(1.0f, 0.97f, 0.90f) * sun + float3(0.09f, 0.11f, 0.15f)) + float3(0.55f, 0.20f, 0.05f) * cooling * cooling;
                const float stopped = 1.0f - exp(-dense * thick * step_size);
                fire += Fire(heat) * stopped * through;
                smoke += lit * stopped * through;
                through *= 1.0f - stopped;
            }
            if (along < middle)
                through_middle = through;
            if (through < 0.015f)
                break;
        }
    }

    // ---- flash: hides the moment the model disappears
    const float r = miss / R;
    const float behind = middle > 0.0f ? 1.0f : exp(-away * away / (R * R));      // the centre is behind the camera
    const float flash = exp(-age * 15.0f), wide = 0.80f + 0.7f * saturate(age * 6.0f) + pixel / R;
    const float fall = saturate(1.0f - r / 4.0f);
    const float core = exp(-r * r / (wide * wide)) * flash * 7.0f;
    float3 light = float3(pow(abs(core), 0.9f), 0.85f * pow(abs(core), 1.5f), 0.60f * pow(abs(core), 2.4f));      // white in the middle, orange outside
    light += float3(1.0f, 0.40f, 0.10f) * fall * fall * fall * fall / (0.35f + r) * (flash * 1.0f + 0.16f * exp(-age * 3.2f));
    light *= behind;

    // ---- shockwave: a thin shell, and a flat ring for ships
    const float run = saturate(age / 0.85f), left = 1.0f - run;
    if (run < 1.0f && style < 0.5f) {
        const float front = R * (0.7f + 3.3f * (1.0f - pow(max(left, 0.0f), 2.4f)));
        const float thin = R * (0.035f + 0.10f * run) + pixel;
        const float outside = (miss - front) / thin;
        const float shell = outside > 0.0f ? exp(-outside * outside * 4.0f) : exp(outside * 1.1f);
        light += float3(0.45f, 0.62f, 1.0f) * shell * left * left * 0.24f * behind;
        const float3 up = normalize(float3(sin(seed * 41.0f) * 0.55f, 1.0f, cos(seed * 23.0f) * 0.55f));
        const float slope = dot(ray, up), hit = -dot(eye, up) / (abs(slope) < 0.02f ? (slope < 0.0f ? -0.02f : 0.02f) : slope);
        if (hit > 0.0f && value < 0.5f) {
            const float3 p = eye + ray * hit;
            const float ring_front = front * 1.02f, width = R * (0.10f + 0.34f * run) + pixel;
            const float d = (length(p) - ring_front) / width;
            const float uneven = 0.20f + 1.6f * noise.SampleLevel(repeat, normalize(p) * 0.80f + seed, 0.5f).x;
            const float ring = (d > 0.0f ? exp(-d * d * 40.0f) : exp(d * 1.5f)) * uneven * saturate(4.2f - length(p) / R);
            light += lerp(float3(0.55f, 0.75f, 1.0f), float3(1.0f, 0.48f, 0.16f), saturate(run * 1.5f)) * ring * left * left * 1.5f * (hit > middle ? through_middle : 1.0f);
        }
    }

    const float3 bright = 1.0f - exp(-(fire * 1.5f + light) * strength * seen);
    output.light = float4(bright + smoke * (1.0f - bright), saturate(max(bright.r, max(bright.g, bright.b)) * 0.75f));
    output.through = through;
    return output;
}
