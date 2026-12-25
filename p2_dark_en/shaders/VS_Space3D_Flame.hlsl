// The box around one engine flame, 36 vertices without a vertex buffer: Draw(36, 0), triangle list, no culling.
// Only faces turned to the camera are kept, so mirrored models need no special care. From inside the box, the far faces.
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

void VS_Space3D_Flame(uint id : SV_VertexID, out float4 position : SV_Position, out float3 at : TEXCOORD0) {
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
    position.z = (position.w + position.z) * 0.5f;      // as VS_Space3D
    if (is_inside)
        position.z = position.w;                        // the nearest depth: the far faces lie in the ship and would be hidden
    else if (!is_seen)
        position = float4(0.0f, 0.0f, 0.0f, 1.0f);      // no area
}
