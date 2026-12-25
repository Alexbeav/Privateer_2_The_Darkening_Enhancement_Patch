// A whole planet on one box: a true ball with ground, moving clouds, air and night lights.
// Origin in the middle, in the planet's own axes, y through the poles. The first part of the buffer is as in
// PS_Space3D_Flame.hlsl, so VS_Space3D_Flame.hlsl serves here too.
#pragma pack_matrix( row_major )

cbuffer Planet : register(b0) {
    float4x4 to_screen;
    float3 eye;             // the camera in the planet's axes
    float time;             // seconds
    float2 size;            // radius, height of the clouds above it
    float cloud_turn;       // how far the clouds have moved round, in radians
    float glow_by_day;      // 0 for city lights, 1 for lava
    float3 box_low;
    float seed;
    float3 box_high;
    float air_height;       // the air is 1/e thinner at this height
    float3 air;             // its colour
    float air_strength;
    float3 light;           // towards the sun, in the planet's axes, length 1
    float pad;
    float3 cloud_colour;
    float pad2;
};

// Longitude x latitude: x from -180 to 180 degrees with 0 at +z and 90 at +x, y from the north pole (+y) down.
Texture2D colour_map : register(t0);
Texture2D normal_map : register(t1);    // x east, y north
Texture2D surface_map : register(t2);   // clouds, roughness, height
Texture2D glow_map : register(t3);
SamplerState map_sampler : register(s0);    // anisotropic, wraps in x, clamps in y

float Hash(float3 p) {
    p = frac(p * 0.3183099f + 0.1f);
    p *= 17.0f;
    return frac(p.x * p.y * p.z * (p.x + p.y + p.z));
}

float Noise(float3 x) {
    const float3 i = floor(x), f = frac(x), s = f * f * (3.0f - 2.0f * f);
    return lerp(lerp(lerp(Hash(i), Hash(i + float3(1, 0, 0)), s.x), lerp(Hash(i + float3(0, 1, 0)), Hash(i + float3(1, 1, 0)), s.x), s.y),
        lerp(lerp(Hash(i + float3(0, 0, 1)), Hash(i + float3(1, 0, 1)), s.x), lerp(Hash(i + float3(0, 1, 1)), Hash(i + float3(1, 1, 1)), s.x), s.y), s.z);
}

// Finer than the maps, and gone before it would flicker. -1 to 1.
float Detail(float3 n, float pixel) {
    float sum = 0.0f, scale = 220.0f, power = 0.5f;
    [unroll] for (int i = 0; i < 4; i++) {
        sum += (Noise(n * scale) * 2.0f - 1.0f) * power * saturate(1.5f - pixel * scale * 1.5f);
        scale *= 2.1f;
        power *= 0.62f;
    }
    return sum;
}

float4 Read(Texture2D map, float3 n, float3 dx, float3 dy) {
    const float flat2 = max(n.x * n.x + n.z * n.z, 1e-5f);
    const float2 at = float2(atan2(n.x, n.z) * 0.15915494f + 0.5f, 0.5f - asin(clamp(n.y, -1.0f, 1.0f)) * 0.31830989f);
    // Steps worked out from the ball, so there is no line where the map meets itself and no pinch at the poles.
    const float2 step_x = float2((dx.x * n.z - dx.z * n.x) / flat2 * 0.15915494f, -dx.y / sqrt(flat2) * 0.31830989f);
    const float2 step_y = float2((dy.x * n.z - dy.z * n.x) / flat2 * 0.15915494f, -dy.y / sqrt(flat2) * 0.31830989f);
    return map.SampleGrad(map_sampler, at, clamp(step_x, -0.25f, 0.25f), clamp(step_y, -0.25f, 0.25f));
}

float3 Turned(float3 n) {
    float s, c;
    sincos(cloud_turn, s, c);
    return float3(n.x * c - n.z * s, n.y, n.x * s + n.z * c);
}

