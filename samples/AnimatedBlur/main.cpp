#include "SmolGaussian.hpp"

#include "App/ImGuiLayer.hpp"
#include "App/imgui_impl_ldx12.h"
#include "Ldx12/HLSLLoader.hpp"
#include "Ldx12Utils/AppLdx.hpp"
#include "Ldx12Utils/TextureLoader.hpp"

#include "imgui.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <filesystem>
#include <string>

#include <commdlg.h>

using namespace ldx12;

namespace
{
	constexpr uint32_t ourImageWidth = 1023;
	constexpr uint32_t ourImageHeight = 575;
	constexpr uint32_t ourFramesInFlight = 3;
	constexpr float ourSidebarWidth = 310.0f;

	struct Controls
	{
		float radiusX = 48.0f;
		float radiusY = 48.0f;
		float animationMaximum = 192.0f;
		float animationSpeed = 0.7f;
		float rotation = 0.0f;
		float highlightIntensity = 500.0f;
		float exposure = 0.0f;
		float comparison = 0.5f;
		int pattern = 0;
		bool linkAxes = true;
		bool animateRadius = false;
		bool rotateImage = false;
		bool compare = true;
	};

	struct SceneConstants
	{
		uint32_t sourceIndex = 0;
		uint32_t photographIndex = 0;
		uint32_t width = ourImageWidth;
		uint32_t height = ourImageHeight;
		uint32_t blurredIndex = 0;
		uint32_t originalDisplayIndex = 0;
		uint32_t blurredDisplayIndex = 0;
		uint32_t pattern = 0;
		float rotation = 0.0f;
		float highlightIntensity = 500.0f;
		float exposure = 0.0f;
		float padding = 0.0f;
	};

	bool HandleImGuiMessage( HWND window, UINT message, WPARAM wParam, LPARAM lParam, void* )
	{
		return App::ImGuiLayer::HandleMessage( window, message, wParam, lParam );
	}

	std::filesystem::path ChooseImageFile( HWND window )
	{
		std::array<wchar_t, MAX_PATH> filename = {};
		OPENFILENAMEW dialog{};
		dialog.lStructSize = sizeof( dialog );
		dialog.hwndOwner = window;
		dialog.lpstrFilter = L"Images (PNG, JPG, BMP, TIFF)\0*.png;*.jpg;*.jpeg;*.bmp;*.tif;*.tiff\0\0";
		dialog.lpstrFile = filename.data();
		dialog.nMaxFile = uint32_t( filename.size() );
		dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

		return GetOpenFileNameW( &dialog ) ? std::filesystem::path( filename.data() ) : std::filesystem::path{};
	}

