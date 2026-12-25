#include "Space3D.hlsli"

// The picture from the main light: nearest to the light is 1.
float4 VS_Space3D_Shadow(float3 position : POSITION) : SV_Position {
    float4 view = float4(mul(float4(position, 1.0f), to_view), 1.0f);
    return float4(dot(view, shadow_u), dot(view, shadow_v), dot(view, shadow_z), 1.0f);
}
