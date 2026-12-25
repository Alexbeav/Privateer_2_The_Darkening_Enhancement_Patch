#pragma pack_matrix( row_major )

#define MAX_LIGHTS 8

struct LIGHT {
    float3 position;
    float type;             // 0 point, 1 directional, 2 spot
    float3 direction;       // towards the light
    float intensity;
    float3 attenuation;     // constant, linear, quadratic
    float pad;
    float cos_outer;
    float cos_inner;
    float2 pad2;
};

cbuffer Draw : register(b0) {
    float4x4 to_screen;
    float4x3 to_view;       // each row takes one register
    float4 surface;         // ambient, diffuse, specular, specular power
    float2 texture_size;
    float shade_base;
    float shade_range;
    float4 map_u;           // u from u, v, 1
    float4 map_v;
    uint has_texture;
    uint has_shade;
    uint is_lit;
    uint light_count;
    LIGHT lights[MAX_LIGHTS];
    float4 shadow_u;        // view to the shadow picture, -1 to 1
    float4 shadow_v;
    float4 shadow_z;
    float4 shadow_area;     // left, top, size in the shadow map, and how far to step off the surface
    float shadow_texel;
    uint has_shadow;
    uint main_light;
    uint is_main;
};

struct VS_IN {
    float3 position : POSITION;
    float2 uv : TEXCOORD0;
    float3 normal : NORMAL;
};

struct VS_OUT {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float3 normal : NORMAL;
    float3 view : TEXCOORD1;
};
