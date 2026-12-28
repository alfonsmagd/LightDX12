#include "TestTemplate.hpp"

#include <array>

namespace ldx12::tests
{
	void TestGpuDescriptorRecycling()
	{
		constexpr uint32_t dynamicDescriptorCount = 8;
		ContextDesc context{};
		context.enableDebugLayer = true;
		context.preferHighPerformanceAdapter = false;
		context.bindlessCapacity = LDX12_BINDLESS_DYNAMIC_SLOT_FIRST + dynamicDescriptorCount;
		context.rtvCapacity = 4;
		context.dsvCapacity = 3;

		DeviceManagerGuard guard;
		DeviceManager& manager = DeviceManager::Initialize( context );
		guard.active = true;
		RenderDevice& device = *manager.GetRenderDevice();

		TextureDesc sampledDesc{};
		sampledDesc.debugName = "Ldx12Tests recycled sampled texture";
		sampledDesc.width = 4;
		sampledDesc.height = 4;
		sampledDesc.usage = TextureUsage::Sampled;

		std::array<TextureHandle, dynamicDescriptorCount> sampledTextures{};
		std::array<uint32_t, dynamicDescriptorCount> sampledIndices{};
		for( uint32_t index = 0; index < dynamicDescriptorCount; ++index )
		{
			sampledTextures[ index ] = device.CreateTexture( sampledDesc );
			sampledIndices[ index ] = device.GetBindlessIndex( sampledTextures[ index ] );
			Require( sampledIndices[ index ] == LDX12_BINDLESS_DYNAMIC_SLOT_FIRST + index,
				"Dynamic SRV allocation did not use the expected contiguous range." );
		}

		RequireThrows<std::runtime_error>( [ &device, &sampledDesc ] { device.CreateTexture( sampledDesc ); },
			"The bindless heap accepted more dynamic SRVs than its capacity." );

		BufferDesc rawBufferDesc{};
		rawBufferDesc.size = sizeof( uint32_t );
		rawBufferDesc.type = BufferType::Raw;

		RequireThrows<std::runtime_error>( [ &device, &rawBufferDesc ] { device.CreateBuffer( rawBufferDesc ); },
			"Buffers did not share the exhausted bindless heap with textures." );
		Require( device.Destroy( sampledTextures[ 0 ] ), "Cannot release a descriptor from a full bindless heap." );
		const BufferHandle sharedHeapBuffer = device.CreateBuffer( rawBufferDesc );

		Require( device.GetBindlessIndex( sharedHeapBuffer ) == sampledIndices[ 0 ], "A buffer did not reuse a texture's freed descriptor." );
		RequireThrows<std::runtime_error>( [ &device, &sampledDesc ] { device.CreateTexture( sampledDesc ); },
			"Textures did not share the exhausted bindless heap with buffers." );
		Require( device.Destroy( sharedHeapBuffer ), "Cannot release the shared bindless descriptor." );
		sampledTextures[ 0 ] = device.CreateTexture( sampledDesc );

		constexpr std::array<uint32_t, 4> fragmentedSlots = { 1u, 3u, 5u, 7u };
		for( uint32_t slot : fragmentedSlots )
		{
			Require( device.Destroy( sampledTextures[ slot ] ), "Failed to destroy a sampled texture during descriptor fragmentation." );
			sampledTextures[ slot ] = {};
		}

		for( uint32_t replacementIndex = 0; replacementIndex < fragmentedSlots.size(); ++replacementIndex )
		{
			const uint32_t slot = fragmentedSlots[ replacementIndex ];
			sampledTextures[ slot ] = device.CreateTexture( sampledDesc );
			Require( device.GetBindlessIndex( sampledTextures[ slot ] ) == sampledIndices[ slot ], "A released dynamic SRV descriptor was not recycled." );
		}

		constexpr std::array<uint32_t, dynamicDescriptorCount> destructionOrder = { 3u, 0u, 7u, 2u, 5u, 1u, 6u, 4u };
		for( uint32_t slot : destructionOrder )
		{
			Require( device.Destroy( sampledTextures[ slot ] ), "Failed to destroy a sampled texture during range coalescing." );
			sampledTextures[ slot ] = {};
		}

		TextureDesc sampledUavDesc = sampledDesc;
		sampledUavDesc.debugName = "Ldx12Tests recycled sampled UAV texture";
		sampledUavDesc.usage = TextureUsage::Sampled | TextureUsage::UnorderedAccess;
		std::array<TextureHandle, dynamicDescriptorCount / 2u> sampledUavTextures{};
		for( TextureHandle& texture : sampledUavTextures )
		{
			texture = device.CreateTexture( sampledUavDesc );
			Require( device.GetBindlessIndex( texture ) != device.GetUnorderedAccessIndex( texture ),
				"A sampled UAV texture aliased its SRV and UAV descriptors." );
		}

		const uint32_t firstPairSrv = device.GetBindlessIndex( sampledUavTextures[ 0 ] );
		const uint32_t firstPairUav = device.GetUnorderedAccessIndex( sampledUavTextures[ 0 ] );

		RequireThrows<std::runtime_error>( [ &device, &sampledUavDesc ] { device.CreateTexture( sampledUavDesc ); },
			"The bindless heap accepted another SRV/UAV pair after exhaustion." );
		for( TextureHandle texture : sampledUavTextures )
		{
			Require( device.Destroy( texture ), "Failed to recycle a sampled UAV texture descriptor pair." );
		}

		BufferDesc structuredDesc{};
		structuredDesc.size = 64;
		structuredDesc.stride = 16;
		structuredDesc.type = BufferType::Structured;
		structuredDesc.unorderedAccess = true;

		const BufferHandle structuredBuffer = device.CreateBuffer( structuredDesc );

		Require( device.GetBindlessIndex( structuredBuffer ) == firstPairSrv && device.GetUnorderedAccessIndex( structuredBuffer ) == firstPairUav,
			"A structured UAV buffer could not reuse a released texture's descriptor pair." );
		device.Destroy( structuredBuffer );

		std::array<uint32_t, 8u * 8u> mipPixels{};
		TextureDesc mipDesc{};
		mipDesc.debugName = "Ldx12Tests recycled mip descriptor range";
		mipDesc.width = 8;
		mipDesc.height = 8;
		mipDesc.countMipMap = 4;
		mipDesc.format = DXGI_FORMAT_R8G8B8A8_UNORM;
		mipDesc.usage = TextureUsage::Sampled;
		mipDesc.data = mipPixels.data();
		mipDesc.rowPitch = 8u * sizeof( uint32_t );
		mipDesc.slicePitch = static_cast<uint32_t>( sizeof( mipPixels ) );

		const TextureHandle firstMipTexture = device.CreateTexture( mipDesc );
		const TextureHandle secondMipTexture = device.CreateTexture( mipDesc );
		Require( device.GetBindlessIndex( firstMipTexture ) == LDX12_BINDLESS_DYNAMIC_SLOT_FIRST,
			"The first mipmapped texture did not allocate at the start of the dynamic heap." );
		Require( secondMipTexture.Valid(), "Failed to create the second mipmapped texture." );
		Require( device.GetBindlessIndex( secondMipTexture ) != device.GetBindlessIndex( firstMipTexture ),
			"Two live mipmapped textures share a bindless index." );
		Require( device.Destroy( firstMipTexture ) && device.Destroy( secondMipTexture ), "Failed to destroy mipmapped textures." );

		// Deferred mip UAV ranges become reusable after GPU completion.
		device.WaitIdle();

		const TextureHandle recycledMipTexture = device.CreateTexture( mipDesc );
		Require( device.GetBindlessIndex( recycledMipTexture ) == LDX12_BINDLESS_DYNAMIC_SLOT_FIRST, "Released mip UAV descriptor ranges were not coalesced." );
		Require( device.Destroy( recycledMipTexture ), "Failed to destroy the recycled mipmapped texture." );

		// Repeated uploads must reuse the descriptor range after the GPU finishes.
		for( uint32_t iteration = 0; iteration < 16; ++iteration )
		{
			device.WaitIdle();

			const TextureHandle texture = device.CreateTexture( mipDesc );
			Require( texture.Valid(), "Failed to create a mipmapped texture during repeated recycling." );
			Require( device.GetBindlessIndex( texture ) == LDX12_BINDLESS_DYNAMIC_SLOT_FIRST,
				"Mipmapped texture descriptors were not reused after GPU completion." );

			Require( device.Destroy( texture ), "Failed to destroy a mipmapped texture during repeated recycling." );
		}

		device.WaitIdle();

		TextureDesc renderTargetDesc{};
		renderTargetDesc.debugName = "Ldx12Tests recycled RTV";
		renderTargetDesc.width = 8;
		renderTargetDesc.height = 8;
		renderTargetDesc.usage = TextureUsage::RenderTarget;
		std::array<TextureHandle, 4> renderTargets{};
		for( TextureHandle& renderTarget : renderTargets )
		{
			renderTarget = device.CreateTexture( renderTargetDesc );
		}
		RequireThrows<std::runtime_error>( [ &device, &renderTargetDesc ] { device.CreateTexture( renderTargetDesc ); },
			"The RTV heap accepted more descriptors than its capacity." );
		Require( device.Destroy( renderTargets[ 1 ] ), "Failed to release an RTV descriptor." );
		renderTargets[ 1 ] = device.CreateTexture( renderTargetDesc );
		for( TextureHandle renderTarget : renderTargets )
		{
			Require( device.Destroy( renderTarget ), "Failed to recycle an RTV descriptor." );
		}

		TextureDesc depthDesc{};
		depthDesc.debugName = "Ldx12Tests recycled DSV";
		depthDesc.width = 8;
		depthDesc.height = 8;
		depthDesc.format = DXGI_FORMAT_D32_FLOAT;
		depthDesc.usage = TextureUsage::DepthStencil;
		std::array<TextureHandle, 3> depthTextures{};
		for( TextureHandle& depthTexture : depthTextures )
		{
			depthTexture = device.CreateTexture( depthDesc );
		}
		RequireThrows<std::runtime_error>( [ &device, &depthDesc ] { device.CreateTexture( depthDesc ); },
			"The DSV heap accepted more descriptors than its capacity." );
		Require( device.Destroy( depthTextures[ 1 ] ), "Failed to release a DSV descriptor." );
		depthTextures[ 1 ] = device.CreateTexture( depthDesc );
		for( TextureHandle depthTexture : depthTextures )
		{
			Require( device.Destroy( depthTexture ), "Failed to recycle a DSV descriptor." );
		}

		BufferDesc fixedBufferDesc{};
		fixedBufferDesc.debugName = "Ldx12Tests recycled fixed CBV";
		fixedBufferDesc.size = 256;
		fixedBufferDesc.type = BufferType::Constant;
		fixedBufferDesc.memory = BufferMemory::CpuToGpu;

		const BufferHandle fixedBuffer = device.CreateBuffer( fixedBufferDesc, ConstantBufferSlot::FreeCB1 );
		const BufferHandle duplicateFixedBuffer = device.CreateBuffer( fixedBufferDesc, ConstantBufferSlot::FreeCB1 );

		Require( fixedBuffer.Valid(), "Failed to create a fixed CBV buffer." );
		Require( !duplicateFixedBuffer.Valid(), "A fixed CBV slot was allocated twice." );
		Require( device.GetConstantBufferIndex( fixedBuffer ) == ToSlotIndex( ConstantBufferSlot::FreeCB1 ),
			"A rejected fixed CBV allocation changed the original buffer's descriptor index." );
		Require( device.Destroy( fixedBuffer ), "Failed to release a fixed CBV descriptor." );
		const BufferHandle recycledFixedBuffer = device.CreateBuffer( fixedBufferDesc, ConstantBufferSlot::FreeCB1 );
		Require( device.GetConstantBufferIndex( recycledFixedBuffer ) == ToSlotIndex( ConstantBufferSlot::FreeCB1 ),
			"A released fixed CBV descriptor was not recycled." );
		Require( device.Destroy( recycledFixedBuffer ), "Failed to destroy the recycled fixed-CBV buffer." );

		const BufferHandle ring0Conflict = device.CreateBuffer( fixedBufferDesc, ConstantBufferSlot::EngineRingBuffer0 );
		const BufferHandle ring1Conflict = device.CreateBuffer( fixedBufferDesc, ConstantBufferSlot::EngineRingBuffer1 );

		Require( !ring0Conflict.Valid(), "A user buffer replaced the engine ring 0 descriptor." );
		Require( !ring1Conflict.Valid(), "A user buffer replaced the engine ring 1 descriptor." );

		const BufferHandle fixedSrvBuffer = device.CreateBuffer( rawBufferDesc, ShaderResourceSlot::FreeSRV0 );
		const BufferHandle duplicateFixedSrvBuffer = device.CreateBuffer( rawBufferDesc, ShaderResourceSlot::FreeSRV0 );

		Require( fixedSrvBuffer.Valid(), "Failed to create a fixed SRV buffer." );
		Require( !duplicateFixedSrvBuffer.Valid(), "A fixed SRV slot was allocated twice." );
		Require( device.Destroy( fixedSrvBuffer ), "Failed to release a fixed SRV descriptor." );

		const BufferHandle recycledFixedSrvBuffer = device.CreateBuffer( rawBufferDesc, ShaderResourceSlot::FreeSRV0 );

		Require( device.GetBindlessIndex( recycledFixedSrvBuffer ) == ToSlotIndex( ShaderResourceSlot::FreeSRV0 ),
			"A rejected fixed SRV allocation prevented reuse of the released slot." );
		Require( device.Destroy( recycledFixedSrvBuffer ), "Failed to destroy the recycled fixed-SRV buffer." );

		device.WaitIdle();
	}
}
