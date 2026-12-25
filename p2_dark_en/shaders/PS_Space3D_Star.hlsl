struct STAR {
    float4 position : SV_Position;
    float2 at : TEXCOORD0;
    float4 colour : COLOR0;
};

float4 PS_Space3D_Star(STAR input) : SV_Target {
    const float r2 = dot(input.at, input.at);
    return input.colour * saturate(exp(-r2 * 4.0f) - 0.018f) * 1.1f;
}
