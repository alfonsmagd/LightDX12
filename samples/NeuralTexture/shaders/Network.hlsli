// Shared by training and both inference shaders.
static const uint ImageSize = 128;
static const uint InputCount = 32;
static const uint HiddenCount = 64;
static const uint ColorChannels = 3;
static const uint BatchSize = 256;

// Each matrix row holds the weights for one output neuron.
static const uint HiddenBias = HiddenCount * InputCount;
static const uint ColorWeights = HiddenBias + HiddenCount;
static const uint ColorBias = ColorWeights + ColorChannels * HiddenCount;
static const uint ParameterCount = ColorBias + ColorChannels;
static const uint PackedParameterCount = (ParameterCount + 1) / 2;

void EncodePosition(uint2 pixel, out float features[InputCount])
{
    float2 uv = (float2(pixel) + 0.5) / ImageSize - 0.5;

    // The coordinates and their quadratic terms describe broad lines and curves.
    features[0] = 2.0 * uv.x;
    features[1] = 2.0 * uv.y;
    features[2] = 4.0 * uv.x * uv.x;
    features[3] = 4.0 * uv.y * uv.y;

    // Extra frequencies along the axes and both diagonals resolve finer edges.
    for (uint band = 0; band < 7; ++band)
    {
        float2 direction = band < 4 ? uv : float2(uv.x + uv.y, uv.x - uv.y);
        uint frequency = 1u << (band < 4 ? band : band - 4);
        float2 angle = direction * (6.2831853 * frequency);
        float2 sine;
        float2 cosine;
        sincos(angle, sine, cosine);
        uint base = 4 + 4 * band;
        features[base + 0] = sine.x;
        features[base + 1] = cosine.x;
        features[base + 2] = sine.y;
        features[base + 3] = cosine.y;
    }
}

float ReadHalf(ByteAddressBuffer weights, uint index)
{
    uint pair = weights.Load((index / 2) * 4);
    return f16tof32((pair >> ((index % 2) * 16)) & 0xffff);
}

float3 PredictColor(ByteAddressBuffer weights, float hidden[HiddenCount])
{
    float3 color;

    for (uint channel = 0; channel < ColorChannels; ++channel)
    {
        float sum = ReadHalf(weights, ColorBias + channel);
        for (uint neuron = 0; neuron < HiddenCount; ++neuron)
        {
            sum += hidden[neuron] * ReadHalf(weights, ColorWeights + channel * HiddenCount + neuron);
        }
        color[channel] = sum;
    }

    return saturate(color);
}
