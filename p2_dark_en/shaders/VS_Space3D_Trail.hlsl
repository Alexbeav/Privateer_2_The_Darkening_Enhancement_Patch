#include "Space3D_Trail.hlsli"

TRAIL_POINT VS_Space3D_Trail(float3 position : POSITION, float2 across : TEXCOORD0, float3 colour : NORMAL) {
    TRAIL_POINT output;
    output.position = mul(float4(position, 1.0f), to_screen);
    output.position.z = (output.position.w + output.position.z) * 0.5f;     // as VS_Space3D
    output.across = across;
    output.colour = colour;
    return output;
}
