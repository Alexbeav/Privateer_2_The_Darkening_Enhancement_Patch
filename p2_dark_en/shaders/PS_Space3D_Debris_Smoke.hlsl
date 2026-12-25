// Smoke and flame behind a burning piece of wreck: a ribbon from Blast::Smoking_Pieces through VS_Space3D_Trail.
// The three "colour" numbers: distance from the explosion in radii, age of this bit of smoke from 0 to 1, seed.
Texture3D<float2> noise : register(t0);         // as in PS_Space3D_Explosion
SamplerState repeat : register(s0);

struct TRAIL_POINT {
    float4 position : SV_Position;
    float2 across : TEXCOORD0;                  // -1 to 1 from side to side, strength
    float3 colour : NORMAL;
};

float4 PS_Space3D_Debris_Smoke(TRAIL_POINT input) : SV_Target {
    const float side = input.across.x, age = input.colour.y, seed = input.colour.z;
    const float3 p = float3(input.colour.x * 0.62f, side * (0.07f + 0.10f * age), seed * 7.0f + age * 0.08f);
    const float puffs = 0.6f * noise.Sample(repeat, p).y + 0.4f * noise.Sample(repeat, p * 2.9f + 0.37f).y;
    const float body = 1.0f - abs(side);
    // Only the middle is solid. The puffs eat the sides, more so with age, until loose scraps are left.
    const float density = smoothstep(0.0f, 0.55f, body * (1.5f - 0.3f * age) + (puffs - 0.62f) * (1.3f + 0.9f * age) - 0.22f - 0.55f * age * age) * saturate(input.across.y);
    const float heat = saturate(1.05f - age * 5.5f) * saturate(0.45f + body + (puffs - 0.5f));
    const float3 fire = float3(1.0f, 0.60f * heat, 0.22f * heat * heat * heat) * heat * heat * 1.9f;
    const float3 smoke = float3(0.30f, 0.275f, 0.255f) * (0.35f + 0.95f * puffs) * (0.80f + 0.20f * side);
    const float3 colour = (smoke * 0.75f + fire) * density;
    return float4(colour, saturate(heat * heat * density * 0.6f));
}
