#include "SmolGaussian.hpp"

#include "Ldx12/HLSLLoader.hpp"

#include <algorithm>
#include <cmath>

using namespace ldx12;

namespace
{
	struct ReductionConstants
	{
		uint32_t sourceIndex = 0;
		uint32_t destinationIndex = 0;
		uint32_t sourceWidth = 0;
		uint32_t sourceHeight = 0;
		uint32_t sourceBorderX = 0;
		uint32_t sourceBorderY = 0;
		uint32_t destinationWidth = 0;
		uint32_t destinationHeight = 0;
		uint32_t destinationBorderX = 0;
		uint32_t destinationBorderY = 0;
	};

	struct GaussianConstants
	{
		uint32_t sourceIndex = 0;
		uint32_t destinationIndex = 0;
		uint32_t width = 0;
		uint32_t height = 0;
		float directionX = 0.0f;
		float directionY = 0.0f;
		float centerWeight = 1.0f;
		uint32_t pairCount = 0;
		std::array<std::array<float, 4>, 12> pairs = {};
	};

	struct ReconstructionConstants
	{
		uint32_t sourceIndex = 0;
		uint32_t destinationIndex = 0;
		uint32_t width = 0;
		uint32_t height = 0;
		uint32_t workingWidth = 0;
		uint32_t workingHeight = 0;
		uint32_t borderX = 0;
		uint32_t borderY = 0;
	};

	static_assert( sizeof( GaussianConstants ) == 224 );

	TextureHandle CreateBlurTexture( RenderDevice& device, uint32_t width, uint32_t height, const char* name )
	{
		TextureDesc desc{};
		desc.debugName = name;
		desc.width = width;
		desc.height = height;
		desc.format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		desc.usage = TextureUsage::Sampled | TextureUsage::UnorderedAccess;

		return device.CreateTexture( desc );
	}

	ComputePipelineState CreateBlurPipeline( RenderDevice& device, const char* filename, const char* entryPoint )
	{
		ComputePipelineDesc desc{};
		desc.computeShader = HLSLLoader::LoadStage( filename, "cs_6_6", entryPoint );

		return device.CreateComputePipeline( desc );
	}

	float RemainingSigma( float sigma, uint32_t originalSize, uint32_t workingSize )
	{
		const float scale = float( originalSize ) / float( workingSize );
		const float reductionVariance = ( scale * scale - 1.0f ) / 12.0f;
		float reconstructionVariance = 0.0f;

		if( scale > 2.0f )
		{
			reconstructionVariance = scale * scale / 3.0f;
		}
		else if( scale == 2.0f )
		{
			reconstructionVariance = scale * scale * 3.0f / 16.0f;
		}
		else if( scale > 1.0f )
		{
			reconstructionVariance = scale * scale / 6.0f;
		}

		// Resizing already adds blur. Only filter the variance still missing from the requested result.
		const float remainingVariance = std::max( 0.0f, sigma * sigma - reductionVariance - reconstructionVariance );

		return std::sqrt( remainingVariance ) / scale;
	}

	float GaussianWeight( float distance, float sigma )
	{
		const float normalizedDistance = distance / sigma;
		const float fade = std::clamp( 4.0f - normalizedDistance, 0.0f, 1.0f );
		const float smoothFade = fade * fade * ( 3.0f - 2.0f * fade );

		return std::exp( -0.5f * normalizedDistance * normalizedDistance ) * smoothFade;
	}