	bool DrawControls( Controls& controls, const SmolGaussian& blur, bool hasPhotograph )
	{
		ImGui::SetNextWindowPos( ImVec2( 0, 0 ) );
		ImGui::SetNextWindowSize( ImVec2( ourSidebarWidth, ImGui::GetIO().DisplaySize.y ) );
		ImGui::Begin( "Controls", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings );
		ImGui::TextColored( ImVec4( 0.25f, 0.82f, 0.92f, 1 ), "SMOL GAUSSIAN" );
		ImGui::TextWrapped( "Large, smoothly animated blur. Independent horizontal and vertical radii." );
		ImGui::Separator();

		ImGui::Checkbox( "Link X and Y", &controls.linkAxes );
		bool radiusChanged = ImGui::SliderFloat( "Radius X", &controls.radiusX, 0, 1024, "%.1f px", ImGuiSliderFlags_Logarithmic );

		ImGui::BeginDisabled( controls.linkAxes );
		radiusChanged |= ImGui::SliderFloat( "Radius Y", &controls.radiusY, 0, 1024, "%.1f px", ImGuiSliderFlags_Logarithmic );
		ImGui::EndDisabled();

		if( radiusChanged )
		{
			controls.animateRadius = false;
		}

		if( ImGui::Button( "Sharp" ) )
		{
			controls.radiusX = 0;
			controls.radiusY = 0;
			controls.animateRadius = false;
		}

		ImGui::SameLine();

		if( ImGui::Button( "Large" ) )
		{
			controls.radiusX = 192;
			controls.radiusY = 192;
			controls.animateRadius = false;
		}

		ImGui::SameLine();

		if( ImGui::Button( "Anamorphic" ) )
		{
			controls.radiusX = 256;
			controls.radiusY = 4;
			controls.linkAxes = false;
			controls.animateRadius = false;
		}

		ImGui::SeparatorText( "Animation" );
		ImGui::Checkbox( "Animate radius", &controls.animateRadius );
		ImGui::SliderFloat( "Maximum", &controls.animationMaximum, 1, 1024, "%.0f px" );
		ImGui::SliderFloat( "Speed", &controls.animationSpeed, 0.1f, 2.0f, "%.2f" );
		ImGui::Checkbox( "Rotate image", &controls.rotateImage );
		ImGui::SliderFloat( "Angle", &controls.rotation, -180, 180, "%.0f deg" );

		ImGui::SeparatorText( "Input image" );
		const char* patterns[] = { "HDR shapes", "Fine detail", "Clamped edges", "Loaded image" };

		ImGui::Combo( "Source", &controls.pattern, patterns, hasPhotograph ? 4 : 3 );
		const bool loadImage = ImGui::Button( "Load image..." );

		ImGui::SliderFloat( "Highlights", &controls.highlightIntensity, 1, 500, "%.0f", ImGuiSliderFlags_Logarithmic );
		ImGui::SliderFloat( "Exposure", &controls.exposure, -6, 3, "%.1f EV" );

		ImGui::SeparatorText( "Comparison" );
		ImGui::Checkbox( "Show original on the left", &controls.compare );
		ImGui::SliderFloat( "Split", &controls.comparison, 0, 1, "%.2f" );
		ImGui::TextWrapped( "Drag across the preview to move the comparison line." );

		ImGui::SeparatorText( "Working image" );
		ImGui::Text( "Canvas: %u x %u", ourImageWidth, ourImageHeight );
		ImGui::Text( "Blur grid: %u x %u", blur.workingWidth, blur.workingHeight );
		ImGui::Text( "Reduction passes: %u", blur.downsamplePasses );
		ImGui::Text( "Gaussian passes: %u", blur.gaussianPasses );
		ImGui::Text( "Frame: %.2f ms", 1000.0f / std::max( ImGui::GetIO().Framerate, 1.0f ) );
		ImGui::End();

		return loadImage;
	}

	void DrawPreview( Controls& controls, TextureHandle original, TextureHandle blurred )
	{
		ImGui::SetNextWindowPos( ImVec2( ourSidebarWidth, 0 ) );
		ImGui::SetNextWindowSize( ImVec2( std::max( 1.0f, ImGui::GetIO().DisplaySize.x - ourSidebarWidth ), ImGui::GetIO().DisplaySize.y ) );
		ImGui::Begin( "Preview", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings );
		ImGui::TextUnformatted( "Fast blur with animated radius" );
		ImGui::TextDisabled( "Downsample  >  Gaussian X  >  Gaussian Y  >  Reconstruct" );

		const ImVec2 available = ImGui::GetContentRegionAvail();
		const float scale = std::min( available.x / float( ourImageWidth ), std::max( 1.0f, available.y - 24 ) / float( ourImageHeight ) );

		if( scale > 0 )
		{
			const ImVec2 size( float( ourImageWidth ) * scale, float( ourImageHeight ) * scale );
			const ImVec2 cursor = ImGui::GetCursorScreenPos();
			const ImVec2 minimum( cursor.x + ( available.x - size.x ) * 0.5f, cursor.y + ( available.y - size.y ) * 0.5f );
			const ImVec2 maximum( minimum.x + size.x, minimum.y + size.y );

			ImGui::SetCursorScreenPos( minimum );
			ImGui::InvisibleButton( "Image comparison", size );

			if( controls.compare && ImGui::IsItemActive() )
			{
				controls.comparison = std::clamp( ( ImGui::GetIO().MousePos.x - minimum.x ) / size.x, 0.0f, 1.0f );
			}

			ImDrawList* draw = ImGui::GetWindowDrawList();

			draw->AddImage( ImGui_ImplLdx12_Texture( blurred ), minimum, maximum );

			if( controls.compare )
			{
				const float split = minimum.x + size.x * controls.comparison;

				draw->PushClipRect( minimum, ImVec2( split, maximum.y ), true );
				draw->AddImage( ImGui_ImplLdx12_Texture( original ), minimum, maximum );
				draw->PopClipRect();
				draw->AddLine( ImVec2( split, minimum.y ), ImVec2( split, maximum.y ), IM_COL32( 255, 255, 255, 220 ), 2.0f );
				draw->AddText( ImVec2( minimum.x + 12, minimum.y + 12 ), IM_COL32_WHITE, "ORIGINAL" );
			}

			draw->AddText( ImVec2( maximum.x - 130, minimum.y + 12 ), IM_COL32_WHITE, "SMOL GAUSSIAN" );
		}

		ImGui::End();
	}
}

