#include "Ldx12/Ldx12.hpp"
#include "Ldx12Utils/AppLdx.hpp"

using namespace ldx12;

int WINAPI wWinMain( HINSTANCE instance, HINSTANCE, PWSTR, int showCommand )
{
	utils::AppLdxDesc appDesc{};
	appDesc.instance = instance;
	appDesc.showCommand = showCommand;
	appDesc.className = L"Ldx12ReloadingShaderCache";
	appDesc.title = L"30 Reloading Shader Cache | Edit shaders/Triangle.hlsl and save";
	appDesc.width = 960;
	appDesc.height = 600;

	utils::AppLdx app( appDesc );

	ContextDesc context{};
	SwapchainDesc swapchain{};
	swapchain.window = MakeWin32WindowHandle( app.GetWindow() );
	swapchain.width = appDesc.width;
	swapchain.height = appDesc.height;
	swapchain.vsync = true;

	DeviceManager& manager = DeviceManager::Initialize( context, swapchain );
	app.SetDeviceManager( manager );
	RenderDevice& device = *manager.GetRenderDevice();

	RenderPipelineDesc desc{};
	desc.CacheFolder( LDX12_SHADER_DIRECTORY );
	desc.vertexShader.sourceName = "Triangle.hlsl";
	desc.vertexShader.entryPoint = "VSMain";
	desc.fragmentShader.sourceName = "Triangle.hlsl";
	desc.fragmentShader.entryPoint = "PSMain";
	desc.depthStencilState.DepthEnable = FALSE;
	desc.depthStencilState.StencilEnable = FALSE;

	RenderPipelineState pipeline = device.CreateRenderPipeline( desc );
	RenderPipelineState pipeline2 = device.CreateRenderPipeline( desc );


	while( app.PumpMessages() )
	{
		if( app.IsWindowMinimized() )
		{
			WaitMessage();
			continue;
		}

		const TextureHandle backbuffer = device.GetCurrentSwapchainTexture();

		RenderPass pass{};
		pass.color[ 0 ].loadOp = LoadOp::Clear;
		pass.color[ 0 ].clearColor = { 0.035f, 0.045f, 0.065f, 1.0f };

		Framebuffer framebuffer{};
		framebuffer.color[ 0 ].texture = backbuffer;

		CommandBuffer& commands = device.AcquireCommandBuffer();
		commands.CmdBeginRendering( pass, framebuffer );

		if( pipeline.Valid() )
		{
			commands.CmdBindRenderPipeline( pipeline );
			commands.CmdDraw( 3 );
		}

		commands.CmdEndRendering();
		device.Submit( commands, backbuffer );
	}

	manager.WaitIdle();
	pipeline = {};
	DeviceManager::ShutdownSingleton();
	return 0;
}
