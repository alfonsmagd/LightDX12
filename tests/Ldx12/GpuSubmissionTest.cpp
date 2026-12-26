#include "TestTemplate.hpp"

#include <array>

namespace ldx12::tests
{
	void TestGpuSubmissionSynchronization()
	{
		ContextDesc context{};
		context.enableDebugLayer = true;
		context.preferHighPerformanceAdapter = false;

		DeviceManagerGuard guard;
		DeviceManager& manager = DeviceManager::Initialize( context );
		guard.active = true;
		RenderDevice& device = *manager.GetRenderDevice();

		TextureDesc targetDesc{};
		targetDesc.debugName = "Batched render target";
		targetDesc.width = 2;
		targetDesc.height = 2;
		targetDesc.usage = TextureUsage::RenderTarget;

		const TextureHandle target = device.CreateTexture( targetDesc );

		TextureDesc uavDesc{};
		uavDesc.debugName = "Texture UAV barrier";
		uavDesc.usage = TextureUsage::UnorderedAccess;

		const TextureHandle uavTexture = device.CreateTexture( uavDesc );

		Framebuffer framebuffer{};
		framebuffer.color[ 0 ].texture = target;
		RenderPass renderPass{};
		renderPass.color[ 0 ].loadOp = LoadOp::Clear;
		renderPass.color[ 0 ].clearColor = { 1.0f, 0.0f, 0.0f, 1.0f };

		// Discarded transitions must not affect the next recording of this resource.
		CommandBuffer& cancelled = device.AcquireCommandBuffer();
		cancelled.CmdTransitionTexture( target, D3D12_RESOURCE_STATE_COPY_DEST );
		device.Discard( cancelled );
		RequireThrows<std::invalid_argument>( [ & ] { device.Discard( cancelled ); }, "Discard accepted an inactive command buffer." );

		// Record both passes before submitting; the second pass must see the first pass's state.
		CommandBuffer& first = device.AcquireCommandBuffer();
		first.CmdBeginRendering( renderPass, framebuffer );
		first.CmdEndRendering();
		first.CmdTransitionTexture( target, D3D12_RESOURCE_STATE_COPY_SOURCE );

		first.CmdTransitionTexture( uavTexture, D3D12_RESOURCE_STATE_UNORDERED_ACCESS );
		first.CmdUavBarrier( uavTexture );

		renderPass.color[ 0 ].clearColor = { 0.0f, 1.0f, 0.0f, 1.0f };
		CommandBuffer& second = device.AcquireCommandBuffer();
		second.CmdBeginRendering( renderPass, framebuffer );
		second.CmdEndRendering();

		CommandBuffer* batch[] = { &first, &second };
		const SubmitHandle submission = device.SubmitBatch( batch, 2 );

		device.Wait( submission );
		std::array<uint32_t, 4> pixels{};

		device.DownloadTexture2D( target, pixels.data(), 2u * sizeof( uint32_t ), sizeof( pixels ) );
		const std::array<uint32_t, 4> expected = { 0xff00ff00u, 0xff00ff00u, 0xff00ff00u, 0xff00ff00u };

		Require( pixels == expected, "Batched passes did not leave the second pass's green pixels." );

		// Record the final pass first, then submit it after two state changes and an unrelated recording.
		renderPass.color[ 0 ].clearColor = { 0.0f, 0.0f, 1.0f, 1.0f };

		CommandBuffer& finalPass = device.AcquireCommandBuffer();

		finalPass.CmdBeginRendering( renderPass, framebuffer );
		finalPass.CmdEndRendering();

		CommandBuffer& sourceTransition = device.AcquireCommandBuffer();

		sourceTransition.CmdTransitionTexture( target, D3D12_RESOURCE_STATE_COPY_SOURCE );

		CommandBuffer& destinationTransition = device.AcquireCommandBuffer();

		destinationTransition.CmdTransitionTexture( target, D3D12_RESOURCE_STATE_COPY_DEST );

		CommandBuffer& empty = device.AcquireCommandBuffer();
		CommandBuffer* reorderedBatch[] = { &sourceTransition, &destinationTransition, &empty, &finalPass };
		const SubmitHandle reorderedSubmission = device.SubmitBatch( reorderedBatch, 4 );

		device.Wait( reorderedSubmission );
		device.DownloadTexture2D( target, pixels.data(), 2u * sizeof( uint32_t ), sizeof( pixels ) );

		const std::array<uint32_t, 4> expectedBlue = { 0xffff0000u, 0xffff0000u, 0xffff0000u, 0xffff0000u };

		Require( pixels == expectedBlue, "Reordered recordings did not use the latest resource state across the empty recording." );

		targetDesc.debugName = "Second batched render target";
		const TextureHandle secondTarget = device.CreateTexture( targetDesc );

		// Bind RTVs in reverse allocation order to exercise separate descriptor handles.
		framebuffer.color[ 0 ].texture = secondTarget;
		framebuffer.color[ 1 ].texture = target;
		renderPass.color[ 0 ].loadOp = LoadOp::Clear;
		renderPass.color[ 0 ].clearColor = { 1.0f, 0.0f, 0.0f, 1.0f };
		renderPass.color[ 1 ].loadOp = LoadOp::Load;

		CommandBuffer& preservePass = device.AcquireCommandBuffer();
		preservePass.CmdBeginRendering( renderPass, framebuffer );
		preservePass.CmdEndRendering();
		const SubmitHandle preserveSubmission = device.Submit( preservePass );
		device.Wait( preserveSubmission );

		device.DownloadTexture2D( target, pixels.data(), 2u * sizeof( uint32_t ), sizeof( pixels ) );
		Require( pixels == expectedBlue, "LoadOp::Load did not preserve the first target's blue pixels." );
		device.DownloadTexture2D( secondTarget, pixels.data(), 2u * sizeof( uint32_t ), sizeof( pixels ) );
		const std::array<uint32_t, 4> expectedRed = { 0xff0000ffu, 0xff0000ffu, 0xff0000ffu, 0xff0000ffu };
		Require( pixels == expectedRed, "LoadOp::Clear did not clear the second target to red." );

		device.Destroy( secondTarget );
		device.Destroy( target );
		device.Destroy( uavTexture );
		device.WaitIdle();
	}
}
