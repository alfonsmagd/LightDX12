#include "Ldx12/HLSLLoader.hpp"
#include "Ldx12/Ldx12.hpp"
#include "Ldx12Utils/AppLdx.hpp"
#include "Ldx12Utils/DepthTarget.hpp"
#include "Ldx12Utils/Geometry.hpp"

#include <DirectXMath.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <exception>
#include <filesystem>

using namespace DirectX;
using namespace ldx12;

namespace
{
	struct DensityBox
	{
		XMFLOAT4 minimumAndDensity = {};
		XMFLOAT4 maximum = {};
	};

	struct DensityConstants
	{
		XMFLOAT4X4 viewProjection = {};
		XMFLOAT4X4 inverseViewProjection = {};
		XMFLOAT4 cameraPosition = {};
		XMFLOAT4 cameraForwardAndNear = {};
		XMFLOAT4 gridSizeAndFar = {};
		std::array<DensityBox, 2> boxes = {};
		uint32_t densitySrvIndex = 0;
		uint32_t densityUavIndex = 0;
		uint32_t selectedSlice = 98;
		uint32_t padding = 0;
	};

	struct ObjectConstants
	{
		XMFLOAT4X4 model = {};
		XMFLOAT4 diffuseColor = {};
	};

	static_assert( sizeof( DensityBox ) == 32 );
	static_assert( sizeof( DensityConstants ) == 256 );
	static_assert( sizeof( ObjectConstants ) == 80 );
}

