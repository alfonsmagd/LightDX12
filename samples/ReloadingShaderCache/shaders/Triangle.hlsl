struct VertexOutput
{
    float4 position : SV_Position;
    float3 color : COLOR0;
};

VertexOutput VSMain(uint id : SV_VertexID)
{
    const float2 positions[3] =
    {
        float2(0.0, 0.7),
        float2(0.5, -0.65),
        float2(-0.5, -0.65)
    };

    // Edit these RGB values and save this file while the sample is running.
    const float3 colors[3] =
    {
        float3(02.0, 2.1, 0.1),
        float3(1.1, 1.0, 0.1),
        float3(0.1, 0.3, 1.0)
    };

    VertexOutput output;
    output.position = float4(positions[id], 0.0, 1.0);
    output.color = colors[id];
    return output;
}

float4 PSMain(VertexOutput input) : SV_Target0
{
    return float4(input.color, 1.0);
}
