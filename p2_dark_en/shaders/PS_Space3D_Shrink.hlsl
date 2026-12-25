#include "Space3D_Screen.hlsli"

Texture2D<float4> source : register(t0);
SamplerState linear_sampler : register(s1);

// Half size. The first time only what glows, which the picture's alpha says.
float3 Part(float2 uv) {
    float4 colour = source.SampleLevel(linear_sampler, uv, 0);
    return is_first ? colour.rgb * colour.a : colour.rgb;
}

float4 PS_Space3D_Shrink(float4 position : SV_Position) : SV_Target {
    float2 uv = position.xy / size;
    float3 sum = Part(uv + source_texel * float2(-1, -1)) + Part(uv + source_texel * float2(1, -1)) +
        Part(uv + source_texel * float2(-1, 1)) + Part(uv + source_texel * float2(1, 1));
    return float4(sum * 0.125f + Part(uv) * 0.5f, 1.0f);
}
