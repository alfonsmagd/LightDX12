#include "Network.hlsli"

cbuffer TrainingConstants : register(b0)
{
    uint targetIndex;
    uint weightsIndex;
    uint gradientsIndex;
    uint packedWeightsIndex;
    uint adamStateIndex;
    uint step;
    float learningRate;
};

uint SamplePixel(uint index)
{
    // The odd multiplier visits every texel once before the pattern repeats.
    return (index * 4051u) % (ImageSize * ImageSize);
}

[numthreads(BatchSize, 1, 1)]
void ComputeGradients(uint sample : SV_GroupIndex)
{
    Texture2D<float4> target = ResourceDescriptorHeap[targetIndex];
    RWByteAddressBuffer weights = ResourceDescriptorHeap[weightsIndex];
    RWByteAddressBuffer gradients = ResourceDescriptorHeap[gradientsIndex];
    uint pixelIndex = SamplePixel(step * BatchSize + sample);
    uint2 pixel = uint2(pixelIndex % ImageSize, pixelIndex / ImageSize);
    uint gradientStart = sample * ParameterCount;
    float features[InputCount];
    float hidden[HiddenCount];
    EncodePosition(pixel, features);

    // Forward pass. The hidden layer uses ReLU and the RGB layer is linear.
    for (uint neuron = 0; neuron < HiddenCount; ++neuron)
    {
        float sum = asfloat(weights.Load(4 * (HiddenBias + neuron)));
        for (uint input = 0; input < InputCount; ++input)
        {
            sum += features[input] * asfloat(weights.Load(4 * (neuron * InputCount + input)));
        }
        hidden[neuron] = max(0.0, sum);
    }

    float3 expected = target.Load(int3(pixel, 0)).rgb;
    float3 colorGradient;
    for (uint channel = 0; channel < ColorChannels; ++channel)
    {
        uint row = ColorWeights + channel * HiddenCount;
        float prediction = asfloat(weights.Load(4 * (ColorBias + channel)));
        for (uint neuron = 0; neuron < HiddenCount; ++neuron)
        {
            prediction += hidden[neuron] * asfloat(weights.Load(4 * (row + neuron)));
        }

        // Derivative of half the squared error for this color channel.
        colorGradient[channel] = prediction - expected[channel];
        gradients.Store(4 * (gradientStart + ColorBias + channel), asuint(colorGradient[channel]));
        for (uint neuron = 0; neuron < HiddenCount; ++neuron)
        {
            gradients.Store(4 * (gradientStart + row + neuron), asuint(colorGradient[channel] * hidden[neuron]));
        }
    }

    // Backpropagate the RGB error through the weights and ReLU.
    for (uint neuron = 0; neuron < HiddenCount; ++neuron)
    {
        float hiddenGradient = 0.0;
        for (uint channel = 0; channel < ColorChannels; ++channel)
        {
            hiddenGradient += colorGradient[channel] * asfloat(weights.Load(4 * (ColorWeights + channel * HiddenCount + neuron)));
        }
        hiddenGradient *= float(hidden[neuron] > 0.0);
        gradients.Store(4 * (gradientStart + HiddenBias + neuron), asuint(hiddenGradient));
        for (uint input = 0; input < InputCount; ++input)
        {
            gradients.Store(4 * (gradientStart + neuron * InputCount + input), asuint(hiddenGradient * features[input]));
        }
    }
}

[numthreads(64, 1, 1)]
void UpdateWeights(uint parameter : SV_DispatchThreadID)
{
    if (parameter >= ParameterCount)
        return;

    RWByteAddressBuffer weights = ResourceDescriptorHeap[weightsIndex];
    RWByteAddressBuffer gradients = ResourceDescriptorHeap[gradientsIndex];
    RWByteAddressBuffer adamState = ResourceDescriptorHeap[adamStateIndex];
    float sum = 0.0;
    for (uint sample = 0; sample < BatchSize; ++sample)
    {
        sum += asfloat(gradients.Load(4 * (sample * ParameterCount + parameter)));
    }

    // Adam tracks the mean and squared magnitude of recent gradients.
    // The correction removes the initial bias from both averages starting at zero.
    const float gradient = sum / BatchSize;
    const float beta1 = 0.9;
    const float beta2 = 0.999;
    float2 moments = asfloat(adamState.Load2(8 * parameter));
    moments.x = lerp(gradient, moments.x, beta1);
    moments.y = lerp(gradient * gradient, moments.y, beta2);
    adamState.Store2(8 * parameter, asuint(moments));

    float mean = moments.x / (1.0 - pow(beta1, float(step) + 1.0));
    float variance = moments.y / (1.0 - pow(beta2, float(step) + 1.0));
    float weight = asfloat(weights.Load(4 * parameter));
    weights.Store(4 * parameter, asuint(weight - learningRate * mean / (sqrt(variance) + 1e-8)));
}

[numthreads(64, 1, 1)]
void PackWeights(uint pair : SV_DispatchThreadID)
{
    if (pair >= PackedParameterCount)
        return;

    RWByteAddressBuffer weights = ResourceDescriptorHeap[weightsIndex];
    RWByteAddressBuffer packed = ResourceDescriptorHeap[packedWeightsIndex];
    uint first = 2 * pair;
    uint low = f32tof16(asfloat(weights.Load(4 * first)));
    uint high = 0;
    if (first + 1 < ParameterCount)
    {
        high = f32tof16(asfloat(weights.Load(4 * (first + 1))));
    }
    packed.Store(4 * pair, low | (high << 16));
}
