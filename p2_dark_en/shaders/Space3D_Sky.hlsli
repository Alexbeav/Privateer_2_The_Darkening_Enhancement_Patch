#define SKY_CLOUDS 3

cbuffer Sky : register(b0) {
    float4 right;           // the camera's axes in the world
    float4 up;
    float4 back;
    float2 focal;           // view to screen, -1 to 1
    float2 size;            // picture in pixels
    uint face;              // side of the cube being made
    uint cloud_count;
    float2 pad;
    float4 cloud_place[SKY_CLOUDS];     // direction, and the cosine of its edge
    float4 cloud_info[SKY_CLOUDS];      // how far inside it the camera is, strength, seed
    float4 cloud_colour[SKY_CLOUDS * 2];
    float4 sun;             // direction
    float4 sun_screen;      // see PS_Space3D_Glare
};

float Hash(float3 p) {
    p = frac(p * float3(0.1031f, 0.1030f, 0.0973f));
    p += dot(p, p.yxz + 33.33f);
    return frac((p.x + p.y) * p.z);
}

float3 Hash3(float n) {
    float3 p = frac(n * float3(0.1031f, 0.1030f, 0.0973f));
    p += dot(p, p.yzx + 33.33f);
    return frac((p.xxy + p.yzz) * p.zyx);
}

static const float3 GALAXY_POLE = float3(0.3487f, 0.8568f, 0.3799f);
static const float3 GALAXY_HEART = float3(0.8090f, -0.4778f, 0.3424f);
