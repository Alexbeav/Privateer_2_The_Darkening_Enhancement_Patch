#include "Space3D_Screen.hlsli"

Texture2D<float4> picture : register(t0);
Texture2D<float4> glow : register(t1);
SamplerState linear_sampler : register(s1);

float4 PS_Space3D_Finish(float4 position : SV_Position) : SV_Target {
    float3 colour = picture.Load(int3((int2)position.xy, 0)).rgb;
    float3 light = saturate(glow.SampleLevel(linear_sampler, position.xy / size, 0).rgb * amount);
    // Mostly around bright places, less on them, so that explosions keep their shape.
    light *= 1.0f - 0.8f * smoothstep(0.3f, 0.9f, max(colour.r, max(colour.g, colour.b)));
    return float4(1.0f - (1.0f - colour) * (1.0f - light), 1.0f);
}
