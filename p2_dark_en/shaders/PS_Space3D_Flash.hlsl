#include "Space3D_Weapon.hlsli"
// A short flash, seen the same from every side except the shield's, which lies on the shield.
// Origin at the hit, z away from the ship. size.x: radius of the whole flash. value: age from 0 to 1.
// style: 0 hit on bare hull, 1 hit on a shield, 2 muzzle, 3 warhead.

float4 PS_Space3D_Flash(float4 position : SV_Position, float3 at : TEXCOORD0) : SV_Target {
    const float3 ray = normalize(at - eye);
    const float left = 1.0f - value;
    const float grown = 1.0f - left * left;                     // fast first, then slower
    float3 light;

    // The point of the ray nearest to the hit, as a place on a card that faces the camera.
    const float3 near = eye - ray * dot(eye, ray);
    const float3 right = normalize(cross(ray, abs(ray.y) < 0.9f ? float3(0, 1, 0) : float3(1, 0, 0)));
    const float2 card = float2(dot(near, right), dot(near, cross(right, ray))) / size.x;
    const float r = length(card);
    const float edge = saturate(1.0f - r * r);
    const float least = Pixel(ray) / size.x;

    if (style > 0.5f && style < 1.5f) {
        // Rings and cells on the shield where the shot went in.
        const float slope = abs(ray.z) < 0.08f ? (ray.z < 0.0f ? -0.08f : 0.08f) : ray.z;
        const float2 p = (eye.xy - ray.xy * (eye.z / slope)) / size.x;
        const float d = length(p);
        const float inside = saturate(1.0f - d * d);
        const float ring = exp(-pow((d - 0.90f * grown) / (0.07f + 0.08f * value), 2.0f));
        const float second = exp(-pow((d - 0.55f * grown) / 0.06f, 2.0f)) * 0.6f;
        // Six-sided cells
        const float2 cell = p * 9.0f, side = float2(1.0f, 1.7320508f);
        const float2 c1 = (frac(cell / side) - 0.5f) * side, c2 = (frac(cell / side + 0.5f) - 0.5f) * side;
        const float2 c = abs(dot(c1, c1) < dot(c2, c2) ? c1 : c2);
        const float rim = smoothstep(0.36f, 0.50f, max(c.x, dot(c, float2(0.5f, 0.8660254f))));
        const float body = exp(-d * d * 5.0f);
        light = tint * (ring + second + (rim * 1.3f + 0.25f) * exp(-pow((d - 0.7f * grown) / 0.35f, 2.0f))) * inside * left * saturate(value * 9.0f + 0.25f) * 1.25f;
        light += lerp(tint, 1.0f, 0.35f) * body * left * left * left * left * 1.1f;
        light *= saturate(abs(ray.z) * 3.0f + 0.15f);
        light += lerp(tint, 1.0f, 0.6f) * exp(-r * r * 90.0f) * left * left * left * 2.2f;
    }
    else {
        const float is_big = step(2.5f, style);
        const float core_width = (style > 1.5f && !is_big ? 0.30f : 0.13f + 0.20f * is_big) * (0.7f + 0.9f * grown) + least;
        const float3 hot = lerp(tint, float3(1.0f, 0.95f, 0.88f), 0.85f * left);
        light = hot * exp(-r * r / (core_width * core_width)) * left * left * lerp(1.0f, left * left * left, is_big) * 6.0f;
        light += tint * edge * edge * edge * left * left * left * 0.9f;
        if (style < 1.5f || is_big) {
            // Sparks: one streak in each slice of the circle, each with its own angle, speed and length.
            const float slices = 17.0f + 12.0f * is_big;
            const float turn = (atan2(card.y, card.x) / 6.2831853f + 0.5f + seed) * slices;
            const float slice = floor(turn);
            const float own = slice % slices + seed * 37.0f;
            const float middle = 0.5f + 0.5f * (Hash(own) - 0.5f);
            const float aside = (frac(turn) - middle) / slices * 6.2831853f * r;
            const float head = (0.35f + 0.60f * Hash(own + 7.1f)) * grown;
            const float tail = head * (0.35f + 0.45f * value);
            const float thin = 0.010f + least * 0.7f;
            const float along = smoothstep(tail, head, r) * step(r, head + thin) * saturate((head + thin - r) / thin);
            light += lerp(tint, float3(1.0f, 0.85f, 0.6f), 0.6f) * along * exp(-aside * aside / (thin * thin)) * left * 5.0f * edge;
        }
        // A warhead also pushes out a thin shell.
        const float shell = exp(-pow((r - 0.92f * grown) / (0.03f + 0.05f * value), 2.0f));
        light += tint * shell * is_big * left * left * 1.2f * saturate(edge * 6.0f);
    }
    // A hit right at the camera must not blind the player.
    const float seen = lerp(0.07f, 1.0f, smoothstep(0.4f, 2.6f, length(eye) / size.x));
    const float3 colour = 1.0f - exp(-light * strength * seen);
    return float4(colour, saturate(max(colour.r, max(colour.g, colour.b)) * 0.8f));
}
