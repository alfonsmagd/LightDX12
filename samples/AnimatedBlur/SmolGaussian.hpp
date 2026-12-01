#pragma once

#include "Ldx12/Ldx12.hpp"

#include <array>
#include <cstdint>

struct SmolGaussian
{
	ldx12::ComputePipelineState downsamplePipeline;
	ldx12::ComputePipelineState gaussianPipeline;
	ldx12::ComputePipelineState reconstructionPipeline;
	std::array<ldx12::TextureHandle, 2> workingTextures = {};
	ldx12::TextureHandle result = {};
	uint32_t width = 0;
	uint32_t height = 0;
	uint32_t workingWidth = 0;
	uint32_t workingHeight = 0;
	uint32_t downsamplePasses = 0;
	uint32_t gaussianPasses = 0;
};

SmolGaussian CreateSmolGaussian( ldx12::RenderDevice& device, uint32_t width, uint32_t height );
void DestroySmolGaussian( ldx12::RenderDevice& device, SmolGaussian& blur );
void ApplySmolGaussian( ldx12::RenderDevice& device,
	ldx12::CommandBuffer& commands,
	SmolGaussian& blur,
	ldx12::TextureHandle source,
	float radiusX,
	float radiusY );
