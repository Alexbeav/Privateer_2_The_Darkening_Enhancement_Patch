#include "Space3D_Weapon.hlsli"
// One laser bolt, worked out directly from the distance between the view ray and the bolt's middle line: no steps.
// Origin in the middle of the bolt, z backwards along its flight.
// size: radius of the hot core, half the length. value: half the gap of a twin bolt, in y, 0 for a single one.
// style: 0 bolt, 1 crackling arc, 2 pulsing plasma.

float3 Glow(float3 ray, float gap, float pixel) {
    const float3 from = float3(eye.x, eye.y - gap, eye.z);
    const float flat_part = max(dot(ray.xy, ray.xy), 1e-5f);
    // The point of the middle line nearest to the ray, kept on the bolt, then the ray's distance to it.
    const float place = clamp(from.z - dot(from.xy, ray.xy) / flat_part * ray.z, -size.y, size.y);
    const float back = (place + size.y) / (2.0f * size.y);      // 0 at the front, 1 at the tail
    float2 bend = 0.0f;
    float width = size.x * lerp(1.0f, 0.35f, back * back);
    float power = lerp(1.0f, 0.30f, back);
    if (style > 1.5f)
        width *= 0.80f + 0.35f * sin(place * 5.0f + time * 45.0f + seed * 40.0f) * (0.3f + back);
    else if (style > 0.5f) {
        const float beat = floor(time * 30.0f) * 1.7f + seed * 50.0f + gap * 9.0f;
        bend = size.x * 2.2f * (1.0f - 0.9f * ray.z * ray.z) * float2(sin(place * 7.3f + beat * 5.1f) + 0.6f * sin(place * 17.0f - beat * 3.7f), sin(place * 8.9f - beat * 4.3f) + 0.6f * sin(place * 15.1f + beat * 6.1f));
        power *= 0.75f + 0.5f * Hash(beat);
    }
    const float3 apart = float3(bend, place) - from;
    const float3 off = apart - ray * max(dot(apart, ray), 0.0f);
    const float distance2 = dot(off, off);

    // A bolt that passes right by the camera must not blind the player.
    const float close = length(float3(from.xy, max(abs(from.z) - size.y, 0.0f))) / size.x;
    power *= lerp(0.03f, 1.0f, smoothstep(2.0f, 16.0f, close));

    // Never thinner than about a pixel and a half, only a little dimmer.
    const float least = pixel * 0.8f;
    const float wide2 = width * width + least * least;
    power *= sqrt(sqrt(width * width / wide2));
    const float core = exp(-distance2 / (wide2 * 0.55f));
    const float soft = 1.0f / (1.0f + distance2 / (wide2 * 5.0f));
    const float reach = 8.0f * size.x + 3.0f * pixel;           // the box ends here
    const float fade = saturate(1.0f - distance2 / (reach * reach));
    return float3(core * 3.2f, soft * soft * fade * 1.5f, 0.0f) * power;
}

float4 PS_Space3D_Bolt(float4 position : SV_Position, float3 at : TEXCOORD0) : SV_Target {
    const float3 ray = normalize(at - eye);
    const float pixel = Pixel(ray);
    float3 sum = Glow(ray, value, pixel);
    if (value > 0.0f)
        sum += Glow(ray, -value, pixel);
    const float3 hot = lerp(tint, 1.0f, 0.60f);
    const float3 colour = 1.0f - exp(-(hot * sum.x * 0.8f + tint * sum.y * 1.8f) * strength);
    return float4(colour, saturate(max(colour.r, max(colour.g, colour.b)) * 0.75f));
}
