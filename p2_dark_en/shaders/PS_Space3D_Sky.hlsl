#include "Space3D_Sky.hlsli"

TextureCube<float4> clouds : register(t0);
SamplerState linear_sampler : register(s0);

float4 PS_Space3D_Sky(float4 position : SV_Position) : SV_Target {
    const float2 at = float2(position.x / size.x * 2.0f - 1.0f, 1.0f - position.y / size.y * 2.0f) / focal;
    float3 colour = clouds.Sample(linear_sampler, right.xyz * at.x + up.xyz * at.y - back.xyz).rgb;
    colour = colour / (1.0f + 0.6f * max(colour.r, max(colour.g, colour.b)));
    // A little noise hides the steps between dark shades.
    colour += (Hash(float3(position.xy, 1.0f)) - 0.5f) / 255.0f * saturate(dot(colour, 200.0f));
    return float4(colour, 0.0f);
}
