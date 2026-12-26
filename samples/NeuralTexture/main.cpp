#include "GpuTimers.hpp"
#include "LinAlg.hpp"
#include "Network.hpp"

#include "Ldx12/HLSLLoader.hpp"
#include "Ldx12Utils/AppLdx.hpp"

#include <cwchar>
#include <exception>
#include <filesystem>

using namespace ldx12;
using namespace neural;

#if defined( NEURAL_TEXTURE_LINALG )
extern "C"
{
	__declspec( dllexport ) extern const UINT D3D12SDKVersion = 621;
	__declspec( dllexport ) extern const char* D3D12SDKPath = ".\\D3D12\\";
}
#endif

namespace
{
	struct TrainingConstants
	{
		uint32_t targetIndex;
		uint32_t weightsIndex;
		uint32_t gradientsIndex;
		uint32_t packedWeightsIndex;
		uint32_t adamStateIndex;
		uint32_t step;
		float learningRate;
	};

	ComputePipelineState CreateComputePipeline( RenderDevice& device, const char* path, const char* entry )
	{
		ComputePipelineDesc desc{};
		desc.computeShader = HLSLLoader::LoadStage( path, "cs_6_6", entry );

		return device.CreateComputePipeline( desc );
	}
}

int WINAPI wWinMain( HINSTANCE instance, HINSTANCE, PWSTR, int showCommand )
{
	try
	{
		constexpr uint32_t groupsPerAxis = imageSize / 8;
		constexpr uint32_t stepsPerFrame = 8;
		constexpr uint32_t timedDispatches = 8;

		HLSLLoader::SetRootDirectory( std::filesystem::path( __FILE__ ).parent_path() );

		utils::AppLdxDesc appDesc{};
		appDesc.instance = instance;
		appDesc.showCommand = showCommand;
		appDesc.className = L"Ldx12NeuralTexture";
		appDesc.title = L"Ldx12 Neural Texture";
		appDesc.width = 1080;
		appDesc.height = 360;

		utils::AppLdx app( appDesc );

		ContextDesc contextDesc{};
		contextDesc.enableDebugLayer = false;

		SwapchainDesc swapchainDesc{};
		swapchainDesc.window = MakeWin32WindowHandle( app.GetWindow() );
		swapchainDesc.width = appDesc.width;
		swapchainDesc.height = appDesc.height;
		swapchainDesc.vsync = true;

		DeviceManager& manager = DeviceManager::Initialize( contextDesc, swapchainDesc );
		app.SetDeviceManager( manager );
		RenderDevice& device = *manager.GetRenderDevice();

		{
			// Training data and parameter storage.
			const TargetPixels targetPixels = MakeTargetTexture();
			const auto initialWeights = MakeInitialWeights();
			const std::array<float, 2 * parameterCount> initialMoments{};

			TextureDesc targetDesc{};
			targetDesc.debugName = "Training target";
			targetDesc.width = imageSize;
			targetDesc.height = imageSize;
			targetDesc.data = targetPixels.data();
			targetDesc.rowPitch = sizeof( TargetPixels::value_type ) * imageSize;
			targetDesc.slicePitch = sizeof( targetPixels );

			const TextureHandle target = device.CreateTexture( targetDesc );
			const BufferHandle weights = CreateRawBuffer( device, "FP32 training weights", sizeof( initialWeights ), initialWeights.data() );
			const BufferHandle gradients = CreateRawBuffer( device, "Per-sample gradients", batchSize * sizeof( initialWeights ) );
			const BufferHandle adamState = CreateRawBuffer( device, "Adam gradient history", sizeof( initialMoments ), initialMoments.data() );
			const BufferHandle packedWeights = CreateRawBuffer( device, "FP16 inference weights", packedParameterCount * sizeof( uint32_t ) );
			const BufferHandle scalarOutput = CreateRawBuffer( device, "HLSL reconstruction", reconstructionBytes );

			// Optional native inference pass and GPU timestamp readback.
			const D3D12Native native = device.GetNative();
			const LinAlgReconstruction linAlg( native.GetDevice() );
			const bool hasLinAlg = linAlg.Available();
			const BufferHandle linAlgOutput = hasLinAlg ? CreateRawBuffer( device, "LinAlg reconstruction", reconstructionBytes ) : BufferHandle{};
			const GpuTimers timers( native );

			const ComputePipelineState computeGradients = CreateComputePipeline( device, "shaders/Train.hlsl", "ComputeGradients" );
			const ComputePipelineState updateWeights = CreateComputePipeline( device, "shaders/Train.hlsl", "UpdateWeights" );
			const ComputePipelineState packWeights = CreateComputePipeline( device, "shaders/Train.hlsl", "PackWeights" );
			const ComputePipelineState reconstruct = CreateComputePipeline( device, "shaders/Reconstruct.hlsl", "main" );

			RenderPipelineDesc displayDesc{};
			displayDesc.vertexShader = HLSLLoader::LoadStage( "shaders/Display.hlsl", "vs_6_6", "VSMain" );
			displayDesc.fragmentShader = HLSLLoader::LoadStage( "shaders/Display.hlsl", "ps_6_6", "PSMain" );
			displayDesc.color[ 0 ].format = contextDesc.swapchainFormat;
			displayDesc.rasterizerState.CullMode = D3D12_CULL_MODE_NONE;

			const RenderPipelineState display = device.CreateRenderPipeline( displayDesc );

			TrainingConstants training{};
			training.targetIndex = device.GetBindlessIndex( target );
			training.weightsIndex = device.GetUnorderedAccessIndex( weights );
			training.gradientsIndex = device.GetUnorderedAccessIndex( gradients );
			training.packedWeightsIndex = device.GetUnorderedAccessIndex( packedWeights );
			training.adamStateIndex = device.GetUnorderedAccessIndex( adamState );

			bool paused = false;
			bool showLinAlg = hasLinAlg;
			bool measuredInitialError = false;
			bool titleChanged = true;
			double initialMse = 0.0;
			ULONGLONG nextTitleUpdate = 0;
			GpuMeasurements measurement{};

			while( app.PumpMessages() )
			{
				if( app.IsWindowMinimized() )
				{
					WaitMessage();
					continue;
				}

				// Input.
				if( app.WasKeyPressed( VK_SPACE ) )
				{
					paused = !paused;
					titleChanged = true;
				}
				if( app.WasKeyPressed( 'L' ) && hasLinAlg )
				{
					showLinAlg = !showLinAlg;
					titleChanged = true;
				}
				if( app.WasKeyPressed( 'R' ) )
				{
					device.WriteBuffer( weights, 0, initialWeights.data(), sizeof( initialWeights ) );
					device.WriteBuffer( adamState, 0, initialMoments.data(), sizeof( initialMoments ) );
					training.step = 0;
					measuredInitialError = false;
				}

				// Reuse the last reconstruction while paused or after training completes.
				const bool shouldTrain = !paused && measuredInitialError && training.step < trainingSteps;
				if( !measuredInitialError || shouldTrain )
				{
					// Train the FP32 network with batches of sampled target texels.
					CommandBuffer& compute = device.AcquireCommandBuffer();
					ID3D12GraphicsCommandList* nativeCompute = native.GetCommandList( compute );

					compute.CmdTransitionTexture( target, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE );
					compute.CmdTransitionBuffer( weights, D3D12_RESOURCE_STATE_UNORDERED_ACCESS );
					compute.CmdTransitionBuffer( gradients, D3D12_RESOURCE_STATE_UNORDERED_ACCESS );
					compute.CmdTransitionBuffer( adamState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS );

					timers.Mark( nativeCompute, GpuTimers::TrainingStart );
					if( shouldTrain )
					{
						for( uint32_t batch = 0; batch < stepsPerFrame && training.step < trainingSteps; ++batch )
						{
							// Large early updates fit the shapes; smaller late updates settle their edges.
							const float remaining = 1.0f - float( training.step ) / float( trainingSteps );
							training.learningRate = 0.00005f + 0.00295f * remaining * remaining;

							compute.CmdPushConstants( training );
							compute.CmdBindComputePipeline( computeGradients );
							compute.CmdDispatch( 1 );
							compute.CmdUavBarrier( gradients );

							compute.CmdBindComputePipeline( updateWeights );
							compute.CmdDispatch( ( parameterCount + 63 ) / 64 );
							compute.CmdUavBarrier( weights );
							compute.CmdUavBarrier( gradients );
							compute.CmdUavBarrier( adamState );
							++training.step;
						}
					}
					timers.Mark( nativeCompute, GpuTimers::TrainingEnd );

					// Pack once so both reconstruction shaders see exactly the same weights.
					compute.CmdTransitionBuffer( packedWeights, D3D12_RESOURCE_STATE_UNORDERED_ACCESS );
					compute.CmdPushConstants( training );
					compute.CmdBindComputePipeline( packWeights );
					compute.CmdDispatch( ( packedParameterCount + 63 ) / 64 );
					compute.CmdTransitionBuffer( packedWeights, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE );

					// Time several complete reconstructions to reduce timestamp quantization.
					compute.CmdTransitionBuffer( scalarOutput, D3D12_RESOURCE_STATE_UNORDERED_ACCESS );
					const uint32_t reconstructionConstants[] = { device.GetBindlessIndex( packedWeights ), device.GetUnorderedAccessIndex( scalarOutput ) };
					compute.CmdPushConstants( reconstructionConstants );
					compute.CmdBindComputePipeline( reconstruct );
					timers.Mark( nativeCompute, GpuTimers::ScalarStart );
					for( uint32_t pass = 0; pass < timedDispatches; ++pass )
					{
						compute.CmdDispatch( groupsPerAxis, groupsPerAxis );
						compute.CmdUavBarrier( scalarOutput );
					}
					timers.Mark( nativeCompute, GpuTimers::ScalarEnd );
					compute.CmdTransitionBuffer( scalarOutput, D3D12_RESOURCE_STATE_COPY_SOURCE );

					ID3D12Resource* linAlgReadbackSource = nullptr;
					if( hasLinAlg )
					{
						compute.CmdTransitionBuffer( linAlgOutput, D3D12_RESOURCE_STATE_UNORDERED_ACCESS );
						linAlgReadbackSource = native.GetResource( linAlgOutput );
						linAlg.Bind( nativeCompute, native.GetResource( packedWeights ), linAlgReadbackSource );
						timers.Mark( nativeCompute, GpuTimers::LinAlgStart );
						for( uint32_t pass = 0; pass < timedDispatches; ++pass )
						{
							compute.CmdDispatch( groupsPerAxis, groupsPerAxis );
							compute.CmdUavBarrier( linAlgOutput );
						}
						timers.Mark( nativeCompute, GpuTimers::LinAlgEnd );
						compute.CmdTransitionBuffer( linAlgOutput, D3D12_RESOURCE_STATE_COPY_SOURCE );
					}

					timers.Resolve( nativeCompute, native.GetResource( scalarOutput ), linAlgReadbackSource );
					const SubmitHandle computeSubmission = device.Submit( compute );

					device.Wait( computeSubmission );
					measurement = timers.Read( targetPixels, hasLinAlg );
					titleChanged = true;
					if( !measuredInitialError )
					{
						initialMse = measurement.scalarMse;
						measuredInitialError = true;
					}
				}

				// A fresh command list restores the Ldx12 root signature for display.
				CommandBuffer& graphics = device.AcquireCommandBuffer();
				const BufferHandle shown = showLinAlg ? linAlgOutput : scalarOutput;
				graphics.CmdTransitionTexture( target, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE );
				graphics.CmdTransitionBuffer( shown, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE );

				const TextureHandle backbuffer = device.GetCurrentSwapchainTexture();
				RenderPass pass{};
				pass.color[ 0 ].loadOp = LoadOp::Clear;
				Framebuffer framebuffer{};
				framebuffer.color[ 0 ].texture = backbuffer;

				const uint32_t displayConstants[] = { training.targetIndex, device.GetBindlessIndex( shown ) };
				graphics.CmdBeginRendering( pass, framebuffer );
				graphics.CmdBindRenderPipeline( display );
				graphics.CmdPushConstants( displayConstants );
				graphics.CmdDraw( 3 );
				graphics.CmdEndRendering();
				const SubmitHandle displaySubmission = device.Submit( graphics, backbuffer );

				// Keep one frame in flight so the next update can reuse these buffers.
				device.Wait( displaySubmission );

				// Updating the title every frame can cause the window chrome to flicker.
				const ULONGLONG now = GetTickCount64();
				if( !titleChanged || now < nextTitleUpdate )
				{
					continue;
				}
				nextTitleUpdate = now + 250;
				titleChanged = false;

				wchar_t title[ 420 ]{};
				wchar_t accelerated[ 110 ]{};
				const double scalarMs = measurement.scalarMs / timedDispatches;
				if( hasLinAlg )
				{
					const double linAlgMs = measurement.linAlgMs / timedDispatches;
					if( linAlgMs > 0.0 )
					{
						const double throughput = pixelCount / ( 1000.0 * linAlgMs );
						swprintf_s( accelerated, L"LinAlg %.1f us / %.1f MPix/s / MSE %.5f", 1000.0 * linAlgMs, throughput, measurement.linAlgMse );
					}
					else
					{
						swprintf_s( accelerated, L"LinAlg timer unavailable / MSE %.5f", measurement.linAlgMse );
					}
				}
				else
				{
					swprintf_s( accelerated, L"%ls", linAlg.Status() );
				}

				const double throughput = scalarMs > 0.0 ? pixelCount / ( 1000.0 * scalarMs ) : 0.0;
				swprintf_s( title,
					L"Neural Texture | Step %u%ls | HLSL MSE %.5f -> %.5f | Train %.3f ms | HLSL %.1f us / %.1f MPix/s | %ls | Showing %ls",
					training.step,
					training.step == trainingSteps ? L" (complete)"
					: paused					   ? L" (paused)"
												   : L"",
					initialMse,
					measurement.scalarMse,
					measurement.trainingMs,
					1000.0 * scalarMs,
					throughput,
					accelerated,
					showLinAlg ? L"LinAlg" : L"HLSL" );
				SetWindowTextW( app.GetWindow(), title );
			}

			device.WaitIdle();
			if( hasLinAlg )
			{
				device.Destroy( linAlgOutput );
			}
			device.Destroy( scalarOutput );
			device.Destroy( packedWeights );
			device.Destroy( gradients );
			device.Destroy( adamState );
			device.Destroy( weights );
			device.Destroy( target );
		}

		DeviceManager::ShutdownSingleton();
		return 0;
	}
	catch( const std::exception& error )
	{
		DeviceManager::ShutdownSingleton();
		MessageBoxA( nullptr, error.what(), "Ldx12 Neural Texture", MB_OK | MB_ICONERROR );
		return 1;
	}
}
