#include "Space3D_Screen.hlsli"

Texture2D<float4> source : register(t0);
SamplerState linear_sampler : register(s1);

// Double size and soft. Added to the next larger picture.
float4 PS_Space3D_Grow(float4 position : SV_Position) : SV_Target {
    float2 uv = position.xy / size;
    float3 sum = 0.0f;
    [unroll] for (int y = -1; y <= 1; y++)
        [unroll] for (int x = -1; x <= 1; x++)
            sum += source.SampleLevel(linear_sampler, uv + source_texel * float2(x, y), 0).rgb * ((2 - abs(x)) * (2 - abs(y)));
    return float4(sum / 16.0f * amount, 1.0f);
}
