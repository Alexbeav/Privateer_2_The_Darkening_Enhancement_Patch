// Engine flame: a short glow at thrust, a long flame with shock diamonds on the afterburner.
// Worked out along the view ray inside one box per engine, without textures.
// Engine space: origin at the centre of the opening, x right, y up, z backwards out of the engine, in model units.
// Blend by adding (ONE, ONE for colour and alpha), depth test on, depth write off. See README.md.
#pragma pack_matrix( row_major )

cbuffer Flame : register(b0) {
    float4x4 to_screen;     // engine space to screen
    float3 eye;             // the camera in engine space
    float time;             // seconds
    float2 size;            // width and height of the opening
    float thrust;           // 0 to 1
    float burner;           // 0 to 1
    float3 box_low;
    float seed;             // 0 to 1, differs per engine
    float3 box_high;
    float pad0;
    float3 tint;            // colour of the outer flame, (1.0, 0.40, 0.10) for the usual orange
    float pad1;
};

#define STEPS 14

float4 PS_Space3D_Flame(float4 position : SV_Position, float3 at : TEXCOORD0) : SV_Target {
    const float width = sqrt(size.x * size.y);
    const float2 radius = size * 0.5f;
    const float phase = seed * 61.0f;

    // The flame's length breathes a little, faster on the burner.
    const float flicker = 1.0f + 0.05f * sin(time * 31.0f + phase) * sin(time * 47.0f + phase * 1.7f);
    const float reach = width * (0.90f + 2.20f * thrust + 4.00f * burner) * flicker;
    // Thin when the camera flies into it, so that following a ship closely never whites out the screen.
    const float apart = length(float3(eye.xy, eye.z - clamp(eye.z, 0.0f, reach)));
    const float open = lerp(0.06f, 1.0f, smoothstep(0.0f, 1.0f, apart / (4.0f * width)));
    const float power = (0.35f + 0.75f * thrust + 0.90f * burner) * open;

    const float3 ray = normalize(at - eye);
    // How much one pixel covers at the engine. A far engine is drawn at least about two pixels wide.
    const float3 across = max(abs(ddx(ray)), abs(ddy(ray)));
    const float pixel = max(across.x, max(across.y, across.z)) * length(eye);
    const float2 least = pixel * 0.9f / radius;
    const float2 widen = least * least;

    // The part of the ray inside the box, then inside a tube around the flame.
    const float3 inverse = 1.0f / (abs(ray) < 1e-5f ? 1e-5f : ray);
    const float3 a = (box_low - eye) * inverse, b = (box_high - eye) * inverse;
    float near = max(max(min(a.x, b.x), min(a.y, b.y)), max(min(a.z, b.z), 0.0f));
    float far = min(min(max(a.x, b.x), max(a.y, b.y)), max(a.z, b.z));
    const float2 q0 = eye.xy / radius, q1 = ray.xy / radius;
    const float edge = 1.7f + 2.5f * max(least.x, least.y);
    const float qa = max(dot(q1, q1), 1e-6f), qb = dot(q0, q1), qc = dot(q0, q0) - edge * edge;
    const float root = qb * qb - qa * qc;
    if (root <= 0.0f)
        discard;
    near = max(near, (-qb - sqrt(root)) / qa);
    far = min(far, (-qb + sqrt(root)) / qa);
    if (far <= near)
        discard;

    // A different start for each pixel hides the steps.
    const float start = frac(52.9829189f * frac(dot(position.xy, float2(0.06711056f, 0.00583715f))));
    const float step_size = (far - near) / STEPS;
    const float along = 1.0f - 0.85f * abs(ray.z);      // shock diamonds blur into each other when seen from behind
    float outer = 0.0f, core = 0.0f, diamond = 0.0f;
    [loop] for (int i = 0; i < STEPS; i++) {
        const float3 p = eye + ray * (near + (i + start) * step_size);
        const float t = saturate(p.z / reach);
        const float z = p.z / width;
        // Unrest grows towards the end and streams backwards.
        const float3 w = float3(p.xy / width, z) * float3(5.3f, 5.9f, 2.1f);
        const float stream = time * 26.0f;
        const float unrest = sin(w.x + w.z - stream + phase) * sin(w.y * 1.3f - w.z * 1.7f + stream * 1.3f) + 0.5f * sin(w.x * 2.7f - w.y * 2.1f + w.z * 2.9f - stream * 2.1f);
        const float2 q = p.xy / radius;
        const float r2 = dot(q, q) * (1.0f + unrest * 0.45f * t);
        // Nothing is left at the side of the tube, or its edge would show from close by.
        const float inner = saturate(1.0f - dot(q, q) / (edge * edge));
        const float fade = inner * inner;
        // The outer flame swells just behind the opening, then narrows to a point.
        const float swell = 0.72f + 0.30f * smoothstep(0.0f, 0.16f, t);
        const float outer_width = swell * (1.0f - 0.72f * t);
        const float core_width = 0.34f * (1.0f - 0.85f * saturate(t * 1.35f)) + 0.03f;
        const float grown = max(widen.x, widen.y);
        const float tail = (1.0f - t) * (1.0f - t);
        outer += exp(-r2 / (outer_width * outer_width + grown)) * tail * fade * (1.0f + 0.35f * unrest * t);
        core += exp(-r2 / (core_width * core_width + grown)) * saturate(1.0f - t * 1.35f) * fade;
        // Bright knots at even distances, fading backwards.
        const float knot = 0.5f + 0.5f * cos(z * 5.6f - 1.2f);
        const float knot_width = 0.10f + 0.24f * knot;
        diamond += knot * knot * knot * exp(-r2 / (knot_width * knot_width + grown) - z * 0.42f) * smoothstep(0.1f, 0.5f, z) * (1.0f - t);
    }
    const float scale = step_size / width * power;
    outer *= scale;
    core *= scale;
    diamond *= scale * burner * along;

    const float3 hot = lerp(tint, float3(1.0f, 0.93f, 0.82f), 0.80f);
    const float3 light = tint * outer * 3.4f + hot * core * (2.6f + 1.2f * burner) + hot * diamond * 9.0f;
    const float3 colour = 1.0f - exp(-light);
    const float glow = open * saturate(max(colour.r, max(colour.g, colour.b)) * (0.40f + 0.25f * thrust + 0.35f * burner));
    return float4(colour, glow);
}
