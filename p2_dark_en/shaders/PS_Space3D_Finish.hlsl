#include "Space3D_Screen.hlsli"

Texture2D<float4> picture : register(t0);
Texture2D<float4> glow : register(t1);
SamplerState linear_sampler : register(s1);

cbuffer Bends : register(b1) {
    float4 bends[4];        // place on the screen, radius of the wave and how far it moves things, in pixels
    uint bend_count;
    float arrival;          // 1 when the player has just jumped, down to 0
    float2 bend_pad;
};

float4 PS_Space3D_Finish(float4 position : SV_Position) : SV_Target {
    float2 at = position.xy;
    for (uint i = 0; i < bend_count; i++) {
        const float2 away = at - bends[i].xy;
        const float far = length(away), wave = (far - bends[i].z) / (bends[i].z * 0.35f + 2.0f);
        at -= away / max(far, 1.0f) * bends[i].w * exp(-wave * wave) * saturate(far / 4.0f);
    }
    float3 colour = picture.Load(int3((int2)position.xy, 0)).rgb;
    if (bend_count > 0)
        colour = picture.SampleLevel(linear_sampler, at / size, 0).rgb;
    if (arrival > 0.0f) {
        // Space comes to rest: streaks from the middle which shorten, and a cold light that fades.
        const float shake = frac(52.9829189f * frac(dot(position.xy, float2(0.06711056f, 0.00583715f))));
        const float2 from = at / size - 0.5f;
        float3 sum = 0.0f;
        for (int k = 0; k < 16; k++)
            sum += picture.SampleLevel(linear_sampler, 0.5f + from * (1.0f - 0.42f * arrival * (k + shake) / 16.0f), 0).rgb;
        colour = lerp(colour, sum / 16.0f * (1.0f + 0.25f * arrival), saturate(arrival * 3.0f));
        colour = 1.0f - (1.0f - saturate(colour)) * (1.0f - float3(0.10f, 0.17f, 0.30f) * arrival * arrival * (0.35f + 1.6f * dot(from, from)));
    }
    float3 light = saturate(glow.SampleLevel(linear_sampler, position.xy / size, 0).rgb * amount);
    // Mostly around bright places, less on them, so that explosions keep their shape.
    light *= 1.0f - 0.8f * smoothstep(0.3f, 0.9f, max(colour.r, max(colour.g, colour.b)));
    return float4(1.0f - (1.0f - colour) * (1.0f - light), 1.0f);
}
