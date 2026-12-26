#pragma once

#include "Ldx12/Ldx12.hpp"

#include <array>
#include <cmath>
#include <random>

namespace neural
{
	inline constexpr uint32_t imageSize = 128;
	inline constexpr uint32_t pixelCount = imageSize * imageSize;
	inline constexpr uint32_t inputCount = 32;
	inline constexpr uint32_t hiddenCount = 64;
	inline constexpr uint32_t colorChannels = 3;
	inline constexpr uint32_t batchSize = 256;
	inline constexpr uint32_t trainingSteps = 8192;
	inline constexpr uint32_t parameterCount = hiddenCount * inputCount + hiddenCount + colorChannels * hiddenCount + colorChannels;
	inline constexpr uint32_t packedParameterCount = ( parameterCount + 1 ) / 2;
	inline constexpr uint32_t reconstructionBytes = pixelCount * 4 * sizeof( float );

	using TargetPixels = std::array<std::array<uint8_t, 4>, pixelCount>;

	inline TargetPixels MakeTargetTexture()
	{
		TargetPixels pixels{};

		for( uint32_t y = 0; y < imageSize; ++y )
		{
			for( uint32_t x = 0; x < imageSize; ++x )
			{
				const float u = ( float( x ) + 0.5f ) / imageSize;
				const float v = ( float( y ) + 0.5f ) / imageSize;
				const float dx = u - 0.36f;
				const float dy = v - 0.4f;
				const bool insideCircle = dx * dx + dy * dy < 0.19f * 0.19f;
				const bool insideSquare = u > 0.57f && u < 0.81f && v > 0.54f && v < 0.77f;
				const float wave = 0.5f + 0.5f * std::sin( 12.56637f * ( u + v ) );

				pixels[ y * imageSize + x ] = { uint8_t( insideCircle ? 235 : 35 + 55 * wave ),
					uint8_t( insideSquare ? 225 : 30 + 95 * v ),
					uint8_t( 60 + 110 * u ),
					255 };
			}
		}

		return pixels;
	}

	inline std::array<float, parameterCount> MakeInitialWeights()
	{
		std::array<float, parameterCount> weights{};
		std::mt19937 random( 42 );
		std::uniform_real_distribution<float> distribution( -0.15f, 0.15f );

		for( float& weight : weights )
		{
			weight = distribution( random );
		}

		// Start at mid-gray in the output layer, with randomized connections.
		for( uint32_t channel = 0; channel < colorChannels; ++channel )
		{
			weights[ parameterCount - colorChannels + channel ] = 0.5f;
		}

		return weights;
	}

	inline ldx12::BufferHandle CreateRawBuffer( ldx12::RenderDevice& device, const char* name, uint64_t size, const void* data = nullptr )
	{
		ldx12::BufferDesc desc{};
		desc.debugName = name;
		desc.type = ldx12::BufferType::Raw;
		desc.size = size;
		desc.unorderedAccess = true;
		desc.initialData = data;

		return device.CreateBuffer( desc );
	}
}
