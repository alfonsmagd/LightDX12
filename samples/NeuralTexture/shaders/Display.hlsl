#include "Network.hlsli"

cbuffer DisplayConstants : register(b0)
{
    uint targetIndex;
    uint reconstructionIndex;
};

struct Vertex
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD;
};

Vertex VSMain(uint id : SV_VertexID)
{
    Vertex vertex;
    vertex.uv = float2((id << 1) & 2, id & 2);
    vertex.position = float4(vertex.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return vertex;
}

float4 PSMain(Vertex vertex) : SV_Target
{
    Texture2D<float4> target = ResourceDescriptorHeap[targetIndex];
    ByteAddressBuffer reconstruction = ResourceDescriptorHeap[reconstructionIndex];
    float3 background = float3(0.045, 0.055, 0.07);
    float panel = vertex.uv.x * 3.0;
    float2 uv = (float2(frac(panel), vertex.uv.y) - 0.04) / 0.92;
    if (any(uv < 0.0) || any(uv >= 1.0))
        return float4(background, 1.0);

    uint2 pixel = uint2(uv * ImageSize);
    float3 expected = target.Load(int3(pixel, 0)).rgb;
    float3 predicted = asfloat(reconstruction.Load4(16 * (pixel.y * ImageSize + pixel.x))).rgb;
    if (panel < 1.0)
        return float4(expected, 1.0);
    if (panel < 2.0)
        return float4(predicted, 1.0);

    float3 error = abs(expected - predicted);
    float heat = saturate(4.0 * max(error.r, max(error.g, error.b)));
    return float4(heat, heat * heat * 0.5, 0.15 * (1.0 - heat), 1.0);
}
