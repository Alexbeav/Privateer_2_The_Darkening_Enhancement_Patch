#include "Space3D_Sky.hlsli"

// The sun itself, in the sky, so planets and ships cover it. sun.xyz is where it is.
float4 PS_Space3D_Sun(float4 position : SV_Position) : SV_Target {
    const float2 at = float2(position.x / size.x * 2.0f - 1.0f, 1.0f - position.y / size.y * 2.0f) / focal;
    const float3 dir = normalize(right.xyz * at.x + up.xyz * at.y - back.xyz);
    const float ahead = dot(dir, sun.xyz);
    if (ahead < 0.85f)
        discard;
    // Angle from its middle, exact also when small.
    const float away = 2.0f * asin(min(length(dir - sun.xyz) * 0.5f, 1.0f));

    // Fine rays, fixed to the sky so they do not turn with the ship.
    const float3 side = normalize(cross(sun.xyz, abs(sun.y) < 0.9f ? float3(0, 1, 0) : float3(1, 0, 0)));
    const float turn = atan2(dot(dir, cross(side, sun.xyz)), dot(dir, side));
    const float rays = 0.5f + 0.5f * (0.45f * sin(turn * 7.0f + 1.0f) + 0.35f * sin(turn * 13.0f + 4.0f) + 0.20f * sin(turn * 29.0f + 2.0f));

    const float edge = fwidth(away);
    const float disc = 1.0f - smoothstep(0.0150f - edge, 0.0150f + edge, away);
    const float corona = 0.95f * exp(-away / 0.0130f) + 0.42f * exp(-away / 0.036f) * lerp(0.65f, 1.35f, rays) + 0.10f * exp(-away / 0.12f);
    const float end = smoothstep(0.85f, 0.90f, ahead);
    const float3 light = float3(1.0f, 0.97f, 0.90f) * disc * 3.0f + lerp(float3(1.0f, 0.66f, 0.34f), float3(1.0f, 0.95f, 0.85f), exp(-away / 0.03f)) * corona * 1.5f * end;
    const float3 colour = 1.0f - exp(-light);
    return float4(colour, saturate(disc + corona * 0.5f) * 0.9f);
}