	GaussianConstants BuildGaussianKernel( float sigma )
	{
		GaussianConstants constants{};
		constants.pairCount = std::min( 12u, uint32_t( std::ceil( 2.0f * sigma ) ) );
		float totalWeight = 1.0f;

		for( uint32_t pairIndex = 0; pairIndex < constants.pairCount; ++pairIndex )
		{
			const float firstOffset = float( pairIndex * 2u + 1u );
			const float firstWeight = GaussianWeight( firstOffset, sigma );
			const float secondWeight = GaussianWeight( firstOffset + 1.0f, sigma );
			const float pairWeight = firstWeight + secondWeight;
			float sampleOffset = firstOffset;

			// One bilinear lookup replaces two adjacent Gaussian taps.
			if( pairWeight > 0.0f )
			{
				sampleOffset += secondWeight / pairWeight;
			}

			constants.pairs[ pairIndex ][ 0 ] = sampleOffset;
			constants.pairs[ pairIndex ][ 1 ] = pairWeight;
			totalWeight += 2.0f * pairWeight;
		}

		constants.centerWeight = 1.0f / totalWeight;

		for( uint32_t pairIndex = 0; pairIndex < constants.pairCount; ++pairIndex )
		{
			constants.pairs[ pairIndex ][ 1 ] /= totalWeight;
		}

		return constants;
	}
}

SmolGaussian CreateSmolGaussian( RenderDevice& device, uint32_t width, uint32_t height )
{
	SmolGaussian blur{};
	blur.width = width;
	blur.height = height;
	blur.downsamplePipeline = CreateBlurPipeline( device, "shaders/Downsample.hlsl", "Downsample" );
	blur.gaussianPipeline = CreateBlurPipeline( device, "shaders/Gaussian.hlsl", "Gaussian" );
	blur.reconstructionPipeline = CreateBlurPipeline( device, "shaders/Reconstruct.hlsl", "Reconstruct" );

	// Allocate once. Each pass uses a smaller rectangle inside the same two working textures.
	blur.workingTextures[ 0 ] = CreateBlurTexture( device, width + 2u, height + 2u, "Blur working image A" );
	blur.workingTextures[ 1 ] = CreateBlurTexture( device, width + 2u, height + 2u, "Blur working image B" );
	blur.result = CreateBlurTexture( device, width, height, "Smol Gaussian result" );

	return blur;
}

void DestroySmolGaussian( RenderDevice& device, SmolGaussian& blur )
{
	device.Destroy( blur.result );
	device.Destroy( blur.workingTextures[ 0 ] );
	device.Destroy( blur.workingTextures[ 1 ] );
	blur = {};
}

