// Missile smoke on the ship trail's ribbon and vertex layout, so VS_Space3D_Trail.hlsl serves here too.
// Only the three "colour" numbers mean something else: distance along the trail in model units, age from 0 to 1, seed.
struct TRAIL_POINT {
    float4 position : SV_Position;
    float2 across : TEXCOORD0;      // -1 to 1 from side to side, strength
    float3 colour : NORMAL;
};

float Hash2(float2 p) {
    return frac(sin(dot(p, float2(127.1f, 311.7f))) * 43758.5453f);
}

float Noise(float2 p) {
    const float2 i = floor(p), f = frac(p), s = f * f * (3.0f - 2.0f * f);
    return lerp(lerp(Hash2(i), Hash2(i + float2(1, 0)), s.x), lerp(Hash2(i + float2(0, 1)), Hash2(i + float2(1, 1)), s.x), s.y);
}

float4 PS_Space3D_Smoke(TRAIL_POINT input) : SV_Target {
    const float side = input.across.x, age = input.colour.y;
    const float2 p = float2(input.colour.x * 2.2f, side * (1.2f + age) + input.colour.z * 31.0f);
    // Far away the puffs are smaller than a pixel: use their average instead, so they do not flicker.
    const float2 step2 = fwidth(p);
    const float fine = saturate(max(step2.x, step2.y) * 1.6f - 0.3f);
    const float puffs = lerp(0.62f * Noise(p) + 0.38f * Noise(p * 2.7f + 9.0f), 0.5f, fine);
    // Solid when fresh, torn into puffs with age.
    const float body = saturate(1.0f - side * side);
    const float density = saturate(body * (1.55f - 0.25f * age) - (0.25f + 0.95f * age) * puffs) * saturate(input.across.y);
    const float fresh = saturate(1.0f - age * 9.0f);
    const float3 smoke = float3(0.50f, 0.53f, 0.58f) * (0.55f + 0.75f * puffs);
    const float3 colour = lerp(smoke, float3(1.0f, 0.52f, 0.18f) * 1.3f, fresh * fresh);
    return float4(colour * density, fresh * density * 0.5f);
}
