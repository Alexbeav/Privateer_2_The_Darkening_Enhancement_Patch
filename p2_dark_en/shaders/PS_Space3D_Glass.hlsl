// Puts the parts of the flight display which show what is behind them over what is already drawn: a colour to add, and in alpha
// how much of the picture stays.
Texture2D<float4> layer : register(t0);

cbuffer Layer : register(b0) {
    float2 left_top;
    float2 scale;       // layer pixels for each picture pixel
    float2 layer_size;
    uint is_bottom;
    uint keeps_glow;
};

float4 PS_Space3D_Glass(float4 position : SV_Position) : SV_Target {
    float2 at = floor((floor(position.xy) - left_top) * scale);
    if (any(at < 0.0f) || any(at >= layer_size))
        discard;
    return layer.Load(int3(at, 0));
}
