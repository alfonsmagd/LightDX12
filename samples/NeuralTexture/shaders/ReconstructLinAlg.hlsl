#include <dx/linalg.h>
#include "Network.hlsli"

using namespace dx::linalg;

ByteAddressBuffer weights : register(t0);
RWByteAddressBuffer output : register(u0);

[numthreads(8, 8, 1)]
void main(uint2 pixel : SV_DispatchThreadID)
{
    float features[InputCount];
    float hidden[HiddenCount];
    vector<float16_t, InputCount> inputVector;
    EncodePosition(pixel, features);

    for (uint input = 0; input < InputCount; ++input)
    {
        inputVector[input] = float16_t(features[input]);
    }

    // Replace the scalar dot products with one thread-scope matrix operation.
    using HiddenMatrix = Matrix<ComponentType::F16, HiddenCount, InputCount, MatrixUse::A, MatrixScope::Thread>;
    HiddenMatrix matrix = HiddenMatrix::Load<MatrixLayout::RowMajor>(weights, 0, InputCount * 2);
    vector<float16_t, HiddenCount> result = Multiply<float16_t>(matrix, inputVector);

    for (uint neuron = 0; neuron < HiddenCount; ++neuron)
    {
        hidden[neuron] = max(0.0, float(result[neuron]) + ReadHalf(weights, HiddenBias + neuron));
    }

    uint pixelIndex = pixel.y * ImageSize + pixel.x;
    output.Store4(16 * pixelIndex, asuint(float4(PredictColor(weights, hidden), 1.0)));
}
