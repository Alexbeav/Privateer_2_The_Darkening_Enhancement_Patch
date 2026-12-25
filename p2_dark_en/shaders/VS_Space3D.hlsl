#include "Space3D.hlsli"

VS_OUT VS_Space3D(VS_IN input) {
    VS_OUT output;
    output.position = mul(float4(input.position, 1.0f), to_screen);
    // BRender depth runs from +w (near) to -w (far). Keep near at 1 for the best precision.
    output.position.z = (output.position.w + output.position.z) * 0.5f;
    output.uv = float2(dot(float3(input.uv, 1.0f), map_u.xyz), dot(float3(input.uv, 1.0f), map_v.xyz));
    output.normal = mul(float4(input.normal, 0.0f), to_view);
    output.view = mul(float4(input.position, 1.0f), to_view);
    return output;
}
