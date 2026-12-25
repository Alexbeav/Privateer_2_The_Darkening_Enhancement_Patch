// Puts an 8-bit picture over what is already drawn. Colour 0 is see-through, except in the bottom layer.
Texture2D<float> layer : register(t0);
Texture2D<float4> palette : register(t2);

cbuffer Layer : register(b0) {
    float2 left_top;
    float2 scale;       // layer pixels for each picture pixel
    float2 layer_size;
    uint is_bottom;
    uint keeps_glow;    // alpha is how much it glows, not 1
};

float4 PS_Space3D_Layer(float4 position : SV_Position) : SV_Target {
    float2 at = floor((floor(position.xy) - left_top) * scale);
    if (any(at < 0.0f) || any(at >= layer_size)) {
        if (!is_bottom)
            discard;
        return float4(0.0f, 0.0f, 0.0f, 1.0f);
    }
    uint index = (uint)(layer.Load(int3(at, 0)) * 255.0f + 0.5f);
    if (index == 0 && !is_bottom)
        discard;
    float3 colour = palette.Load(int3(index, 0, 0)).rgb;
    return float4(colour, keeps_glow ? 0.6f * smoothstep(0.75f, 1.0f, max(colour.r, max(colour.g, colour.b))) : 1.0f);
}
