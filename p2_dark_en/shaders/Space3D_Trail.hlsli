cbuffer Trail : register(b0) {
    row_major float4x4 to_screen;
};

struct TRAIL_POINT {
    float4 position : SV_Position;
    float2 across : TEXCOORD0;      // -1 to 1 over the width, and how strong here
    float3 colour : NORMAL;
};