int WINAPI wWinMain( HINSTANCE instance, HINSTANCE, PWSTR, int showCommand )
{
	try
	{
		// Window and device.
		utils::AppLdxDesc appDesc{};
		appDesc.instance = instance;
		appDesc.showCommand = showCommand;
		appDesc.className = L"Ldx12AnimatedBlurWindow";
		appDesc.title = L"Ldx12 - Animated Blur / Smol Gaussian";
		appDesc.width = 1440;
		appDesc.height = 860;
		appDesc.messageHandler = HandleImGuiMessage;

		utils::AppLdx app( appDesc );
		ContextDesc context{};
		context.swapchainBufferCount = ourFramesInFlight;
		SwapchainDesc swapchain{};
		swapchain.window = MakeWin32WindowHandle( app.GetWindow() );
		swapchain.width = appDesc.width;
		swapchain.height = appDesc.height;
		swapchain.vsync = true;

		DeviceManager& manager = DeviceManager::Initialize( context, swapchain );
		RenderDevice& device = *manager.GetRenderDevice();

		app.SetDeviceManager( manager );
		HLSLLoader::SetRootDirectory( std::filesystem::path( __FILE__ ).parent_path() );

		// Resources. The canvas deliberately has odd dimensions to exercise area-preserving reductions.
		SmolGaussian blur = CreateSmolGaussian( device, ourImageWidth, ourImageHeight );
		TextureDesc imageDesc{};
		imageDesc.width = ourImageWidth;
		imageDesc.height = ourImageHeight;
		imageDesc.format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		imageDesc.usage = TextureUsage::Sampled | TextureUsage::UnorderedAccess;
		imageDesc.debugName = "Linear HDR source";

		const TextureHandle source = device.CreateTexture( imageDesc );

		imageDesc.format = DXGI_FORMAT_R8G8B8A8_UNORM;
		imageDesc.debugName = "Original display image";

		const TextureHandle originalDisplay = device.CreateTexture( imageDesc );

		imageDesc.debugName = "Blurred display image";

		const TextureHandle blurredDisplay = device.CreateTexture( imageDesc );
		TextureHandle photograph{};
		ComputePipelineDesc pipelineDesc{};
		pipelineDesc.computeShader = HLSLLoader::LoadStage( "shaders/Scene.hlsl", "cs_6_6", "GenerateSource" );

		ComputePipelineState generateSource = device.CreateComputePipeline( pipelineDesc );

		pipelineDesc.computeShader.entryPoint = "PrepareDisplay";

		ComputePipelineState prepareDisplay = device.CreateComputePipeline( pipelineDesc );
		Controls controls{};
		float animationTime = 0;
		std::array<SubmitHandle, ourFramesInFlight> submissions = {};
		uint32_t frameIndex = 0;

		{
			App::ImGuiLayer ui( app.GetWindow(), device, context.swapchainFormat, DXGI_FORMAT_UNKNOWN, ourFramesInFlight );
			ImGui::GetIO().IniFilename = nullptr;
			ImGui::GetStyle().WindowPadding = ImVec2( 16, 16 );
			ImGui::GetStyle().ItemSpacing = ImVec2( 8, 9 );
			ImGui::GetStyle().Colors[ ImGuiCol_CheckMark ] = ImVec4( 0.25f, 0.82f, 0.92f, 1 );
			ImGui::GetStyle().Colors[ ImGuiCol_SliderGrab ] = ImVec4( 0.25f, 0.82f, 0.92f, 1 );

			while( app.PumpMessages() )
			{
				if( app.IsWindowMinimized() )
				{
					WaitMessage();
					continue;
				}

				device.Wait( submissions[ frameIndex ] );

				// Input and UI.
				ui.NewFrame();
				const bool loadImage = DrawControls( controls, blur, photograph.Valid() );

				if( loadImage )
				{
					const std::filesystem::path filename = ChooseImageFile( app.GetWindow() );

					if( !filename.empty() )
					{
						const utils::ImageRgba8 image = utils::LoadImageRgba8( filename );
						TextureDesc photographDesc{};
						photographDesc.debugName = filename.filename().string();
						photographDesc.width = image.width;
						photographDesc.height = image.height;
						photographDesc.format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
						photographDesc.data = image.pixels.data();
						photographDesc.rowPitch = image.width * 4u;
						photographDesc.slicePitch = image.width * image.height * 4u;

						device.WaitIdle();
						device.Destroy( photograph );
						photograph = device.CreateTexture( photographDesc );
						controls.pattern = 3;
					}
				}

				// Animation. Editing a radius slider pauses its animation.
				animationTime += ImGui::GetIO().DeltaTime;

				if( controls.animateRadius )
				{
					controls.radiusX = controls.animationMaximum * ( 0.5f + 0.5f * std::sin( animationTime * controls.animationSpeed ) );
					controls.radiusY = controls.animationMaximum * ( 0.5f + 0.5f * std::cos( animationTime * controls.animationSpeed ) );
				}

				if( controls.linkAxes )
				{
					controls.radiusY = controls.radiusX;
				}

				if( controls.rotateImage )
				{
					controls.rotation = std::remainder( controls.rotation + ImGui::GetIO().DeltaTime * 15.0f, 360.0f );
				}

				DrawPreview( controls, originalDisplay, blurredDisplay );

				// Generate the source image, then run the three blur stages.
				CommandBuffer& commands = device.AcquireCommandBuffer();
				SceneConstants constants{};
				constants.sourceIndex = device.GetUnorderedAccessIndex( source );
				constants.photographIndex = photograph.Valid() ? device.GetBindlessIndex( photograph ) : 0;
				constants.pattern = uint32_t( controls.pattern );
				constants.rotation = controls.rotation * 3.14159265f / 180.0f;
				constants.highlightIntensity = controls.highlightIntensity;
				constants.exposure = controls.exposure;

				if( photograph.Valid() )
				{
					commands.CmdTransitionTexture( photograph, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE );
				}

				commands.CmdTransitionTexture( source, D3D12_RESOURCE_STATE_UNORDERED_ACCESS );
				commands.CmdBindComputePipeline( generateSource );
				device.SetConstantBuffer( commands, constants, 0 );
				commands.CmdDispatch( ( ourImageWidth + 7u ) / 8u, ( ourImageHeight + 7u ) / 8u );

				ApplySmolGaussian( device, commands, blur, source, controls.radiusX, controls.radiusY );

				// Tone-map both images equally after filtering, so the comparison stays in linear HDR.
				constants.sourceIndex = device.GetBindlessIndex( source );
				constants.blurredIndex = device.GetBindlessIndex( blur.result );
				constants.originalDisplayIndex = device.GetUnorderedAccessIndex( originalDisplay );
				constants.blurredDisplayIndex = device.GetUnorderedAccessIndex( blurredDisplay );

				commands.CmdTransitionTexture( source, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE );
				commands.CmdTransitionTexture( blur.result, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE );
				commands.CmdTransitionTexture( originalDisplay, D3D12_RESOURCE_STATE_UNORDERED_ACCESS );
				commands.CmdTransitionTexture( blurredDisplay, D3D12_RESOURCE_STATE_UNORDERED_ACCESS );
				commands.CmdBindComputePipeline( prepareDisplay );
				device.SetConstantBuffer( commands, constants, 0 );
				commands.CmdDispatch( ( ourImageWidth + 7u ) / 8u, ( ourImageHeight + 7u ) / 8u );
				commands.CmdTransitionTexture( originalDisplay, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE );
				commands.CmdTransitionTexture( blurredDisplay, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE );

				// Draw ImGui and present.
				const TextureHandle backbuffer = device.GetCurrentSwapchainTexture();
				RenderPass renderPass{};
				renderPass.color[ 0 ].loadOp = LoadOp::Clear;
				renderPass.color[ 0 ].clearColor = { 0.035f, 0.045f, 0.06f, 1 };
				Framebuffer framebuffer{};
				framebuffer.color[ 0 ].texture = backbuffer;

				commands.CmdBeginRendering( renderPass, framebuffer );
				ui.Render( commands );
				commands.CmdEndRendering();

				submissions[ frameIndex ] = device.Submit( commands, backbuffer );
				frameIndex = ( frameIndex + 1u ) % ourFramesInFlight;
			}

			device.WaitIdle();
		}

		// Cleanup while the device is still alive.
		device.Destroy( photograph );
		device.Destroy( source );
		device.Destroy( originalDisplay );
		device.Destroy( blurredDisplay );
		DestroySmolGaussian( device, blur );
		generateSource = {};
		prepareDisplay = {};
		DeviceManager::ShutdownSingleton();
		return 0;
	}
	catch( const std::exception& error )
	{
		DeviceManager::ShutdownSingleton();
		MessageBoxA( nullptr, error.what(), "Ldx12 Animated Blur", MB_ICONERROR | MB_OK );
		return 1;
	}
}