int WINAPI wWinMain( HINSTANCE instance, HINSTANCE, PWSTR, int showCommand )
{
	try
	{
		constexpr uint32_t initialWidth = 1280;
		constexpr uint32_t initialHeight = 720;
		constexpr uint32_t gridWidth = 160;
		constexpr uint32_t gridHeight = 90;
		constexpr uint16_t gridDepth = 128;
		constexpr float nearPlane = 0.1f;
		constexpr float farPlane = 30.0f;

		HLSLLoader::SetRootDirectory( std::filesystem::path( __FILE__ ).parent_path() );

		// Window and device.
		utils::AppLdxDesc appDesc{};
		appDesc.instance = instance;
		appDesc.showCommand = showCommand;
		appDesc.className = L"Ldx12VolumetricFogWindow";
		appDesc.title = L"Ldx12 - Exercise 1: density";
		appDesc.width = initialWidth;
		appDesc.height = initialHeight;

		utils::AppLdx app( appDesc );

		ContextDesc contextDesc{};
		contextDesc.enableDebugLayer = true;

		SwapchainDesc swapchainDesc{};
		swapchainDesc.window = MakeWin32WindowHandle( app.GetWindow() );
		swapchainDesc.width = initialWidth;
		swapchainDesc.height = initialHeight;
		swapchainDesc.vsync = true;

		DeviceManager& manager = DeviceManager::Initialize( contextDesc, swapchainDesc );
		app.SetDeviceManager( manager );
		RenderDevice& device = *manager.GetRenderDevice();

		// Keep the 3D scene visible while density is generated separately.
		utils::GeometryBuffers plane = utils::CreateQuad( device );
		utils::GeometryBuffers cube = utils::CreateCube( device );
		utils::DepthTarget depthTarget( device );

		// Each cell stores one number: its density.
		TextureDesc densityDesc{};
		densityDesc.debugName = "Density grid";
		densityDesc.width = gridWidth;
		densityDesc.height = gridHeight;
		densityDesc.depthOrArraySize = gridDepth;
		densityDesc.dimension = TextureDimension::Texture3D;
		densityDesc.format = DXGI_FORMAT_R32_FLOAT;
		densityDesc.usage = TextureUsage::Sampled | TextureUsage::UnorderedAccess;

		TextureHandle densityGrid = device.CreateTexture( densityDesc );

		// Generate density, then display one layer of the grid.
		ComputePipelineDesc injectDesc{};
		injectDesc.computeShader = HLSLLoader::LoadStage( "shaders/FogInject.hlsl", "cs_6_6", "CSMain" );

		ComputePipelineState injectPipeline = device.CreateComputePipeline( injectDesc );

		RenderPipelineDesc previewDesc{};
		previewDesc.vertexShader = HLSLLoader::LoadStage( "shaders/FogScene.hlsl", "vs_6_6", "VSMain" );
		previewDesc.fragmentShader = HLSLLoader::LoadStage( "shaders/FogScene.hlsl", "ps_6_6", "PSMain" );
		previewDesc.color[ 0 ].format = DXGI_FORMAT_R8G8B8A8_UNORM;
		previewDesc.depthFormat = DXGI_FORMAT_D32_FLOAT;
		previewDesc.rasterizerState.CullMode = D3D12_CULL_MODE_NONE;
		previewDesc.depthStencilState.DepthEnable = FALSE;
		previewDesc.depthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;

		RenderPipelineState previewPipeline = device.CreateRenderPipeline( previewDesc );

		RenderPipelineDesc planeDesc{};
		planeDesc.vertexShader = HLSLLoader::LoadStage( "shaders/FogScene.hlsl", "vs_6_6", "VSGeometry" );
		planeDesc.fragmentShader = HLSLLoader::LoadStage( "shaders/FogScene.hlsl", "ps_6_6", "PSPlane" );
		planeDesc.color[ 0 ].format = DXGI_FORMAT_R8G8B8A8_UNORM;
		planeDesc.depthFormat = DXGI_FORMAT_D32_FLOAT;
		planeDesc.inputElements[ 0 ].semanticName = "POSITION";
		planeDesc.inputElements[ 0 ].format = DXGI_FORMAT_R32G32B32_FLOAT;
		planeDesc.rasterizerState.CullMode = D3D12_CULL_MODE_NONE;
		planeDesc.depthStencilState.DepthEnable = TRUE;
		planeDesc.depthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
		planeDesc.depthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;

		RenderPipelineState planePipeline = device.CreateRenderPipeline( planeDesc );

		RenderPipelineDesc cubeDesc = planeDesc;
		cubeDesc.fragmentShader = HLSLLoader::LoadStage( "shaders/FogScene.hlsl", "ps_6_6", "PSDiffuse" );

		RenderPipelineState cubePipeline = device.CreateRenderPipeline( cubeDesc );

		// Scene parameters shared by the compute and graphics shaders.
		DensityConstants frame{};
		frame.gridSizeAndFar = { float( gridWidth ), float( gridHeight ), float( gridDepth ), farPlane };
		frame.densitySrvIndex = device.GetBindlessIndex( densityGrid );
		frame.densityUavIndex = device.GetUnorderedAccessIndex( densityGrid );

		frame.boxes[ 0 ].minimumAndDensity = { -2.0f, 0.0f, -1.0f, 0.5f };
		frame.boxes[ 0 ].maximum = { 1.0f, 3.0f, 2.0f, 0.0f };

		const std::array<XMFLOAT4, 2> cubeColors = { XMFLOAT4{ 0.8f, 0.2f, 0.16f, 1.0f }, XMFLOAT4{ 0.16f, 0.3f, 0.8f, 1.0f } };

		XMFLOAT3 cameraPosition = { 0.0f, 1.7f, -7.0f };
		XMFLOAT3 secondBoxCenter = { 1.1f, 1.5f, 1.3f };
		float yaw = 0.0f;
		float pitch = -0.08f;
		auto previousTime = std::chrono::steady_clock::now();
		uint32_t displayedSlice = gridDepth;
		bool showDensity = false;

		while( app.PumpMessages() )
		{
			if( app.WasKeyPressed( VK_ESCAPE ) )
			{
				break;
			}

			if( app.IsWindowMinimized() )
			{
				previousTime = std::chrono::steady_clock::now();
				WaitMessage();
				continue;
			}

			const auto now = std::chrono::steady_clock::now();
			const float deltaTime = std::min( std::chrono::duration<float>( now - previousTime ).count(), 0.05f );
			previousTime = now;

			// Move the camera and the second box; inspect depth layers with Page Up/Down.
			if( GetForegroundWindow() == app.GetWindow() )
			{
				if( app.WasKeyPressed( VK_F1 ) )
				{
					showDensity = !showDensity;
					displayedSlice = gridDepth;
				}

				if( app.WasKeyPressed( 'R' ) )
				{
					cameraPosition = { 0.0f, 1.7f, -7.0f };
					secondBoxCenter = { 1.1f, 1.5f, 1.3f };
					frame.selectedSlice = 98;
					yaw = 0.0f;
					pitch = -0.08f;
				}

				if( app.IsLeftMouseButtonDown() )
				{
					yaw += float( app.GetMouseDeltaX() ) * 0.003f;
					pitch -= float( app.GetMouseDeltaY() ) * 0.003f;
					pitch = std::clamp( pitch, -1.5f, 1.5f );
				}

				const float forwardInput = float( ( GetAsyncKeyState( 'W' ) & 0x8000 ) != 0 ) - float( ( GetAsyncKeyState( 'S' ) & 0x8000 ) != 0 );
				const float rightInput = float( ( GetAsyncKeyState( 'D' ) & 0x8000 ) != 0 ) - float( ( GetAsyncKeyState( 'A' ) & 0x8000 ) != 0 );
				const float inputLength = std::max( std::sqrt( forwardInput * forwardInput + rightInput * rightInput ), 1.0f );
				const float moveDistance = 3.0f * deltaTime / inputLength;

				cameraPosition.x += ( std::sin( yaw ) * forwardInput + std::cos( yaw ) * rightInput ) * moveDistance;
				cameraPosition.z += ( std::cos( yaw ) * forwardInput - std::sin( yaw ) * rightInput ) * moveDistance;

				const float boxInputX = float( ( GetAsyncKeyState( VK_RIGHT ) & 0x8000 ) != 0 ) - float( ( GetAsyncKeyState( VK_LEFT ) & 0x8000 ) != 0 );
				const float boxInputZ = float( ( GetAsyncKeyState( VK_UP ) & 0x8000 ) != 0 ) - float( ( GetAsyncKeyState( VK_DOWN ) & 0x8000 ) != 0 );

				secondBoxCenter.x += boxInputX * deltaTime * 2.0f;
				secondBoxCenter.z += boxInputZ * deltaTime * 2.0f;

				if( app.WasKeyPressed( VK_PRIOR ) && frame.selectedSlice + 1 < gridDepth )
				{
					++frame.selectedSlice;
				}

				if( app.WasKeyPressed( VK_NEXT ) && frame.selectedSlice > 0 )
				{
					--frame.selectedSlice;
				}
			}

			// Update camera matrices and the movable fog volume.
			const uint32_t width = manager.GetWidth();
			const uint32_t height = manager.GetHeight();
			const float aspectRatio = float( width ) / float( height );
			const XMVECTOR forward = XMVectorSet( std::sin( yaw ) * std::cos( pitch ), std::sin( pitch ), std::cos( yaw ) * std::cos( pitch ), 0.0f );
			const XMMATRIX view = XMMatrixLookToLH( XMLoadFloat3( &cameraPosition ), forward, XMVectorSet( 0.0f, 1.0f, 0.0f, 0.0f ) );
			const XMMATRIX projection = XMMatrixPerspectiveFovLH( XMConvertToRadians( 60.0f ), aspectRatio, nearPlane, farPlane );
			const XMMATRIX viewProjection = view * projection;

			XMStoreFloat4x4( &frame.viewProjection, viewProjection );
			XMStoreFloat4x4( &frame.inverseViewProjection, XMMatrixInverse( nullptr, viewProjection ) );
			frame.cameraPosition = { cameraPosition.x, cameraPosition.y, cameraPosition.z, 0.0f };
			XMStoreFloat4( &frame.cameraForwardAndNear, forward );
			frame.cameraForwardAndNear.w = nearPlane;
			frame.boxes[ 1 ].minimumAndDensity = { secondBoxCenter.x - 1.5f, secondBoxCenter.y - 1.5f, secondBoxCenter.z - 1.5f, 0.5f };
			frame.boxes[ 1 ].maximum = { secondBoxCenter.x + 1.5f, secondBoxCenter.y + 1.5f, secondBoxCenter.z + 1.5f, 0.0f };

			if( displayedSlice != frame.selectedSlice )
			{
				const float sliceFraction = ( float( frame.selectedSlice ) + 0.5f ) / float( gridDepth );
				const float sliceDistance = nearPlane * std::pow( farPlane / nearPlane, sliceFraction );
				wchar_t title[ 160 ] = {};

				if( showDensity )
				{
					std::swprintf( title,
						std::size( title ),
						L"Ldx12 - Density | Layer %u / %u | View Z %.2f | PgUp/PgDn: layer | F1: scene",
						frame.selectedSlice,
						gridDepth - 1,
						sliceDistance );
				}
				else
				{
					std::swprintf( title,
						std::size( title ),
						L"Ldx12 - Plane and two cubes | WASD: move | Left drag: look | Arrows: second cube | F1: density" );
				}
				SetWindowTextW( app.GetWindow(), title );
				displayedSlice = frame.selectedSlice;
			}

			depthTarget.Resize( width, height );

			CommandBuffer& commands = device.AcquireCommandBuffer();
			device.SetConstantBuffer( commands, frame );

			// 1. Generate one density value per cell.
			commands.CmdTransitionTexture( densityGrid, D3D12_RESOURCE_STATE_UNORDERED_ACCESS );
			commands.CmdBindComputePipeline( injectPipeline );
			commands.CmdDispatch( ( gridWidth + 7 ) / 8, ( gridHeight + 7 ) / 8, gridDepth );
			commands.CmdTransitionTexture( densityGrid, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE );

			// 2. Draw the 3D scene. F1 switches to the density data for inspection.
			const TextureHandle backbuffer = device.GetCurrentSwapchainTexture();

			RenderPass renderPass{};
			renderPass.color[ 0 ].loadOp = LoadOp::Clear;
			renderPass.color[ 0 ].clearColor = { 0.08f, 0.1f, 0.14f, 1.0f };
			renderPass.depthStencil.depthLoadOp = LoadOp::Clear;
			renderPass.depthStencil.clearDepth = 1.0f;

			Framebuffer framebuffer{};
			framebuffer.color[ 0 ].texture = backbuffer;
			framebuffer.depthStencil.texture = depthTarget.GetTexture();

			commands.CmdBeginRendering( renderPass, framebuffer );

			if( showDensity )
			{
				commands.CmdBindRenderPipeline( previewPipeline );
				commands.CmdDraw( 3 );
			}
			else
			{
				ObjectConstants object{};
				const XMMATRIX planeModel = XMMatrixScaling( 15.0f, 15.0f, 1.0f ) * XMMatrixRotationX( XM_PIDIV2 );

				XMStoreFloat4x4( &object.model, planeModel );
				device.SetConstantBuffer( commands, object, 1 );
				commands.CmdBindRenderPipeline( planePipeline );
				commands.CmdBindVertexBuffer( plane.vertexBuffer );
				commands.CmdBindIndexBuffer( plane.indexBuffer );
				commands.CmdDrawIndexed( plane.indexCount );

				commands.CmdBindRenderPipeline( cubePipeline );
				commands.CmdBindVertexBuffer( cube.vertexBuffer );
				commands.CmdBindIndexBuffer( cube.indexBuffer );

				for( uint32_t boxIndex = 0; boxIndex < frame.boxes.size(); ++boxIndex )
				{
					const XMFLOAT4 minimum = frame.boxes[ boxIndex ].minimumAndDensity;
					const XMFLOAT4 maximum = frame.boxes[ boxIndex ].maximum;
					const XMFLOAT3 halfSize = { ( maximum.x - minimum.x ) * 0.5f, ( maximum.y - minimum.y ) * 0.5f, ( maximum.z - minimum.z ) * 0.5f };
					const XMFLOAT3 center = { ( maximum.x + minimum.x ) * 0.5f, ( maximum.y + minimum.y ) * 0.5f, ( maximum.z + minimum.z ) * 0.5f };
					const XMMATRIX model = XMMatrixScaling( halfSize.x, halfSize.y, halfSize.z ) * XMMatrixTranslation( center.x, center.y, center.z );

					XMStoreFloat4x4( &object.model, model );
					object.diffuseColor = cubeColors[ boxIndex ];
					device.SetConstantBuffer( commands, object, 1 );
					commands.CmdDrawIndexed( cube.indexCount );
				}
			}

			commands.CmdEndRendering();

			device.Submit( commands, backbuffer );
		}

		// Release GPU resources before shutting down the device.
		device.WaitIdle();
		depthTarget.Reset();
		utils::DestroyGeometry( device, plane );
		utils::DestroyGeometry( device, cube );
		device.Destroy( densityGrid );
		cubePipeline = {};
		planePipeline = {};
		previewPipeline = {};
		injectPipeline = {};
		DeviceManager::ShutdownSingleton();
		return 0;
	}
	catch( const std::exception& error )
	{
		DeviceManager::ShutdownSingleton();
		MessageBoxA( nullptr, error.what(), "Ldx12 Volumetric Fog failed", MB_ICONERROR | MB_OK );
		return 1;
	}
}
