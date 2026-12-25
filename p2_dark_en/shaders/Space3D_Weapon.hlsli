// The flame's constants (PS_Space3D_Flame.hlsl) under other names, so VS_Space3D_Flame.hlsl and its buffer serve here too.
#pragma pack_matrix( row_major )

cbuffer Flame : register(b0) {
    float4x4 to_screen;
    float3 eye;             // the camera in the box's own axes
    float time;             // seconds
    float2 size;            // flame's "size"
    float value;            // flame's "thrust"
    float style;            // flame's "burner"
    float3 box_low;
    float seed;             // 0 to 1
    float3 box_high;
    float strength;         // flame's "pad0"
    float3 tint;
    float pad1;
};

float Hash(float n) {
    return frac(sin(n * 91.3458f) * 47453.5453f);
}

// What one screen pixel covers at the middle of the box.
float Pixel(float3 ray) {
    const float3 across = max(abs(ddx(ray)), abs(ddy(ray)));
    return max(across.x, max(across.y, across.z)) * length(eye);
}
