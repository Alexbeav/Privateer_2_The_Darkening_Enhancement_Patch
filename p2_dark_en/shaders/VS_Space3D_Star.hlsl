#include "Space3D_Sky.hlsli"

TextureCube<float4> clouds : register(t0);
SamplerState linear_sampler : register(s0);

struct STAR {
    float4 position : SV_Position;
    float2 at : TEXCOORD0;
    float4 colour : COLOR0;
};

// Six corners for each star, without a vertex buffer. Always the same stars.
STAR VS_Space3D_Star(uint id : SV_VertexID) {
    static const float2 corners[6] = { { -1, -1 }, { 1, -1 }, { -1, 1 }, { -1, 1 }, { 1, -1 }, { 1, 1 } };
    const uint star = id / 6;
    const float3 random = Hash3(star + 1.0f), more = Hash3(star + 20011.0f);

    // Spread over the sky, half of them drawn towards the Milky Way.
    float height = random.x * 2.0f - 1.0f;
    if (star & 1)
        height *= height * height * 0.6f + 0.12f;
    const float turn = random.y * 6.2831853f;
    const float3 side = cross(GALAXY_POLE, GALAXY_HEART);
    const float3 dir = normalize(GALAXY_POLE * height + (GALAXY_HEART * cos(turn) + side * sin(turn)) * sqrt(1.0f - height * height));

    STAR output;
    output.position = float4(0.0f, 0.0f, 0.0f, 1.0f);
    output.at = corners[id % 6];
    output.colour = 0.0f;
    const float ahead = -dot(dir, back.xyz);
    if (ahead < 0.05f)
        return output;

    const float bright = pow(random.z, 9.0f);        // few bright ones, many faint
    const float3 warm = float3(1.0f, 0.78f, 0.56f), white = float3(1.0f, 0.97f, 0.92f), cold = float3(0.68f, 0.80f, 1.0f);
    const float3 hue = more.x < 0.35f ? lerp(warm, white, more.x / 0.35f) : lerp(white, cold, (more.x - 0.35f) / 0.65f);
    const float through = clouds.SampleLevel(linear_sampler, dir, 0.0f).a;
    output.colour = float4(hue * (0.20f + 0.45f * random.z + 0.85f * bright), bright * 0.45f) * lerp(0.15f, 1.0f, through);

    const float radius = (1.6f + 3.4f * bright) * max(size.y / 1440.0f, 0.75f);
    const float2 place = float2(dot(dir, right.xyz), dot(dir, up.xyz)) * focal / ahead;
    output.position = float4(place + output.at * radius * 2.0f / size, 0.0f, 1.0f);
    return output;
}
