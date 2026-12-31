#pragma once

#include <cstdint>
#include <type_traits>

#define LDX12_DEPRECATED( version, message ) [[deprecated( "Deprecated since Ldx12 " version ". " message " This API will be removed in a future release." )]]

#define LDX12_GPU_VENDOR_DEFAULT 0u
#define LDX12_GPU_VENDOR_NVIDIA 0x10DEu
#define LDX12_GPU_VENDOR_AMD 0x1002u

// Override these defaults for the library and every consumer, or edit them here.
#ifndef LDX12_PREFERRED_GPU_VENDOR
	#define LDX12_PREFERRED_GPU_VENDOR LDX12_GPU_VENDOR_DEFAULT
#endif

// UINT32_MAX selects the first compatible adapter according to the vendor preference.
#ifndef LDX12_PREFERRED_GPU_INDEX
	#define LDX12_PREFERRED_GPU_INDEX UINT32_MAX
#endif

// Select exactly one resource profile for the library and every consumer.
#if ( defined( LDX12_SMALL_RESOURCES ) + defined( LDX12_MEDIUM_RESOURCES ) + defined( LDX12_HIGH_RESOURCES ) ) > 1
	#error Select only one Ldx12 resource profile.
#endif

#if !defined( LDX12_SMALL_RESOURCES ) && !defined( LDX12_MEDIUM_RESOURCES ) && !defined( LDX12_HIGH_RESOURCES )
	#define LDX12_HIGH_RESOURCES
#endif

#if defined( LDX12_SMALL_RESOURCES )
	#define LDX12_MAX_RESOURCES 256u
	#define LDX12_MAX_RTV_DESCRIPTORS 16u
	#define LDX12_MAX_DSV_DESCRIPTORS 4u
#elif defined( LDX12_MEDIUM_RESOURCES )
	#define LDX12_MAX_RESOURCES 1024u
	#define LDX12_MAX_RTV_DESCRIPTORS 32u
	#define LDX12_MAX_DSV_DESCRIPTORS 8u
#else
	#define LDX12_MAX_RESOURCES 4096u
	#define LDX12_MAX_RTV_DESCRIPTORS 64u
	#define LDX12_MAX_DSV_DESCRIPTORS 12u
#endif

#define LDX12_DESCRIPTOR_SLOT_INVALID 0u

#define LDX12_CONSTANT_BUFFER_RING_SIZE_BYTES ( 64u * 1024u )
#define LDX12_CONSTANT_BUFFER_RING_ALIGNMENT 16u

#define LDX12_FREE_CBV_SLOT_FIRST 1u
#define LDX12_FREE_CBV_SLOT_COUNT 5u
#define LDX12_ENGINE_CBV_SLOT_FIRST 6u
#define LDX12_ENGINE_CBV_SLOT_COUNT 5u
#define LDX12_CBV_SLOT_COUNT 10u
#define LDX12_CBV_SLOT_LAST 10u

#define LDX12_FREE_SRV_SLOT_FIRST 11u
#define LDX12_FREE_SRV_SLOT_COUNT 5u
#define LDX12_ENGINE_SRV_SLOT_FIRST 16u
#define LDX12_ENGINE_SRV_SLOT_COUNT 5u
#define LDX12_SRV_SLOT_COUNT 10u
#define LDX12_SRV_SLOT_LAST 20u

#define LDX12_FREE_RW_SLOT_FIRST 21u
#define LDX12_FREE_RW_SLOT_COUNT 3u
#define LDX12_ENGINE_RW_SLOT_FIRST 24u
#define LDX12_ENGINE_RW_SLOT_COUNT 2u
#define LDX12_RW_SLOT_COUNT 5u
#define LDX12_RW_SLOT_LAST 25u

#define LDX12_BINDLESS_FIXED_SLOT_FIRST 1u
#define LDX12_BINDLESS_FIXED_SLOT_LAST LDX12_RW_SLOT_LAST
#define LDX12_BINDLESS_DYNAMIC_SLOT_FIRST ( LDX12_BINDLESS_FIXED_SLOT_LAST + 1u )

#define LDX12_SAMPLER_SLOT_LINEAR_CLAMP 0u
#define LDX12_SAMPLER_SLOT_LINEAR_WRAP 1u
#define LDX12_SAMPLER_SLOT_POINT_CLAMP 2u
#define LDX12_SAMPLER_SLOT_SHADOW_COMPARISON 3u
#define LDX12_BUILT_IN_SAMPLER_COUNT 4u
#define LDX12_CUSTOM_SAMPLER_SLOT_FIRST LDX12_BUILT_IN_SAMPLER_COUNT
#define LDX12_CUSTOM_SAMPLER_COUNT 4u
#define LDX12_SAMPLER_COUNT 8u

namespace ldx12
{
	enum class ConstantBufferSlot : uint32_t
	{
		Invalid = LDX12_DESCRIPTOR_SLOT_INVALID,

		FreeCB0 = LDX12_FREE_CBV_SLOT_FIRST,
		FreeCB1,
		FreeCB2,
		FreeCB3,
		FreeCB4,

		EngineRingBuffer0 = LDX12_ENGINE_CBV_SLOT_FIRST,
		EngineRingBuffer1,
		EngineObject,
		EngineMaterial,
		EngineLighting,
	};