float4 PS_Space3D_Planet(float4 position : SV_Position, float3 at : TEXCOORD0, out float depth : SV_Depth) : SV_Target {
    const float3 ray = normalize(at - eye);
    const float along = -dot(eye, ray);
    const float3 nearest = eye + ray * along;           // the ray's nearest point to the middle
    const float d2 = dot(nearest, nearest), d = sqrt(d2), radius = size.x;
    const float3 across = max(abs(ddx(ray)), abs(ddy(ray)));
    const float far = max(along, 0.0f);
    const float pixel = max(across.x, max(across.y, across.z)) * far;

    // Rays that miss use the ball's edge, so that neighbouring pixels always agree on the map step.
    const float3 n = normalize(nearest - ray * sqrt(max(radius * radius - d2, 0.0f)));
    const float high = radius + size.y;
    const float3 nc = normalize(nearest - ray * sqrt(max(high * high - d2, 0.0f)));
    const float3 nx = ddx(n), ny = ddy(n);
    const float foot = pixel / radius;
    const float fine = Detail(n, foot);

    // Ground
    const float3 g = normalize(n + float3(fine, -fine, fine) * 0.0009f);
    const float4 surface = Read(surface_map, g, nx, ny);
    float3 ground = Read(colour_map, g, nx, ny).rgb;
    ground *= ground * (1.0f + fine * 0.45f * surface.g);
    const float3 east = normalize(float3(n.z, 0.0f, -n.x) + float3(1e-4f, 0.0f, 0.0f)), north = cross(n, east);
    const float3 bump = Read(normal_map, g, nx, ny).xyz * 2.0f - 1.0f;
    const float3 slope = normalize(east * bump.x + north * bump.y + n * max(bump.z, 0.1f));

    // Clouds, and their shadow on the ground towards the sun
    const float3 cx = ddx(nc), cy = ddy(nc);
    const float puff = Detail(nc * 0.93f + 3.0f, foot);
    const float3 aside = light - n * dot(light, n);
    const float3 cg = normalize(nc + float3(puff, puff, -puff) * 0.0022f);
    const float cloud = Read(surface_map, Turned(cg), Turned(cx), Turned(cy)).r;
    const float thick = saturate(cloud + puff * 0.55f * cloud * (1.0f - cloud));     // torn at the edges, smooth inside
    const float ahead = Read(surface_map, Turned(normalize(nc + aside * 0.012f)), Turned(cx), Turned(cy)).r;
    const float above = Read(surface_map, Turned(normalize(n + aside * 0.022f)), Turned(nx), Turned(ny)).r;

    const float height = dot(n, light);                 // of the sun above this place
    const float day = smoothstep(-0.10f, 0.22f, height);
    const float3 low_sun = lerp(float3(1.0f, 0.62f, 0.40f), 1.0f, smoothstep(-0.02f, 0.26f, height));
    const float3 sun = low_sun * day;

    float3 colour = ground * (saturate(dot(slope, light)) * (1.0f - 0.72f * above) * 2.3f + 0.10f * day) * sun;
    // The sun's glint on water
    const float smooth_ = saturate(1.0f - surface.g * 1.3f);
    const float shine = saturate(dot(reflect(ray, normalize(lerp(n, slope, 0.3f) + fine * 0.004f)), light));
    colour += (pow(shine, 260.0f) * 1.5f + pow(shine, 24.0f) * 0.13f) * smooth_ * (1.0f - above) * sun;
    // Cloud tops, darker on the side away from the sun
    const float lit = saturate(dot(nc, light) * 0.95f + 0.08f) * clamp(1.0f - (ahead - cloud) * 1.5f, 0.35f, 1.3f);
    colour = lerp(colour, cloud_colour * cloud_colour * (lit * (0.75f + 0.95f * thick) + 0.04f) * sun, smoothstep(0.02f, 0.80f, thick) * 0.97f);
    // Lights of cities, or lava
    float3 lights = Read(glow_map, g, nx, ny).rgb;
    const float night = lerp(1.0f - smoothstep(-0.16f, 0.06f, height), 1.0f, glow_by_day);
    colour += lights * lights * (1.0f + 0.9f * fine) * night * (1.0f - thick * 0.85f) * lerp(1.9f, 1.5f, glow_by_day);
    colour += 0.006f * (ground * 2.0f + cloud_colour * thick * 0.5f + air * 0.25f);     // starlight

    // Air in front of the ground: thin in the middle, thick at the edge
    const float slant = 1.0f - saturate(dot(n, -ray));
    const float veil = saturate((0.035f + 0.965f * slant * slant * slant) * air_strength);
    const float3 dusk = lerp(air * float3(1.25f, 0.80f, 0.62f), air, smoothstep(-0.05f, 0.30f, height));
    colour = lerp(colour, dusk * dusk * 1.25f, veil * 0.75f * smoothstep(-0.20f, 0.35f, height));

    colour = pow(max(1.0f - exp(-colour * 1.15f), 0.0f), 1.0f / 2.2f);

    // Air beyond the edge, brighter with the sun behind it
    const float over = max(d - radius, 0.0f);
    const float3 rim = nearest / max(d, 1e-4f);
    const float rim_sun = smoothstep(-0.30f, 0.35f, dot(rim, light));
    const float end = saturate(1.0f - over / (air_height * 6.0f));
    const float forward = pow(saturate(dot(ray, light)), 6.0f);
    const float3 rim_air = lerp(air * float3(1.4f, 0.7f, 0.42f), air, smoothstep(-0.15f, 0.30f, dot(rim, light)));
    const float haze = exp(-over / air_height) * end * end * air_strength * (rim_sun * 0.85f + forward * 0.9f) * (along > 0.0f ? 1.0f : 0.0f);
    const float3 halo = 1.0f - exp(-rim_air * haze * 1.3f);

    const float covered = along > 0.0f ? saturate((radius - d) / max(pixel, 1e-6f) + 0.5f) : 0.0f;
    const float4 hit = mul(float4(n * radius, 1.0f), to_screen);
    depth = covered > 0.0f ? saturate((hit.w + hit.z) * 0.5f / hit.w) : 0.0f;       // as VS_Space3D; the air hides nothing
    // Drawn with ONE, INV_SRC_ALPHA; the target's alpha (glow) with ZERO, INV_SRC_ALPHA.
    return float4(lerp(halo, colour, covered), lerp(max(halo.r, max(halo.g, halo.b)) * 0.6f, 1.0f, covered));
}
