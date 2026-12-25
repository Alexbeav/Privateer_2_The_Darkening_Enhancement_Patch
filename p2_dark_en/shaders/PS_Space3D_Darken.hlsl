#include "Space3D_Screen.hlsli"

Texture2D<float2> closed_map : register(t0);

// Averages the 4 x 4 pattern without crossing edges. Multiplied with the picture.
float4 PS_Space3D_Darken(float4 position : SV_Position) : SV_Target {
    int2 pixel = (int2)position.xy;
    float here = closed_map.Load(int3(pixel, 0)).y, sum = 0.0f, weight = 0.0f;
    if (here <= 0.0f)
        return 1.0f;
    [unroll] for (int y = -2; y < 2; y++)
        [unroll] for (int x = -2; x < 2; x++) {
            float2 other = closed_map.Load(int3(clamp(pixel + int2(x, y), 0, (int2)size - 1), 0));
            float same = saturate(1.0f - abs(other.y - here) / (here * 0.02f));
            sum += other.x * same;
            weight += same;
        }
    float open = weight > 0.0f ? sum / weight : 1.0f;
    return float4(open, open, open, 1.0f);
}
