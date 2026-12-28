#include "Ldx12BaseMips.hpp"

#include "Ldx12BaseMipsShader.hpp"
#include "Ldx12ImmediateCommands.hpp"
#include "Ldx12ShaderCompiler.hpp"

#include <algorithm>

namespace ldx12
{
	namespace
	{
		constexpr uint32_t ourThreadGroupSize = 8u;

		[[nodiscard]] bool IsSrgbFormat( DXGI_FORMAT format ) noexcept
		{
			return format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
		}

		[[nodiscard]] uint32_t CalculateSubresourceIndex( uint32_t mipSlice, uint16_t mipLevels ) noexcept
		{
			return D3D12CalcSubresource( mipSlice, 0, 0, mipLevels, 1 );
		}
	}

	BaseMips::BaseMips( DeviceManager& manager ) : manager_( manager )
	{
		ComputePipelineDesc pipelineDesc{};
		pipelineDesc.computeShader.source = detail::ourBaseMipsShaderSource;
		pipelineDesc.computeShader.entryPoint = "main";
		pipelineDesc.computeShader.profile = "cs_6_6";

		const CompiledShader shader = CompileShader( pipelineDesc.computeShader, "cs_6_6" );

		D3D12_COMPUTE_PIPELINE_STATE_DESC psoDesc{};
		psoDesc.pRootSignature = manager_.rootSignature_.Get();
		psoDesc.CS = shader.Bytecode();

		C_RESULT( manager_.device_->CreateComputePipelineState( &psoDesc, IID_PPV_ARGS( pipelineState_.GetAddressOf() ) ),
			"Failed to create BaseMips compute pipeline state." );
	}

	void BaseMips::Generate( TextureResource& texture, D3D12_RESOURCE_STATES finalState )
	{
		if( texture.mipLevels_ <= 1 )
		{
			return;
		}

		if( texture.srvIndex_ == UINT32_MAX || texture.baseMipsUavBaseIndex_ == UINT32_MAX || texture.baseMipsUavCount_ == 0 )
		{
			throw std::runtime_error( "BaseMips requires a valid SRV and destination mip UAV range." );
		}

		DeviceManager::QueueContext& queue = manager_.GetGraphicsQueueContext();
		CommandListWrapper& wrapper = queue.immediateCommands_->Acquire();
		ID3D12GraphicsCommandList4* commandList = wrapper.commandList_.Get();

		ID3D12DescriptorHeap* descriptorHeaps[] = { manager_.bindlessHeap_.Get(), manager_.samplerHeap_.Get() };
		commandList->SetDescriptorHeaps( static_cast<UINT>( std::size( descriptorHeaps ) ), descriptorHeaps );
		commandList->SetComputeRootSignature( manager_.rootSignature_.Get() );
		commandList->SetPipelineState( pipelineState_.Get() );

		TransitionSubresource( commandList,
			texture.resource_.Get(),
			CalculateSubresourceIndex( 0u, texture.mipLevels_ ),
			finalState,
			D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE );

		uint32_t sourceWidth = texture.width_;
		uint32_t sourceHeight = texture.height_;
		for( uint16_t mipLevel = 1; mipLevel < texture.mipLevels_; ++mipLevel )
		{
			const uint32_t destinationWidth = std::max( 1u, sourceWidth >> 1u );
			const uint32_t destinationHeight = std::max( 1u, sourceHeight >> 1u );
			const uint32_t destinationSubresource = CalculateSubresourceIndex( mipLevel, texture.mipLevels_ );

			TransitionSubresource( commandList, texture.resource_.Get(), destinationSubresource, finalState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS );

			PushConstants constants{};
			constants.sourceTextureIndex = texture.srvIndex_;
			constants.destinationTextureIndex = texture.baseMipsUavBaseIndex_ + static_cast<uint32_t>( mipLevel - 1u );
			constants.sourceMipLevel = mipLevel - 1u;
			constants.destinationWidth = destinationWidth;
			constants.destinationHeight = destinationHeight;
			constants.writeSrgb = IsSrgbFormat( texture.format_ ) ? 1u : 0u;

			commandList->SetComputeRoot32BitConstants( 0, sizeof( PushConstants ) / sizeof( uint32_t ), &constants, 0 );
			commandList->Dispatch( ( destinationWidth + ourThreadGroupSize - 1u ) / ourThreadGroupSize,
				( destinationHeight + ourThreadGroupSize - 1u ) / ourThreadGroupSize,
				1u );

			if( mipLevel + 1u < texture.mipLevels_ )
			{
				TransitionSubresource( commandList,
					texture.resource_.Get(),
					destinationSubresource,
					D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
					D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE );
			}

			sourceWidth = destinationWidth;
			sourceHeight = destinationHeight;
		}

		TransitionSubresource( commandList,
			texture.resource_.Get(),
			CalculateSubresourceIndex( 0u, texture.mipLevels_ ),
			D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
			finalState );

		for( uint16_t mipLevel = 1; mipLevel < texture.mipLevels_; ++mipLevel )
		{
			TransitionSubresource( commandList,
				texture.resource_.Get(),
				CalculateSubresourceIndex( mipLevel, texture.mipLevels_ ),
				mipLevel + 1u < texture.mipLevels_ ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE : D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
				finalState );
		}

		const SubmitHandle handle = queue.immediateCommands_->Submit( wrapper );
		const uint32_t uavIndex = texture.baseMipsUavBaseIndex_;
		const uint32_t uavCount = texture.baseMipsUavCount_;

		manager_.AddDeferredRelease( handle,
			[ this, uavIndex, uavCount ]()
			{
				manager_.FreeBindlessDescriptorRange( uavIndex, uavCount );
			} );

		texture.baseMipsUavBaseIndex_ = UINT32_MAX;
		texture.baseMipsUavCount_ = 0;

		manager_.ProcessDeferredReleases();
	}

	void BaseMips::TransitionSubresource( ID3D12GraphicsCommandList* commandList,
		ID3D12Resource* resource,
		uint32_t subresource,
		D3D12_RESOURCE_STATES before,
		D3D12_RESOURCE_STATES after ) noexcept
	{
		if( before == after )
		{
			return;
		}

		const D3D12_RESOURCE_BARRIER barrier = CD3DX12_RESOURCE_BARRIER::Transition( resource, before, after, subresource );
		commandList->ResourceBarrier( 1, &barrier );
	}
}
