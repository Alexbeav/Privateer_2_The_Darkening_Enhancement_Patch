#include "Space3D_Trail.hlsli"

// A soft streak, brightest along its middle. Alpha feeds the glow.
float4 PS_Space3D_Trail(TRAIL_POINT input) : SV_Target {
    const float side = saturate(1.0f - input.across.x * input.across.x);
    const float strength = side * side * saturate(input.across.y);
    return float4(input.colour * strength, strength * 0.35f);
}
