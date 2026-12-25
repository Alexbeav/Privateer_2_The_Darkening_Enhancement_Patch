cbuffer Screen : register(b0) {
    float2 size;            // of the picture drawn to
    float2 source_texel;
    float2 scale;           // view to screen
    float depth_a;
    float depth_b;
    float amount;
    uint is_first;
    float2 screen_pad;
};
