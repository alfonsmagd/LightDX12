#include "Network.hlsli"

cbuffer ReconstructionConstants : register(b0)
{
    uint weightsIndex;
    uint outputIndex;
};

[numthreads(8, 8, 1)]
void main(uint2 pixel : SV_DispatchThreadID)
{
    ByteAddressBuffer weights = ResourceDescriptorHeap[weightsIndex];
    RWByteAddressBuffer output = ResourceDescriptorHeap[outputIndex];
    float features[InputCount];
    float hidden[HiddenCount];
    EncodePosition(pixel, features);

    // Match the LinAlg path's FP16 inputs and matrix result.
    for (uint input = 0; input < InputCount; ++input)
    {
        features[input] = f16tof32(f32tof16(features[input]));
    }
    for (uint neuron = 0; neuron < HiddenCount; ++neuron)
    {
        float sum = 0.0;
        for (uint input = 0; input < InputCount; ++input)
        {
            sum += features[input] * ReadHalf(weights, neuron * InputCount + input);
        }
        hidden[neuron] = max(0.0, f16tof32(f32tof16(sum)) + ReadHalf(weights, HiddenBias + neuron));
    }

    uint pixelIndex = pixel.y * ImageSize + pixel.x;
    output.Store4(16 * pixelIndex, asuint(float4(PredictColor(weights, hidden), 1.0)));
}
