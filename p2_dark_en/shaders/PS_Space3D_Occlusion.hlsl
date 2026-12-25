// How closed in each place is, from the depth picture: corners and gaps get less light from around.
#include "Space3D_Screen.hlsli"

Texture2DMS<float> depth_map : register(t0);

float3 View_At(int2 pixel) {
    pixel = clamp(pixel, 0, (int2)size - 1);
    float depth = depth_map.Load(pixel, 0);
    if (depth <= 0.0f)
        return float3(0.0f, 0.0f, -1e9f);
    float w = depth_b / (2.0f * depth - 1.0f + depth_a);
    float2 at = (pixel + 0.5f) / size * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f);
    return float3(at * w / scale, -w);
}

float4 PS_Space3D_Occlusion(float4 position : SV_Position) : SV_Target {
    int2 pixel = (int2)position.xy;
    float3 here = View_At(pixel);
    if (here.z < -1e8f)
        return float4(1.0f, 0.0f, 0.0f, 0.0f);
    float3 left = here - View_At(pixel - int2(1, 0)), right = View_At(pixel + int2(1, 0)) - here;
    float3 up = here - View_At(pixel - int2(0, 1)), down = View_At(pixel + int2(0, 1)) - here;
    float3 normal = normalize(cross(abs(down.z) < abs(up.z) ? down : up, abs(left.z) < abs(right.z) ? left : right));

    float distance = -here.z, reach = clamp(distance * 0.05f, 0.1f, 4.0f);
    float reach_pixels = min(reach * scale.y * size.y * 0.5f / distance, 80.0f);
    // Another turn for each of 4 x 4 pixels. The next step averages them.
    float turn = ((pixel.x & 3) * 4 + (pixel.y & 3)) * 0.3927f, closed = 0.0f;
    [loop] for (int i = 0; i < 16; i++) {
        float angle = turn + i * 2.39996f;
        float2 offset = float2(cos(angle), sin(angle)) * reach_pixels * sqrt((i + 0.5f) / 16.0f);
        float3 between = View_At(pixel + (int2)round(offset)) - here;
        float far = length(between);
        if (far > 0.0001f && far < reach)
            closed += max(dot(normal, between) / far - 0.12f, 0.0f) * (1.0f - far * far / (reach * reach));
    }
    return float4(saturate(1.0f - closed / 16.0f * amount), distance, 0.0f, 0.0f);
}