	enum class ShaderResourceSlot : uint32_t
	{
		Invalid = LDX12_DESCRIPTOR_SLOT_INVALID,

		FreeSRV0 = LDX12_FREE_SRV_SLOT_FIRST,
		FreeSRV1,
		FreeSRV2,
		FreeSRV3,
		FreeSRV4,

		EngineScene = LDX12_ENGINE_SRV_SLOT_FIRST,
		EngineInstances,
		EngineMaterials,
		EngineMeshes,
		EngineTextures,
	};

	enum class ReadWriteResourceSlot : uint32_t
	{
		Invalid = LDX12_DESCRIPTOR_SLOT_INVALID,

		FreeRW0 = LDX12_FREE_RW_SLOT_FIRST,
		FreeRW1,
		FreeRW2,

		EngineScratch0 = LDX12_ENGINE_RW_SLOT_FIRST,
		EngineScratch1,
	};

	enum class SamplerSlot : uint32_t
	{
		LinearClamp = LDX12_SAMPLER_SLOT_LINEAR_CLAMP,
		LinearWrap = LDX12_SAMPLER_SLOT_LINEAR_WRAP,
		PointClamp = LDX12_SAMPLER_SLOT_POINT_CLAMP,
		ShadowComparison = LDX12_SAMPLER_SLOT_SHADOW_COMPARISON,
	};

	template <typename SlotType>
	concept BindingSlot =
		std::is_same_v<SlotType, ConstantBufferSlot> || std::is_same_v<SlotType, ShaderResourceSlot> || std::is_same_v<SlotType, ReadWriteResourceSlot>;

	template <BindingSlot SlotType>
	[[nodiscard]] constexpr uint32_t ToSlotIndex( SlotType slot ) noexcept
	{
		return static_cast<uint32_t>( slot );
	}

	[[nodiscard]] constexpr bool IsFreeConstantBufferSlot( ConstantBufferSlot slot ) noexcept
	{
		const uint32_t index = ToSlotIndex( slot );
		return index >= LDX12_FREE_CBV_SLOT_FIRST && index < LDX12_FREE_CBV_SLOT_FIRST + LDX12_FREE_CBV_SLOT_COUNT;
	}

	[[nodiscard]] constexpr bool IsEngineConstantBufferSlot( ConstantBufferSlot slot ) noexcept
	{
		const uint32_t index = ToSlotIndex( slot );
		return index >= LDX12_ENGINE_CBV_SLOT_FIRST && index < LDX12_ENGINE_CBV_SLOT_FIRST + LDX12_ENGINE_CBV_SLOT_COUNT;
	}

	[[nodiscard]] constexpr bool IsValidConstantBufferSlot( ConstantBufferSlot slot ) noexcept
	{
		return IsFreeConstantBufferSlot( slot ) || IsEngineConstantBufferSlot( slot );
	}

	[[nodiscard]] constexpr bool IsFreeShaderResourceSlot( ShaderResourceSlot slot ) noexcept
	{
		const uint32_t index = ToSlotIndex( slot );
		return index >= LDX12_FREE_SRV_SLOT_FIRST && index < LDX12_FREE_SRV_SLOT_FIRST + LDX12_FREE_SRV_SLOT_COUNT;
	}

	[[nodiscard]] constexpr bool IsEngineShaderResourceSlot( ShaderResourceSlot slot ) noexcept
	{
		const uint32_t index = ToSlotIndex( slot );
		return index >= LDX12_ENGINE_SRV_SLOT_FIRST && index < LDX12_ENGINE_SRV_SLOT_FIRST + LDX12_ENGINE_SRV_SLOT_COUNT;
	}

	[[nodiscard]] constexpr bool IsValidShaderResourceSlot( ShaderResourceSlot slot ) noexcept
	{
		return IsFreeShaderResourceSlot( slot ) || IsEngineShaderResourceSlot( slot );
	}

	[[nodiscard]] constexpr bool IsFreeReadWriteResourceSlot( ReadWriteResourceSlot slot ) noexcept
	{
		const uint32_t index = ToSlotIndex( slot );
		return index >= LDX12_FREE_RW_SLOT_FIRST && index < LDX12_FREE_RW_SLOT_FIRST + LDX12_FREE_RW_SLOT_COUNT;
	}

	[[nodiscard]] constexpr bool IsEngineReadWriteResourceSlot( ReadWriteResourceSlot slot ) noexcept
	{
		const uint32_t index = ToSlotIndex( slot );
		return index >= LDX12_ENGINE_RW_SLOT_FIRST && index < LDX12_ENGINE_RW_SLOT_FIRST + LDX12_ENGINE_RW_SLOT_COUNT;
	}

	[[nodiscard]] constexpr bool IsValidReadWriteResourceSlot( ReadWriteResourceSlot slot ) noexcept
	{
		return IsFreeReadWriteResourceSlot( slot ) || IsEngineReadWriteResourceSlot( slot );
	}

	[[nodiscard]] constexpr uint32_t ToSamplerIndex( SamplerSlot slot ) noexcept
	{
		return static_cast<uint32_t>( slot );
	}
}
