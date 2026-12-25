// The box of an explosion: VS_Space3D_Flame.hlsl with another depth. The box is far larger than the fire, for the shockwave, so its
// own faces say nothing about what is in front. All of it gets the depth of the fireball's front instead: a ship nearer than that
// hides the explosion, everything else is behind it.
#pragma pack_matrix( row_major )

cbuffer Flame : register(b0) {
    float4x4 to_screen;
    float3 eye;
    float time;
    float2 size;
    float thrust;
    float burner;
    float3 box_low;
    float seed;
    float3 box_high;
    float pad0;
    float3 tint;
    float pad1;
};

void VS_Space3D_Blast(uint id : SV_VertexID, out float4 position : SV_Position, out float3 at : TEXCOORD0) {
    static const float2 corners[6] = { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 0, 1 }, { 1, 0 }, { 1, 1 } };
    const uint face = id / 6, axis = face / 2;
    const bool is_high = face & 1;
    const float2 corner = corners[id % 6];
    const float side = is_high ? 1.0f : 0.0f;
    const float3 part = axis == 0 ? float3(side, corner) : axis == 1 ? float3(corner.y, side, corner.x) : float3(corner, side);
    at = lerp(box_low, box_high, part);
    const float3 normal = float3(axis == 0, axis == 1, axis == 2);
    const bool is_inside = all(eye > box_low) && all(eye < box_high);
    const bool is_seen = is_high ? dot(eye - box_high, normal) > 0.0f : dot(eye - box_low, normal) < 0.0f;
    position = mul(float4(at, 1.0f), to_screen);
    if (!is_inside && !is_seen) {
        position = float4(0.0f, 0.0f, 0.0f, 1.0f);      // no area
        return;
    }
    const float away = length(eye), front = size.x * 1.1f;
    position.z = position.w;                            // the camera is in the fire: nothing hides it
    if (away > front * 1.05f) {
        const float4 place = mul(float4(eye / away * front, 1.0f), to_screen);
        position.z *= saturate((place.w + place.z) * 0.5f / place.w);
    }
}
