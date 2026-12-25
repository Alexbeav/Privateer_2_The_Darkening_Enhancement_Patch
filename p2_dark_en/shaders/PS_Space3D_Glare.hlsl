#include "Space3D_Sky.hlsli"

// What the sun does in the lens: a veil around it and faint rings on the line through the middle of the picture.
// sun_screen is its place, -1 to 1 with x as wide as y is high, and how much of it is not covered.

float Ring(float2 at, float place, float radius, float fill) {
    const float away = length(at - sun_screen.xy * place) / radius;
    const float body = 1.0f - smoothstep(0.86f, 1.0f, away);
    const float rim = exp(-pow((away - 0.90f) / 0.07f, 2.0f));
    return body * fill * (0.4f + 0.6f * away * away) + rim * 0.55f;
}

float4 PS_Space3D_Glare(float4 position : SV_Position) : SV_Target {
    const float2 at = float2((position.x * 2.0f - size.x) / size.y, 1.0f - position.y * 2.0f / size.y);
    const float away = length(at - sun_screen.xy);
    float3 light = float3(1.0f, 0.82f, 0.60f) * (0.16f * exp(-away / 0.22f) + 0.05f * exp(-away / 0.8f));

    // The places are the original's. Red reaches a little further out than blue.
    static const float4 rings[6] = { { 0.50f, 0.12f, 0.5f, 0.05f }, { 0.33f, 0.08f, 0.9f, 0.05f }, { 0.20f, 0.05f, 1.0f, 0.06f },
        { -0.20f, 0.10f, 0.6f, 0.04f }, { -0.60f, 0.07f, 1.0f, 0.06f }, { -0.50f, 0.23f, 0.3f, 0.035f } };
    static const float3 tints[6] = { { 0.5f, 0.8f, 1.0f }, { 1.0f, 0.75f, 0.45f }, { 0.6f, 1.0f, 0.75f }, { 0.85f, 0.6f, 1.0f }, { 1.0f, 0.65f, 0.5f }, { 0.5f, 0.75f, 1.0f } };
    [loop] for (int i = 0; i < 6; i++) {
        const float4 ring = rings[i];
        light += tints[i] * ring.w * float3(Ring(at, ring.x, ring.y * 1.03f, ring.z), Ring(at, ring.x, ring.y, ring.z), Ring(at, ring.x, ring.y * 0.97f, ring.z));
    }
    return float4(light * sun_screen.z, 0.0f);
}