void ApplySmolGaussian( RenderDevice& device, CommandBuffer& commands, SmolGaussian& blur, TextureHandle source, float radiusX, float radiusY )
{
	const float sigmaX = std::max( 0.0f, radiusX ) / 3.0f;
	const float sigmaY = std::max( 0.0f, radiusY ) / 3.0f;
	TextureHandle currentImage = source;
	uint32_t workingWidth = blur.width;
	uint32_t workingHeight = blur.height;
	uint32_t borderX = 0;
	uint32_t borderY = 0;
	uint32_t nextTexture = 0;

	blur.downsamplePasses = 0;
	blur.gaussianPasses = 0;

	// 1. Reduce each axis until the Gaussian kernel will be small in working pixels.
	while( true )
	{
		const bool reduceX = workingWidth > 1u && sigmaX * float( workingWidth ) / float( blur.width ) >= 6.0f;
		const bool reduceY = workingHeight > 1u && sigmaY * float( workingHeight ) / float( blur.height ) >= 6.0f;

		if( !reduceX && !reduceY )
		{
			break;
		}

		uint32_t nextWidth = reduceX ? ( workingWidth + 1u ) / 2u : workingWidth;
		uint32_t nextHeight = reduceY ? ( workingHeight + 1u ) / 2u : workingHeight;
		const bool halveAgainX = !reduceX || ( workingWidth % 4u == 0u && sigmaX * float( nextWidth ) / float( blur.width ) >= 6.0f );
		const bool halveAgainY = !reduceY || ( workingHeight % 4u == 0u && sigmaY * float( nextHeight ) / float( blur.height ) >= 6.0f );

		// Merge two exact halves when both axes can follow that path.
		if( halveAgainX && halveAgainY )
		{
			nextWidth = reduceX ? workingWidth / 4u : workingWidth;
			nextHeight = reduceY ? workingHeight / 4u : workingHeight;
		}

		const uint32_t nextBorderX = reduceX ? 1u : borderX;
		const uint32_t nextBorderY = reduceY ? 1u : borderY;
		const TextureHandle destination = blur.workingTextures[ nextTexture ];
		ReductionConstants constants{};
		constants.sourceIndex = device.GetBindlessIndex( currentImage );
		constants.destinationIndex = device.GetUnorderedAccessIndex( destination );
		constants.sourceWidth = workingWidth;
		constants.sourceHeight = workingHeight;
		constants.sourceBorderX = borderX;
		constants.sourceBorderY = borderY;
		constants.destinationWidth = nextWidth;
		constants.destinationHeight = nextHeight;
		constants.destinationBorderX = nextBorderX;
		constants.destinationBorderY = nextBorderY;

		commands.CmdTransitionTexture( currentImage, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE );
		commands.CmdTransitionTexture( destination, D3D12_RESOURCE_STATE_UNORDERED_ACCESS );
		commands.CmdBindComputePipeline( blur.downsamplePipeline );
		device.SetConstantBuffer( commands, constants, 0 );
		commands.CmdDispatch( ( nextWidth + 2u * nextBorderX + 7u ) / 8u, ( nextHeight + 2u * nextBorderY + 7u ) / 8u );

		currentImage = destination;
		workingWidth = nextWidth;
		workingHeight = nextHeight;
		borderX = nextBorderX;
		borderY = nextBorderY;
		nextTexture = 1u - nextTexture;
		++blur.downsamplePasses;
	}

	// 2. Blur horizontally and vertically, compensating for the blur introduced by resizing.
	const std::array<float, 2> remainingSigma = { RemainingSigma( sigmaX, blur.width, workingWidth ), RemainingSigma( sigmaY, blur.height, workingHeight ) };

	for( uint32_t axis = 0; axis < 2u; ++axis )
	{
		const uint32_t axisSize = axis == 0u ? workingWidth + 2u * borderX : workingHeight + 2u * borderY;

		if( remainingSigma[ axis ] < 0.01f || axisSize == 1u )
		{
			continue;
		}

		const TextureHandle destination = blur.workingTextures[ nextTexture ];
		GaussianConstants constants = BuildGaussianKernel( remainingSigma[ axis ] );
		constants.sourceIndex = device.GetBindlessIndex( currentImage );
		constants.destinationIndex = device.GetUnorderedAccessIndex( destination );
		constants.width = workingWidth + 2u * borderX;
		constants.height = workingHeight + 2u * borderY;
		constants.directionX = axis == 0u ? 1.0f : 0.0f;
		constants.directionY = axis == 1u ? 1.0f : 0.0f;

		commands.CmdTransitionTexture( currentImage, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE );
		commands.CmdTransitionTexture( destination, D3D12_RESOURCE_STATE_UNORDERED_ACCESS );
		commands.CmdBindComputePipeline( blur.gaussianPipeline );
		device.SetConstantBuffer( commands, constants, 0 );
		commands.CmdDispatch( ( constants.width + 7u ) / 8u, ( constants.height + 7u ) / 8u );

		currentImage = destination;
		nextTexture = 1u - nextTexture;
		++blur.gaussianPasses;
	}

	// 3. Reconstruct at the original resolution. The shader selects bilinear or cubic per axis.
	ReconstructionConstants constants{};
	constants.sourceIndex = device.GetBindlessIndex( currentImage );
	constants.destinationIndex = device.GetUnorderedAccessIndex( blur.result );
	constants.width = blur.width;
	constants.height = blur.height;
	constants.workingWidth = workingWidth;
	constants.workingHeight = workingHeight;
	constants.borderX = borderX;
	constants.borderY = borderY;

	commands.CmdTransitionTexture( currentImage, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE );
	commands.CmdTransitionTexture( blur.result, D3D12_RESOURCE_STATE_UNORDERED_ACCESS );
	commands.CmdBindComputePipeline( blur.reconstructionPipeline );
	device.SetConstantBuffer( commands, constants, 0 );
	commands.CmdDispatch( ( blur.width + 7u ) / 8u, ( blur.height + 7u ) / 8u );

	blur.workingWidth = workingWidth;
	blur.workingHeight = workingHeight;
}
