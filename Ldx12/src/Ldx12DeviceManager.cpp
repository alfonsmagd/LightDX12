#include "Ldx12Internal.hpp"

#include "Ldx12BaseMips.hpp"
#include "Ldx12CommandBuffer.hpp"
#include "Ldx12ImmediateCommands.hpp"
#include "Ldx12StagingDevice.hpp"
#include "Ldx12Swapchain.hpp"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>

namespace ldx12
{
	namespace
	{
		std::mutex gDeviceManagerSingletonMutex;
		std::unique_ptr<DeviceManager> gDeviceManagerSingleton;
		uint32_t gDeviceManagerSingletonReferenceCount = 0;
		constexpr D3D_SHADER_MODEL ourRequiredShaderModel = D3D_SHADER_MODEL_6_6;

		DeviceProperties GetAdapterProperties( const DXGI_ADAPTER_DESC1& adapterDesc )
		{
			DeviceProperties properties;

			const int nameLength = WideCharToMultiByte( CP_UTF8,
				0,
				adapterDesc.Description,
				-1,
				properties.adapterName,
				static_cast<int>( sizeof( properties.adapterName ) ),
				nullptr,
				nullptr );

			if( nameLength == 0 )
			{
				strcpy_s( properties.adapterName, "Unknown adapter" );
			}

			properties.adapterLuid = adapterDesc.AdapterLuid;
			properties.dedicatedVideoMemoryBytes = static_cast<uint64_t>( adapterDesc.DedicatedVideoMemory );
			properties.dedicatedSystemMemoryBytes = static_cast<uint64_t>( adapterDesc.DedicatedSystemMemory );
			properties.sharedSystemMemoryBytes = static_cast<uint64_t>( adapterDesc.SharedSystemMemory );

			return properties;
		}

		constexpr const char* ourCapabilityUnavailableText = "unavailable";

		struct AdapterCandidate
		{
			ComPtr<IDXGIAdapter1> adapter;
			DXGI_ADAPTER_DESC1 desc = {};
			uint32_t index = 0;
			bool preferred = false;
		};

		CapabilityInfo MakeCapability( bool supported, const char* detail )
		{
			CapabilityInfo capability;
			capability.supported = supported;
			strcpy_s( capability.detail, detail );

			return capability;
		}

		CapabilityInfo MakeFeatureLevelCapability( D3D_FEATURE_LEVEL featureLevel, bool querySucceeded )
		{
			char detail[ 64 ] = {};

			if( querySucceeded )
			{
				sprintf_s( detail, "%u_%u", static_cast<uint32_t>( featureLevel ) >> 12, ( static_cast<uint32_t>( featureLevel ) >> 8 ) & 0xF );
			}
			else
			{
				strcpy_s( detail, ourCapabilityUnavailableText );
			}

			return MakeCapability( querySucceeded && featureLevel >= D3D_FEATURE_LEVEL_12_0, detail );
		}

		CapabilityInfo MakeShaderModelCapability( D3D_SHADER_MODEL shaderModel, bool querySucceeded )
		{
			char detail[ 64 ] = {};

			if( querySucceeded )
			{
				sprintf_s( detail, "%u.%u", static_cast<uint32_t>( shaderModel ) >> 4, static_cast<uint32_t>( shaderModel ) & 0xF );
			}
			else
			{
				strcpy_s( detail, ourCapabilityUnavailableText );
			}

			return MakeCapability( querySucceeded && shaderModel >= ourRequiredShaderModel, detail );
		}

		CapabilityInfo MakeResourceBindingTierCapability( D3D12_RESOURCE_BINDING_TIER tier, bool querySucceeded )
		{
			char detail[ 64 ] = {};

			if( querySucceeded )
			{
				sprintf_s( detail, "Tier %u", static_cast<uint32_t>( tier ) );
			}
			else
			{
				strcpy_s( detail, ourCapabilityUnavailableText );
			}

			return MakeCapability( querySucceeded && tier >= D3D12_RESOURCE_BINDING_TIER_3, detail );
		}

		CapabilityInfo MakeRenderPassesCapability( D3D12_RENDER_PASS_TIER tier, bool querySucceeded )
		{
			char detail[ 64 ] = {};

			if( querySucceeded )
			{
				sprintf_s( detail, "Tier %u", static_cast<uint32_t>( tier ) );
			}
			else
			{
				strcpy_s( detail, ourCapabilityUnavailableText );
			}

			return MakeCapability( querySucceeded && tier >= D3D12_RENDER_PASS_TIER_1, detail );
		}

		HRESULT CollectAdapterCandidates( IDXGIFactory6* factory, const ContextDesc& desc, std::deque<AdapterCandidate>& candidates, bool includeSoftware = false )
		{
			const bool hasPreferredIndex = desc.adapterIndex != UINT32_MAX;
			const bool hasPreferredVendor = desc.preferredAdapterVendor != LDX12_GPU_VENDOR_DEFAULT;
			const bool useHighPerformanceOrder = desc.preferHighPerformanceAdapter && !hasPreferredIndex && !hasPreferredVendor;
			const DXGI_GPU_PREFERENCE gpuPreference = useHighPerformanceOrder ? DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE : DXGI_GPU_PREFERENCE_UNSPECIFIED;

			for( UINT adapterIndex = 0;; ++adapterIndex )
			{
				AdapterCandidate candidate;
				const HRESULT result = factory->EnumAdapterByGpuPreference( adapterIndex, gpuPreference, IID_PPV_ARGS( candidate.adapter.GetAddressOf() ) );

				if( result == DXGI_ERROR_NOT_FOUND )
				{
					return S_OK;
				}

				if( FAILED( result ) )
				{
					return result;
				}

				const HRESULT descResult = candidate.adapter->GetDesc1( &candidate.desc );
				if( FAILED( descResult ) )
				{
					return descResult;
				}

				const bool isHardwareAdapter = ( candidate.desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE ) == 0;
				if( !isHardwareAdapter && !includeSoftware )
				{
					continue;
				}

				const bool matchesIndex = adapterIndex == desc.adapterIndex;
				const bool matchesVendor = hasPreferredVendor && candidate.desc.VendorId == desc.preferredAdapterVendor;

				candidate.index = adapterIndex;
				candidate.preferred = hasPreferredIndex ? matchesIndex : matchesVendor;
				candidates.push_back( std::move( candidate ) );
			}
		}

		// Queries every capability Ldx12 relies on. It only needs a device, so it
		// serves both initialization and the standalone InitialTestReport() probe.
		InitialTestResult EvaluateAdapterCapabilities( ID3D12Device* device, const DXGI_ADAPTER_DESC1& adapterDesc )
		{
			InitialTestResult result;
			result.device = GetAdapterProperties( adapterDesc );

			D3D_FEATURE_LEVEL requestedFeatureLevels[] = { D3D_FEATURE_LEVEL_12_2, D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0 };
			const UINT requestedFeatureLevelCount = static_cast<UINT>( sizeof( requestedFeatureLevels ) / sizeof( requestedFeatureLevels[ 0 ] ) );

			D3D12_FEATURE_DATA_FEATURE_LEVELS featureLevels{};
			featureLevels.NumFeatureLevels = requestedFeatureLevelCount;
			featureLevels.pFeatureLevelsRequested = requestedFeatureLevels;
			featureLevels.MaxSupportedFeatureLevel = D3D_FEATURE_LEVEL_11_0;

			const HRESULT featureLevelResult =
				device->CheckFeatureSupport( D3D12_FEATURE_FEATURE_LEVELS, &featureLevels, sizeof( featureLevels ) );
			result.featureLevel12 = MakeFeatureLevelCapability( featureLevels.MaxSupportedFeatureLevel, SUCCEEDED( featureLevelResult ) );

			D3D12_FEATURE_DATA_SHADER_MODEL shaderModel{};
			shaderModel.HighestShaderModel = ourRequiredShaderModel;

			const HRESULT shaderModelResult = device->CheckFeatureSupport( D3D12_FEATURE_SHADER_MODEL, &shaderModel, sizeof( shaderModel ) );
			const bool shaderModelQuerySucceeded = SUCCEEDED( shaderModelResult );
			result.shaderModel66 = MakeShaderModelCapability( shaderModel.HighestShaderModel, shaderModelQuerySucceeded );

			if( shaderModelQuerySucceeded )
			{
				result.device.shaderModel = shaderModel.HighestShaderModel;
			}

			D3D12_FEATURE_DATA_D3D12_OPTIONS options{};
			const HRESULT optionsResult = device->CheckFeatureSupport( D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof( options ) );
			result.resourceBindingTier3 = MakeResourceBindingTierCapability( options.ResourceBindingTier, SUCCEEDED( optionsResult ) );

			D3D12_FEATURE_DATA_D3D12_OPTIONS5 options5{};
			const HRESULT options5Result = device->CheckFeatureSupport( D3D12_FEATURE_D3D12_OPTIONS5, &options5, sizeof( options5 ) );
			result.renderPasses = MakeRenderPassesCapability( options5.RenderPassesTier, SUCCEEDED( options5Result ) );

			// Render pass support is informational; Tier 0 uses the fallback path.
			result.compatible = IsCompatible( result );

			return result;
		}

		void AppendMissingCapability( std::string& missing, const char* label, const CapabilityInfo& capability )
		{
			if( capability.supported )
			{
				return;
			}

			if( !missing.empty() )
			{
				missing += ", ";
			}

			missing += label;
			missing += " (";
			missing += capability.detail;
			missing += ')';
		}

		std::string BuildMissingCapabilitiesText( const InitialTestResult& result )
		{
			std::string missing;

			AppendMissingCapability( missing, "Feature level 12_0", result.featureLevel12 );
			AppendMissingCapability( missing, "Shader Model 6.6", result.shaderModel66 );
			AppendMissingCapability( missing, "Resource Binding Tier 3", result.resourceBindingTier3 );

			return missing;
		}

		void SetReportMessage( InitialTestResult& result )
		{
			if( result.compatible )
			{
				strcpy_s( result.message, "Compatible. Bindless rendering is available." );
				return;
			}

			std::string message = "Not compatible. Bindless rendering requires Shader Model 6.6 and Resource Binding Tier 3.";
			const std::string missing = BuildMissingCapabilitiesText( result );

			if( !missing.empty() )
			{
				message += " Missing: ";
				message += missing;
				message += '.';
			}

			strcpy_s( result.message, message.c_str() );
		}

		void AppendReportLine( std::string& report, const char* label, const CapabilityInfo& capability )
		{
			report += "  ";
			report += label;
			report += ": ";
			report += capability.supported ? "supported" : "NOT supported";
			report += " (";
			report += capability.detail;
			report += ")\n";
		}

		std::string BuildInitialTestReportText( const InitialTestResult& result )
		{
			std::string report = "Ldx12 initial test report\n";

			if( result.device.adapterName[ 0 ] == '\0' )
			{
				report += "  Adapter: none\n";
				report += "  ";
				report += result.message;
				report += '\n';

				return report;
			}

			char memoryText[ 64 ] = {};
			sprintf_s( memoryText, "%llu", static_cast<unsigned long long>( result.device.dedicatedVideoMemoryBytes / ( 1024ull * 1024ull ) ) );

			report += "  Adapter: ";
			report += result.device.adapterName;
			report += '\n';
			report += "  Dedicated video memory: ";
			report += memoryText;
			report += " MiB\n";

			AppendReportLine( report, "Feature level 12_0", result.featureLevel12 );
			AppendReportLine( report, "Shader Model 6.6", result.shaderModel66 );
			AppendReportLine( report, "Resource Binding Tier 3", result.resourceBindingTier3 );
			AppendReportLine( report, "Native render passes (Tier 1+)", result.renderPasses );

			if( result.compatible )
			{
				report += result.renderPasses.supported ? "  Render pass path: native\n" : "  Render pass path: fallback\n";
			}

			report += "  ";
			report += result.message;
			report += '\n';

			return report;
		}

		// Standalone probe: creates a temporary DXGI factory and device, so it does
		// not require DeviceManager or any engine initialization.
		InitialTestResult ProbeAdapters( const ContextDesc& desc )
		{
			InitialTestResult result;

			ComPtr<IDXGIFactory6> factory;
			const HRESULT factoryResult = CreateDXGIFactory2( 0, IID_PPV_ARGS( factory.GetAddressOf() ) );

			if( FAILED( factoryResult ) )
			{
				strcpy_s( result.message, "Could not create a DXGI factory." );
				return result;
			}

			std::deque<AdapterCandidate> candidates;
			const HRESULT enumerationResult = CollectAdapterCandidates( factory.Get(), desc, candidates );

			if( FAILED( enumerationResult ) )
			{
				strcpy_s( result.message, "Could not enumerate DXGI adapters." );
				return result;
			}

			if( candidates.empty() )
			{
				strcpy_s( result.message, "No hardware DXGI adapter was found." );
				return result;
			}

			InitialTestResult firstEvaluation;
			bool hasEvaluation = false;

			// Preferred adapters first, then the rest, mirroring DeviceManager::InitializeDevice().
			for( int pass = 0; pass < 2; ++pass )
			{
				const bool preferredPass = pass == 0;

				for( const AdapterCandidate& candidate : candidates )
				{
					if( candidate.preferred != preferredPass )
					{
						continue;
					}

					ComPtr<ID3D12Device> device;
					const HRESULT deviceResult = D3D12CreateDevice( candidate.adapter.Get(), desc.minimumFeatureLevel, IID_PPV_ARGS( device.GetAddressOf() ) );

					if( FAILED( deviceResult ) )
					{
						continue;
					}

					const InitialTestResult evaluation = EvaluateAdapterCapabilities( device.Get(), candidate.desc );
					if( evaluation.compatible )
					{
						InitialTestResult compatibleResult = evaluation;
						SetReportMessage( compatibleResult );
						return compatibleResult;
					}

					if( !hasEvaluation )
					{
						firstEvaluation = evaluation;
						hasEvaluation = true;
					}
				}
			}

			if( hasEvaluation )
			{
				SetReportMessage( firstEvaluation );
				return firstEvaluation;
			}

			// No device could be created at all: report the first adapter so the
			// caller still sees which one was probed and why it failed.
			result.device = GetAdapterProperties( candidates.front().desc );
			result.featureLevel12 = MakeCapability( false, "device creation failed" );
			result.shaderModel66 = MakeCapability( false, ourCapabilityUnavailableText );
			result.resourceBindingTier3 = MakeCapability( false, ourCapabilityUnavailableText );
			result.renderPasses = MakeCapability( false, ourCapabilityUnavailableText );
			SetReportMessage( result );

			return result;
		}

		bool ContextDescsAreCompatible( const ContextDesc& existingDesc, const ContextDesc& requestedDesc ) noexcept
		{
			return existingDesc.enableDebugLayer == requestedDesc.enableDebugLayer &&
				   existingDesc.preferHighPerformanceAdapter == requestedDesc.preferHighPerformanceAdapter &&
				   existingDesc.preferredAdapterVendor == requestedDesc.preferredAdapterVendor && existingDesc.adapterIndex == requestedDesc.adapterIndex &&
				   existingDesc.allowTearing == requestedDesc.allowTearing &&
				   existingDesc.pixSettings.enableGpuCapture == requestedDesc.pixSettings.enableGpuCapture &&
				   existingDesc.pixSettings.showGpuCaptureHud == requestedDesc.pixSettings.showGpuCaptureHud &&
				   existingDesc.bindlessCapacity == requestedDesc.bindlessCapacity && existingDesc.rtvCapacity == requestedDesc.rtvCapacity &&
				   existingDesc.dsvCapacity == requestedDesc.dsvCapacity && existingDesc.swapchainBufferCount == requestedDesc.swapchainBufferCount &&
				   existingDesc.swapchainFormat == requestedDesc.swapchainFormat && existingDesc.minimumFeatureLevel == requestedDesc.minimumFeatureLevel;
		}

		void ReleaseDeviceManagerSingleton() noexcept
		{
			std::unique_ptr<DeviceManager> singletonToDestroy;
			{
				std::lock_guard lock( gDeviceManagerSingletonMutex );
				if( gDeviceManagerSingletonReferenceCount == 0 )
				{
					return;
				}

				--gDeviceManagerSingletonReferenceCount;
				if( gDeviceManagerSingletonReferenceCount == 0 )
				{
					singletonToDestroy = std::move( gDeviceManagerSingleton );
				}
			}

			singletonToDestroy.reset();
		}

		std::array<uint32_t, 4> ParseVersionComponents( const std::wstring& versionText )
		{
			std::array<uint32_t, 4> components = {};
			uint32_t componentIndex = 0;
			size_t start = 0;
			while( start < versionText.size() && componentIndex < components.size() )
			{
				const size_t end = versionText.find( L'.', start );
				const std::wstring token = versionText.substr( start, end == std::wstring::npos ? std::wstring::npos : end - start );
				components[ componentIndex++ ] = token.empty() ? 0u : static_cast<uint32_t>( std::wcstoul( token.c_str(), nullptr, 10 ) );

				if( end == std::wstring::npos )
				{
					break;
				}

				start = end + 1;
			}

			return components;
		}

		bool IsVersionGreater( const std::array<uint32_t, 4>& left, const std::array<uint32_t, 4>& right )
		{
			for( size_t index = 0; index < left.size(); ++index )
			{
				const uint32_t leftValue = left[ index ];
				const uint32_t rightValue = right[ index ];
				if( leftValue != rightValue )
				{
					return leftValue > rightValue;
				}
			}

			return false;
		}

		bool TryLoadPixGpuCapturerInternal()
		{
			static bool ourAttemptedLoad = false;
			if( ourAttemptedLoad )
			{
				return ::GetModuleHandleW( L"WinPixGpuCapturer.dll" ) != nullptr;
			}

			ourAttemptedLoad = true;
			if( ::GetModuleHandleW( L"WinPixGpuCapturer.dll" ) != nullptr )
			{
				return true;
			}

			// First allow a local copy next to the executable or on PATH.
			if( ::LoadLibraryW( L"WinPixGpuCapturer.dll" ) != nullptr )
			{
				return true;
			}

			wchar_t* programFilesValue = nullptr;
			size_t programFilesLength = 0;
			if( _wdupenv_s( &programFilesValue, &programFilesLength, L"ProgramFiles" ) != 0 || programFilesValue == nullptr || programFilesValue[ 0 ] == L'\0' )
			{
				free( programFilesValue );
				return false;
			}

			const std::filesystem::path pixInstallRoot = std::filesystem::path( programFilesValue ) / "Microsoft PIX";
			free( programFilesValue );
			if( !std::filesystem::exists( pixInstallRoot ) )
			{
				return false;
			}

			std::filesystem::path latestCapturerPath;
			std::array<uint32_t, 4> latestVersion = {};

			for( const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator( pixInstallRoot ) )
			{
				if( !entry.is_directory() )
				{
					continue;
				}

				const std::filesystem::path candidateDll = entry.path() / "WinPixGpuCapturer.dll";
				if( !std::filesystem::exists( candidateDll ) )
				{
					continue;
				}

				const std::array<uint32_t, 4> candidateVersion = ParseVersionComponents( entry.path().filename().wstring() );
				if( latestCapturerPath.empty() || IsVersionGreater( candidateVersion, latestVersion ) )
				{
					latestCapturerPath = candidateDll;
					latestVersion = candidateVersion;
				}
			}

			if( !latestCapturerPath.empty() )
			{
				if( ::LoadLibraryW( latestCapturerPath.c_str() ) != nullptr )
				{
					return true;
				}
			}

			return false;
		}

		bool TrySetPixGpuCaptureHudVisibility( bool visible ) noexcept
		{
			HMODULE capturerModule = ::GetModuleHandleW( L"WinPixGpuCapturer.dll" );
			if( capturerModule == nullptr )
			{
				return false;
			}

			using SetHudOptionsFn = HRESULT( WINAPI* )( uint32_t );
			SetHudOptionsFn setHudOptions = reinterpret_cast<SetHudOptionsFn>( ::GetProcAddress( capturerModule, "SetHUDOptions" ) );
			if( setHudOptions == nullptr )
			{
				return false;
			}

			constexpr uint32_t kShowOnAllWindows = 0x1;
			constexpr uint32_t kShowOnNoWindows = 0x4;
			return SUCCEEDED( setHudOptions( visible ? kShowOnAllWindows : kShowOnNoWindows ) );
		}
	}

	SwapchainResource::SwapchainResource() = default;
	SwapchainResource::~SwapchainResource() = default;
	SwapchainResource::SwapchainResource( SwapchainResource&& other ) noexcept = default;
	SwapchainResource& SwapchainResource::operator=( SwapchainResource&& other ) noexcept = default;

	DeviceManager::QueueContext::QueueContext() = default;
	DeviceManager::QueueContext::~QueueContext() = default;

	bool TryLoadPixGpuCapturer() noexcept
	{
		return TryLoadPixGpuCapturerInternal();
	}

	bool IsPixGpuCapturerLoaded() noexcept
	{
		return ::GetModuleHandleW( L"WinPixGpuCapturer.dll" ) != nullptr;
	}

	bool IsCompatible( const InitialTestResult& result ) noexcept
	{
		return result.featureLevel12.supported && result.shaderModel66.supported && result.resourceBindingTier3.supported;
	}

	bool InitialTestReport( std::string& report, const ContextDesc& desc )
	{
		const InitialTestResult result = ProbeAdapters( desc );
		report = BuildInitialTestReportText( result );

		return result.compatible;
	}

	InitialTestResult InitialTestReport( const ContextDesc& desc )
	{
		const InitialTestResult result = ProbeAdapters( desc );
		const std::string report = BuildInitialTestReportText( result );

		OutputDebugStringA( report.c_str() );
		std::fputs( report.c_str(), stdout );
		std::fflush( stdout );

		return result;
	}

	bool AdapterCompatibilityReport( std::string& report, D3D_FEATURE_LEVEL minimumFeatureLevel )
	{
		report = "Ldx12 adapter compatibility\n";

		ComPtr<IDXGIFactory6> factory;
		if( FAILED( CreateDXGIFactory2( 0, IID_PPV_ARGS( factory.GetAddressOf() ) ) ) )
		{
			report += "Could not create a DXGI factory.\n";
			return false;
		}

		ContextDesc desc{};
		desc.preferHighPerformanceAdapter = false;
		desc.preferredAdapterVendor = LDX12_GPU_VENDOR_DEFAULT;
		desc.adapterIndex = UINT32_MAX;

		std::deque<AdapterCandidate> candidates;
		if( FAILED( CollectAdapterCandidates( factory.Get(), desc, candidates, true ) ) )
		{
			report += "Could not enumerate DXGI adapters.\n";
			return false;
		}

		std::string compatibleIndices;
		std::string incompatibleIndices;
		std::string excludedIndices;

		for( const AdapterCandidate& candidate : candidates )
		{
			const DeviceProperties properties = GetAdapterProperties( candidate.desc );
			const std::string index = std::to_string( candidate.index );

			char adapterLine[ 640 ] = {};
			sprintf_s( adapterLine, "\n[%s] %s (LUID %08lX:%08lX, %llu MiB dedicated VRAM)\n",
				index.c_str(), properties.adapterName,
				static_cast<unsigned long>( properties.adapterLuid.HighPart ), static_cast<unsigned long>( properties.adapterLuid.LowPart ),
				static_cast<unsigned long long>( properties.dedicatedVideoMemoryBytes / ( 1024ull * 1024ull ) ) );
			report += adapterLine;

			std::string* indices = &excludedIndices;
			if( ( candidate.desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE ) != 0 )
			{
				report += "  Excluded: software adapter.\n";
			}
			else
			{
				ComPtr<ID3D12Device> device;
				if( FAILED( D3D12CreateDevice( candidate.adapter.Get(), minimumFeatureLevel, IID_PPV_ARGS( device.GetAddressOf() ) ) ) )
				{
					report += "  Not compatible: D3D12 device creation failed at the requested feature level.\n";
					indices = &incompatibleIndices;
				}
				else
				{
					InitialTestResult result = EvaluateAdapterCapabilities( device.Get(), candidate.desc );
					SetReportMessage( result );

					AppendReportLine( report, "Feature level 12_0", result.featureLevel12 );
					AppendReportLine( report, "Shader Model 6.6", result.shaderModel66 );
					AppendReportLine( report, "Resource Binding Tier 3", result.resourceBindingTier3 );
					AppendReportLine( report, "Native render passes (optional)", result.renderPasses );
					report += "  ";
					report += result.message;
					report += '\n';
					indices = result.compatible ? &compatibleIndices : &incompatibleIndices;
				}
			}

			if( !indices->empty() )
			{
				*indices += ", ";
			}
			*indices += index;
		}

		report += "\nCompatible indices: " + ( compatibleIndices.empty() ? "none" : compatibleIndices ) + '\n';
		report += "Incompatible indices: " + ( incompatibleIndices.empty() ? "none" : incompatibleIndices ) + '\n';
		report += "Excluded indices: " + ( excludedIndices.empty() ? "none" : excludedIndices ) + '\n';

		return !compatibleIndices.empty();
	}

	void DeviceManager::Initialize()
	{
		if( desc_.pixSettings.enableGpuCapture )
		{
			// PIX GPU capture attach only works if the capturer DLL is loaded before any D3D12 device creation.
			if( TryLoadPixGpuCapturer() )
			{
				TrySetPixGpuCaptureHudVisibility( desc_.pixSettings.showGpuCaptureHud );
			}
		}

		InitializeFactory();
		InitializeDevice();

		InitializeCommandQueues();
		InitializeDescriptorHeaps();
		InitializeRootSignature();
		InitializeCommandSignature();
		InitializeConstantBufferRings();

		baseMips_ = std::make_unique<BaseMips>( *this );
		stagingDevice_ = std::make_unique<StagingDevice>( *this );
	}

	void DeviceManager::InitializeFactory()
	{
		UINT flags = 0;
#if defined( _DEBUG )
		if( desc_.enableDebugLayer )
		{
			ComPtr<ID3D12Debug> debugController;
			if( SUCCEEDED( D3D12GetDebugInterface( IID_PPV_ARGS( debugController.GetAddressOf() ) ) ) )
			{
				debugController->EnableDebugLayer();
				flags |= DXGI_CREATE_FACTORY_DEBUG;
			}
		}
#endif
		C_RESULT( CreateDXGIFactory2( flags, IID_PPV_ARGS( factory_.GetAddressOf() ) ), "Failed to create DXGI factory." );
	}

	void DeviceManager::InitializeDevice()
	{
		std::deque<AdapterCandidate> candidates;
		C_RESULT( CollectAdapterCandidates( factory_.Get(), desc_, candidates ), "Failed to enumerate DXGI adapters." );

		std::string firstRejection;

		// Try the requested index or vendor in DXGI order, then the remaining adapters.
		for( int pass = 0; pass < 2; ++pass )
		{
			const bool preferredPass = pass == 0;

			for( const AdapterCandidate& candidate : candidates )
			{
				if( candidate.preferred != preferredPass )
				{
					continue;
				}

				ComPtr<ID3D12Device> candidateDevice;
				const HRESULT result = D3D12CreateDevice( candidate.adapter.Get(), desc_.minimumFeatureLevel, IID_PPV_ARGS( candidateDevice.GetAddressOf() ) );

				if( FAILED( result ) )
				{
					if( firstRejection.empty() )
					{
						firstRejection = "Failed to create a D3D12 device on the adapter.";
					}

					continue;
				}

				InitialTestResult evaluation = EvaluateAdapterCapabilities( candidateDevice.Get(), candidate.desc );
				if( !evaluation.compatible )
				{
					if( firstRejection.empty() )
					{
						SetReportMessage( evaluation );
						firstRejection = evaluation.message;
					}

					continue;
				}

				adapter_ = candidate.adapter;
				device_ = std::move( candidateDevice );
				deviceProperties_ = evaluation.device;
				nativeRenderPassesSupported_ = evaluation.renderPasses.supported;
				return;
			}
		}

		if( firstRejection.empty() )
		{
			firstRejection = "Ldx12 found no compatible adapter. Shader Model 6.6 and Resource Binding Tier 3 are required.";
		}

		throw std::runtime_error( firstRejection );
	}

	void DeviceManager::InitializeCommandQueues()
	{
		InitializeQueueContext( graphicsQueue_, D3D12_COMMAND_LIST_TYPE_DIRECT );
	}

	void DeviceManager::InitializeQueueContext( QueueContext& context, D3D12_COMMAND_LIST_TYPE type )
	{
		D3D12_COMMAND_QUEUE_DESC queueDesc{};
		queueDesc.Type = type;
		C_RESULT( device_->CreateCommandQueue( &queueDesc, IID_PPV_ARGS( context.commandQueue_.GetAddressOf() ) ), "Failed to create command queue." );
		C_RESULT( device_->CreateFence( 0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS( context.queueIdleFence_.GetAddressOf() ) ),
			"Failed to create queue idle fence." );
		context.queueIdleEvent_ = CreateEvent( nullptr, FALSE, FALSE, nullptr );
		if( context.queueIdleEvent_ == nullptr )
		{
			throw std::runtime_error( "Failed to create queue idle event." );
		}

		context.immediateCommands_ = std::make_unique<ImmediateCommands>( device_.Get(), context.commandQueue_.Get(), ourMaxImmediateCommandBuffers );
	}

	DeviceManager::QueueContext& DeviceManager::GetGraphicsQueueContext() noexcept
	{
		return graphicsQueue_;
	}

	const DeviceManager::QueueContext& DeviceManager::GetGraphicsQueueContext() const noexcept
	{
		return graphicsQueue_;
	}

	void DeviceManager::InitializeDescriptorHeaps()
	{
		if( desc_.bindlessCapacity <= LDX12_BINDLESS_FIXED_SLOT_LAST )
		{
			throw std::runtime_error( "Bindless descriptor capacity must include Ldx12 fixed binding slots." );
		}
		if( desc_.bindlessCapacity > ourMaxBindlessDescriptors || desc_.rtvCapacity > ourMaxRtvDescriptors || desc_.dsvCapacity > ourMaxDsvDescriptors )
		{
			throw std::length_error( "Descriptor capacities exceed the fixed Ldx12 array limits." );
		}

		D3D12_DESCRIPTOR_HEAP_DESC bindlessDesc{};
		bindlessDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
		bindlessDesc.NumDescriptors = desc_.bindlessCapacity;
		bindlessDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
		C_RESULT( device_->CreateDescriptorHeap( &bindlessDesc, IID_PPV_ARGS( bindlessHeap_.GetAddressOf() ) ), "Failed to create bindless heap." );

		D3D12_DESCRIPTOR_HEAP_DESC samplerHeapDesc{};
		samplerHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
		samplerHeapDesc.NumDescriptors = ourMaxSamplers;
		samplerHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
		C_RESULT( device_->CreateDescriptorHeap( &samplerHeapDesc, IID_PPV_ARGS( samplerHeap_.GetAddressOf() ) ), "Failed to create sampler heap." );

		D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
		rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
		rtvDesc.NumDescriptors = desc_.rtvCapacity;
		C_RESULT( device_->CreateDescriptorHeap( &rtvDesc, IID_PPV_ARGS( rtvHeap_.GetAddressOf() ) ), "Failed to create RTV heap." );

		D3D12_DESCRIPTOR_HEAP_DESC dsvDesc{};
		dsvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
		dsvDesc.NumDescriptors = desc_.dsvCapacity;
		C_RESULT( device_->CreateDescriptorHeap( &dsvDesc, IID_PPV_ARGS( dsvHeap_.GetAddressOf() ) ), "Failed to create DSV heap." );

		bindlessDescriptorSize_ = device_->GetDescriptorHandleIncrementSize( D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV );
		samplerDescriptorSize_ = device_->GetDescriptorHandleIncrementSize( D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER );
		rtvDescriptorSize_ = device_->GetDescriptorHandleIncrementSize( D3D12_DESCRIPTOR_HEAP_TYPE_RTV );
		dsvDescriptorSize_ = device_->GetDescriptorHandleIncrementSize( D3D12_DESCRIPTOR_HEAP_TYPE_DSV );

		std::array<SamplerDesc, ourBuiltInSamplerCount> samplerDescs{};
		samplerDescs[ ToSamplerIndex( SamplerSlot::LinearWrap ) ].addressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
		samplerDescs[ ToSamplerIndex( SamplerSlot::LinearWrap ) ].addressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
		samplerDescs[ ToSamplerIndex( SamplerSlot::LinearWrap ) ].addressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
		samplerDescs[ ToSamplerIndex( SamplerSlot::PointClamp ) ].filter = D3D12_FILTER_MIN_MAG_MIP_POINT;

		SamplerDesc& shadowSampler = samplerDescs[ ToSamplerIndex( SamplerSlot::ShadowComparison ) ];
		shadowSampler.filter = D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
		shadowSampler.addressU = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
		shadowSampler.addressV = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
		shadowSampler.addressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
		shadowSampler.comparisonFunction = D3D12_COMPARISON_FUNC_LESS_EQUAL;
		shadowSampler.borderColor = { 1.0f, 1.0f, 1.0f, 1.0f };

		for( uint32_t index = 0; index < ourBuiltInSamplerCount; ++index )
		{
			WriteSamplerDescriptor( index, samplerDescs[ index ] );
		}

		freeSamplerCount_ = ourCustomSamplerCount;
		for( uint32_t index = ourMaxSamplers; index > ourBuiltInSamplerCount; --index )
		{
			freeSamplerDescriptors_[ ourMaxSamplers - index ] = index - 1u;
		}

		freeBindlessRangeCount_ = 0;
		const uint32_t dynamicDescriptorCount = desc_.bindlessCapacity - LDX12_BINDLESS_DYNAMIC_SLOT_FIRST;

		if( dynamicDescriptorCount > 0 )
		{
			freeBindlessRanges_[ freeBindlessRangeCount_++ ] = DescriptorRange{ .start_ = LDX12_BINDLESS_DYNAMIC_SLOT_FIRST, .count_ = dynamicDescriptorCount };
		}
		fixedBindlessDescriptorUsed_.fill( 0u );

		freeRtvDescriptorCount_ = desc_.rtvCapacity;
		for( uint32_t index = desc_.rtvCapacity; index > 0; --index )
		{
			freeRtvDescriptors_[ desc_.rtvCapacity - index ] = index - 1u;
		}

		freeDsvDescriptorCount_ = desc_.dsvCapacity;
		for( uint32_t index = desc_.dsvCapacity; index > 0; --index )
		{
			freeDsvDescriptors_[ desc_.dsvCapacity - index ] = index - 1u;
		}
	}

	void DeviceManager::InitializeRootSignature()
	{
		D3D12_ROOT_PARAMETER1 parameters[ 3 ] = {};
		parameters[ 0 ].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
		parameters[ 0 ].Constants.Num32BitValues = ourMaxPushConstant32BitValues;
		parameters[ 0 ].Constants.ShaderRegister = 0;
		parameters[ 0 ].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

		parameters[ 1 ].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
		parameters[ 1 ].Constants.Num32BitValues = 1;
		parameters[ 1 ].Constants.ShaderRegister = 1;
		parameters[ 1 ].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

		// Pack the two ring-buffer byte offsets into the low and high 16 bits.
		parameters[ 2 ].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
		parameters[ 2 ].Constants.Num32BitValues = 1;
		parameters[ 2 ].Constants.ShaderRegister = 2;
		parameters[ 2 ].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

		D3D12_VERSIONED_ROOT_SIGNATURE_DESC rootDesc{};
		rootDesc.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
		rootDesc.Desc_1_1.NumParameters = static_cast<UINT>( std::size( parameters ) );
		rootDesc.Desc_1_1.pParameters = parameters;
		rootDesc.Desc_1_1.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT | D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED |
								  D3D12_ROOT_SIGNATURE_FLAG_SAMPLER_HEAP_DIRECTLY_INDEXED;

		ComPtr<ID3DBlob> serialized;
		ComPtr<ID3DBlob> errors;
		C_RESULT( D3D12SerializeVersionedRootSignature( &rootDesc, serialized.GetAddressOf(), errors.GetAddressOf() ), "Failed to serialize root signature." );
		C_RESULT( device_->CreateRootSignature( 0, serialized->GetBufferPointer(), serialized->GetBufferSize(), IID_PPV_ARGS( rootSignature_.GetAddressOf() ) ),
			"Failed to create root signature." );
	}

	void DeviceManager::InitializeCommandSignature()
	{
		D3D12_INDIRECT_ARGUMENT_DESC arguments[ 2 ] = {};
		arguments[ 0 ].Type = D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT;
		arguments[ 0 ].Constant.RootParameterIndex = 1;
		arguments[ 0 ].Constant.Num32BitValuesToSet = 1;
		arguments[ 1 ].Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;

		D3D12_COMMAND_SIGNATURE_DESC signatureDesc{};
		signatureDesc.ByteStride = sizeof( uint32_t ) + sizeof( D3D12_DRAW_INDEXED_ARGUMENTS );
		signatureDesc.NumArgumentDescs = 2;
		signatureDesc.pArgumentDescs = arguments;

		C_RESULT( device_->CreateCommandSignature( &signatureDesc, rootSignature_.Get(), IID_PPV_ARGS( commandSignature_.GetAddressOf() ) ),
			"Failed to create command signature." );
	}

	void DeviceManager::InitializeConstantBufferRings()
	{
		constexpr std::array<ConstantBufferSlot, 2> ringSlots = { ConstantBufferSlot::EngineRingBuffer0, ConstantBufferSlot::EngineRingBuffer1 };
		const CD3DX12_HEAP_PROPERTIES heapProperties( D3D12_HEAP_TYPE_UPLOAD );
		const D3D12_RESOURCE_DESC resourceDesc = BufferResource::CreateNativeDesc( LDX12_CONSTANT_BUFFER_RING_SIZE_BYTES );
		const D3D12_RANGE readRange{ 0, 0 };

		for( size_t ringIndex = 0; ringIndex < constantBufferRings_.size(); ++ringIndex )
		{
			ConstantBufferRing& ring = constantBufferRings_[ ringIndex ];

			ring.descriptorIndex_ = AllocateFixedBindlessDescriptor( ToSlotIndex( ringSlots[ ringIndex ] ) );

			if( ring.descriptorIndex_ == UINT32_MAX )
			{
				continue;
			}

			C_RESULT( device_->CreateCommittedResource( &heapProperties,
						  D3D12_HEAP_FLAG_NONE,
						  &resourceDesc,
						  D3D12_RESOURCE_STATE_GENERIC_READ,
						  nullptr,
						  IID_PPV_ARGS( ring.resource_.GetAddressOf() ) ),
				"Failed to create constant buffer ring." );
			detail::SetDebugName( ring.resource_.Get(), "Ldx12 EngineRingBuffer" + std::to_string( ringIndex ) );

			void* mapped = nullptr;

			C_RESULT( ring.resource_->Map( 0, &readRange, &mapped ), "Failed to map constant buffer ring." );
			ring.mappedPtr_ = static_cast<uint8_t*>( mapped );

			D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
			srvDesc.Format = DXGI_FORMAT_R32_TYPELESS;
			srvDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
			srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			srvDesc.Buffer.NumElements = static_cast<UINT>( LDX12_CONSTANT_BUFFER_RING_SIZE_BYTES / sizeof( uint32_t ) );
			srvDesc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;

			device_->CreateShaderResourceView( ring.resource_.Get(), &srvDesc, MakeBindlessCpuHandle( ring.descriptorIndex_ ) );
		}
	}

	uint32_t DeviceManager::UploadConstantBuffer( CommandBuffer& commandBuffer, const void* data, uint32_t sizeBytes, uint32_t ringIndex )
	{
		assert( data != nullptr );
		assert( sizeBytes > 0 && sizeBytes <= LDX12_CONSTANT_BUFFER_RING_SIZE_BYTES );
		assert( ringIndex < constantBufferRings_.size() );
		assert( commandBuffer.manager_ == this && commandBuffer.active_ );

		ConstantBufferRing& ring = constantBufferRings_[ ringIndex ];

		// Keep reservation and data copy under the same lock.
		lockGuard lock( ring.mutex_ );

		assert( ring.mappedPtr_ != nullptr && ring.descriptorIndex_ != UINT32_MAX );

		const uint32_t offset = ReserveConstantBufferRange( commandBuffer, sizeBytes, ringIndex );

		if( offset == UINT32_MAX )
		{
			return UINT32_MAX;
		}

		std::memcpy( ring.mappedPtr_ + offset, data, sizeBytes );

		return offset;
	}

	uint32_t DeviceManager::ReserveConstantBufferRange( CommandBuffer& commandBuffer, uint32_t sizeBytes, uint32_t ringIndex )
	{
		// UploadConstantBuffer holds this ring's mutex until the reserved range has been filled.
		ConstantBufferRing& ring = constantBufferRings_[ ringIndex ];
		const uint64_t allocationSize =
			( static_cast<uint64_t>( sizeBytes ) + LDX12_CONSTANT_BUFFER_RING_ALIGNMENT - 1ull ) & ~( LDX12_CONSTANT_BUFFER_RING_ALIGNMENT - 1ull );

		uint64_t dataBegin = ring.head_;
		const uint64_t physicalOffset = dataBegin % LDX12_CONSTANT_BUFFER_RING_SIZE_BYTES;

		// Keep each upload contiguous: skip the remaining bytes when it cannot fit before the ring wraps.
		if( allocationSize > LDX12_CONSTANT_BUFFER_RING_SIZE_BYTES - physicalOffset )
		{
			dataBegin += LDX12_CONSTANT_BUFFER_RING_SIZE_BYTES - physicalOffset;
		}

		// Head and tail are monotonic positions; their distance includes pending data and wrap padding.
		const bool ringWasEmpty = ring.ranges_.empty();
		const uint64_t reusableTail = ringWasEmpty ? dataBegin : ring.tail_;
		const uint64_t reservationEnd = dataBegin + allocationSize;

		if( reservationEnd - reusableTail > LDX12_CONSTANT_BUFFER_RING_SIZE_BYTES )
		{
			OutputDebugStringA( "Ldx12: Constant buffer ring has no free space. Submit or discard pending commands and retire completed submissions.\n" );
			return UINT32_MAX;
		}

		// Keep wrap padding reserved until the allocation that follows it completes.
		const ConstantBufferRange range{ .ringIndex_ = ringIndex, .begin_ = ringWasEmpty ? dataBegin : ring.head_, .end_ = reservationEnd };
		const uint32_t offset = static_cast<uint32_t>( dataBegin % LDX12_CONSTANT_BUFFER_RING_SIZE_BYTES );

		ring.ranges_.push_back( { .range_ = range, .completed_ = false } );
		DeferredRelease::OnFailure cleanup( [ &ring ]() noexcept { ring.ranges_.pop_back(); } );
		commandBuffer.constantBufferRanges_.push_back( range );

		ring.head_ = reservationEnd;

		if( ringWasEmpty )
		{
			ring.tail_ = reusableTail;
		}

		return offset;
	}

	void DeviceManager::DeferConstantBufferRanges( CommandBuffer* const* commandBuffers, uint32_t commandBufferCount, SubmitHandle submission )
	{
		assert( !submission.Empty() );

		std::list<ConstantBufferRange> submittedRanges;

		// Transfer all ranges into one list without copying or allocating list nodes.
		for( uint32_t index = 0; index < commandBufferCount; ++index )
		{
			CommandBuffer& commandBuffer = *commandBuffers[ index ];

			submittedRanges.splice( submittedRanges.end(), commandBuffer.constantBufferRanges_ );
		}

		if( submittedRanges.empty() )
		{
			return;
		}

		// The deferred task owns this list until the GPU finishes the submission.
		AddDeferredRelease( submission, [ this, submittedRanges = std::move( submittedRanges ) ]() { ReleaseConstantBufferRanges( submittedRanges ); } );
	}

	void DeviceManager::DiscardConstantBufferRanges( CommandBuffer& commandBuffer ) noexcept
	{
		ReleaseConstantBufferRanges( commandBuffer.constantBufferRanges_ );
		commandBuffer.constantBufferRanges_.clear();
	}

	void DeviceManager::ReleaseConstantBufferRanges( const std::list<ConstantBufferRange>& ranges ) noexcept
	{
		for( const ConstantBufferRange& completedRange : ranges )
		{
			ConstantBufferRing& ring = constantBufferRings_[ completedRange.ringIndex_ ];
			lockGuard lock( ring.mutex_ );

			ConstantBufferRing::RangeState* matchingRange = nullptr;

			for( ConstantBufferRing::RangeState& ringRange : ring.ranges_ )
			{
				if( ringRange.range_.begin_ == completedRange.begin_ && ringRange.range_.end_ == completedRange.end_ )
				{
					matchingRange = &ringRange;
					break;
				}
			}

			assert( matchingRange != nullptr );

			matchingRange->completed_ = true;

			// Reuse only the completed prefix; later completed ranges still wait for their predecessors.
			while( !ring.ranges_.empty() && ring.ranges_.front().completed_ )
			{
				ring.tail_ = ring.ranges_.front().range_.end_;
				ring.ranges_.pop_front();
			}
		}
	}

	uint32_t DeviceManager::AllocateBindlessDescriptor()
	{
		return AllocateBindlessDescriptorRange( 1u );
	}

	uint32_t DeviceManager::AllocateBindlessDescriptorRange( uint32_t count )
	{
		if( count == 0 )
		{
			throw std::runtime_error( "Bindless descriptor allocation count must be greater than zero." );
		}

		for( uint32_t rangeIndex = 0; rangeIndex < freeBindlessRangeCount_; ++rangeIndex )
		{
			DescriptorRange& range = freeBindlessRanges_[ rangeIndex ];
			if( range.count_ < count )
			{
				continue;
			}

			const uint32_t start = range.start_;
			range.start_ += count;
			range.count_ -= count;
			if( range.count_ == 0 )
			{
				EraseFreeBindlessRange( rangeIndex );
			}

			return start;
		}

		throw std::runtime_error( "Bindless descriptor heap is exhausted." );
	}

	uint32_t DeviceManager::AllocateFixedBindlessDescriptor( uint32_t index )
	{
		if( index < LDX12_BINDLESS_FIXED_SLOT_FIRST || index > LDX12_BINDLESS_FIXED_SLOT_LAST || index >= fixedBindlessDescriptorUsed_.size() )
		{
			OutputDebugStringA( "Ldx12: Invalid fixed bindless descriptor slot.\n" );
			return UINT32_MAX;
		}

		if( fixedBindlessDescriptorUsed_[ index ] != 0u )
		{
			OutputDebugStringA( "Ldx12: Fixed bindless descriptor slot is already in use.\n" );
			return UINT32_MAX;
		}

		fixedBindlessDescriptorUsed_[ index ] = 1u;
		return index;
	}

	uint32_t DeviceManager::AllocateSamplerDescriptor()
	{
		if( freeSamplerCount_ == 0 )
		{
			throw std::length_error( "All custom sampler descriptors are in use or pending GPU release." );
		}

		--freeSamplerCount_;
		return freeSamplerDescriptors_[ freeSamplerCount_ ];
	}

	uint32_t DeviceManager::AllocateRtvDescriptor()
	{
		if( freeRtvDescriptorCount_ == 0 )
		{
			throw std::runtime_error( "RTV descriptor heap is exhausted." );
		}

		return freeRtvDescriptors_[ --freeRtvDescriptorCount_ ];
	}

	uint32_t DeviceManager::AllocateDsvDescriptor()
	{
		if( freeDsvDescriptorCount_ == 0 )
		{
			throw std::runtime_error( "DSV descriptor heap is exhausted." );
		}

		return freeDsvDescriptors_[ --freeDsvDescriptorCount_ ];
	}

	void DeviceManager::FreeBindlessDescriptor( uint32_t index )
	{
		FreeBindlessDescriptorRange( index, 1u );
	}

	void DeviceManager::FreeBindlessDescriptorRange( uint32_t index, uint32_t count )
	{
		if( index == UINT32_MAX || count == 0 )
		{
			return;
		}

		if( count == 1u && index >= LDX12_BINDLESS_FIXED_SLOT_FIRST && index <= LDX12_BINDLESS_FIXED_SLOT_LAST && index < fixedBindlessDescriptorUsed_.size() )
		{
			fixedBindlessDescriptorUsed_[ index ] = 0u;
			return;
		}

		if( freeBindlessRangeCount_ == freeBindlessRanges_.size() )
		{
			throw std::length_error( "Bindless free-range array is exhausted." );
		}

		DescriptorRange mergedRange{ .start_ = index, .count_ = count };
		uint32_t insertIndex = 0;
		while( insertIndex < freeBindlessRangeCount_ && freeBindlessRanges_[ insertIndex ].start_ < mergedRange.start_ )
		{
			++insertIndex;
		}
		for( uint32_t moveIndex = freeBindlessRangeCount_; moveIndex > insertIndex; --moveIndex )
		{
			freeBindlessRanges_[ moveIndex ] = freeBindlessRanges_[ moveIndex - 1u ];
		}
		freeBindlessRanges_[ insertIndex ] = mergedRange;
		++freeBindlessRangeCount_;

		if( insertIndex > 0 )
		{
			DescriptorRange& previous = freeBindlessRanges_[ insertIndex - 1u ];
			DescriptorRange& inserted = freeBindlessRanges_[ insertIndex ];
			if( previous.start_ + previous.count_ == inserted.start_ )
			{
				previous.count_ += inserted.count_;
				EraseFreeBindlessRange( insertIndex );
				--insertIndex;
			}
		}

		if( insertIndex + 1u < freeBindlessRangeCount_ )
		{
			DescriptorRange& inserted = freeBindlessRanges_[ insertIndex ];
			const DescriptorRange& next = freeBindlessRanges_[ insertIndex + 1u ];
			if( inserted.start_ + inserted.count_ == next.start_ )
			{
				inserted.count_ += next.count_;
				EraseFreeBindlessRange( insertIndex + 1u );
			}
		}
	}

	void DeviceManager::FreeSamplerDescriptor( uint32_t index ) noexcept
	{
		if( index == UINT32_MAX )
		{
			return;
		}

		assert( index >= ourBuiltInSamplerCount && index < ourMaxSamplers );
		assert( freeSamplerCount_ < freeSamplerDescriptors_.size() );
		freeSamplerDescriptors_[ freeSamplerCount_ ] = index;
		++freeSamplerCount_;
	}

	void DeviceManager::WriteSamplerDescriptor( uint32_t index, const SamplerDesc& desc )
	{
		assert( index < ourMaxSamplers );
		D3D12_SAMPLER_DESC nativeDesc{};
		nativeDesc.Filter = desc.filter;
		nativeDesc.AddressU = desc.addressU;
		nativeDesc.AddressV = desc.addressV;
		nativeDesc.AddressW = desc.addressW;
		nativeDesc.MipLODBias = desc.mipLodBias;
		nativeDesc.MaxAnisotropy = desc.maxAnisotropy;
		nativeDesc.ComparisonFunc = desc.comparisonFunction;
		std::copy( desc.borderColor.begin(), desc.borderColor.end(), nativeDesc.BorderColor );
		nativeDesc.MinLOD = desc.minLod;
		nativeDesc.MaxLOD = desc.maxLod;

		D3D12_CPU_DESCRIPTOR_HANDLE handle = samplerHeap_->GetCPUDescriptorHandleForHeapStart();
		handle.ptr += static_cast<SIZE_T>( index ) * samplerDescriptorSize_;
		device_->CreateSampler( &nativeDesc, handle );
	}

	void DeviceManager::EraseFreeBindlessRange( uint32_t rangeIndex ) noexcept
	{
		assert( rangeIndex < freeBindlessRangeCount_ );
		for( uint32_t moveIndex = rangeIndex + 1u; moveIndex < freeBindlessRangeCount_; ++moveIndex )
		{
			freeBindlessRanges_[ moveIndex - 1u ] = freeBindlessRanges_[ moveIndex ];
		}
		--freeBindlessRangeCount_;
		freeBindlessRanges_[ freeBindlessRangeCount_ ] = {};
	}

	void DeviceManager::FreeRtvDescriptor( uint32_t index )
	{
		if( index != UINT32_MAX )
		{
			assert( freeRtvDescriptorCount_ < freeRtvDescriptors_.size() );
			freeRtvDescriptors_[ freeRtvDescriptorCount_++ ] = index;
		}
	}

	void DeviceManager::FreeDsvDescriptor( uint32_t index )
	{
		if( index != UINT32_MAX )
		{
			assert( freeDsvDescriptorCount_ < freeDsvDescriptors_.size() );
			freeDsvDescriptors_[ freeDsvDescriptorCount_++ ] = index;
		}
	}

	void DeviceManager::RequireResourceSlots( uint32_t count ) const
	{
		if( count > ourMaxResources - slotMapResources_.Size() )
		{
			throw std::length_error( "The shared buffer/texture pool has no room for the requested resources." );
		}
	}

	BufferHandle DeviceManager::StoreBufferResource( BufferResource&& resource )
	{
		Resource storedResource = std::move( resource );
		const ResourceHandle handle = slotMapResources_.Create( std::move( storedResource ) );

		return BufferHandle( handle.Index(), handle.Gen() );
	}

	TextureHandle DeviceManager::StoreTextureResource( TextureResource&& resource )
	{
		Resource storedResource = std::move( resource );
		const ResourceHandle handle = slotMapResources_.Create( std::move( storedResource ) );

		return TextureHandle( handle.Index(), handle.Gen() );
	}

	BufferResource* DeviceManager::FindBufferResource( BufferHandle handle ) noexcept
	{
		const ResourceHandle resourceHandle( handle.Index(), handle.Gen() );
		Resource* resource = slotMapResources_.Get( resourceHandle );

		return resource != nullptr ? std::get_if<BufferResource>( resource ) : nullptr;
	}

	const BufferResource* DeviceManager::FindBufferResource( BufferHandle handle ) const noexcept
	{
		const ResourceHandle resourceHandle( handle.Index(), handle.Gen() );
		const Resource* resource = slotMapResources_.Get( resourceHandle );

		return resource != nullptr ? std::get_if<BufferResource>( resource ) : nullptr;
	}

	TextureResource* DeviceManager::FindTextureResource( TextureHandle handle ) noexcept
	{
		const ResourceHandle resourceHandle( handle.Index(), handle.Gen() );
		Resource* resource = slotMapResources_.Get( resourceHandle );

		return resource != nullptr ? std::get_if<TextureResource>( resource ) : nullptr;
	}

	const TextureResource* DeviceManager::FindTextureResource( TextureHandle handle ) const noexcept
	{
		const ResourceHandle resourceHandle( handle.Index(), handle.Gen() );
		const Resource* resource = slotMapResources_.Get( resourceHandle );

		return resource != nullptr ? std::get_if<TextureResource>( resource ) : nullptr;
	}

	void DeviceManager::DestroyResourceSlot( BufferHandle handle )
	{
		const ResourceHandle resourceHandle( handle.Index(), handle.Gen() );

		slotMapResources_.Destroy( resourceHandle );
	}

	void DeviceManager::DestroyResourceSlot( TextureHandle handle )
	{
		const ResourceHandle resourceHandle( handle.Index(), handle.Gen() );

		slotMapResources_.Destroy( resourceHandle );
	}

	BufferResource& DeviceManager::GetBufferResource( BufferHandle handle )
	{
		BufferResource* resource = FindBufferResource( handle );
		if( resource == nullptr )
		{
			throw std::runtime_error( "Invalid buffer handle." );
		}
		return *resource;
	}

	const BufferResource& DeviceManager::GetBufferResource( BufferHandle handle ) const
	{
		const BufferResource* resource = FindBufferResource( handle );
		if( resource == nullptr )
		{
			throw std::runtime_error( "Invalid buffer handle." );
		}
		return *resource;
	}

	TextureResource& DeviceManager::GetTextureResource( TextureHandle handle )
	{
		TextureResource* resource = FindTextureResource( handle );
		if( resource == nullptr )
		{
			throw std::runtime_error( "Invalid texture handle." );
		}
		return *resource;
	}

	const TextureResource& DeviceManager::GetTextureResource( TextureHandle handle ) const
	{
		const TextureResource* resource = FindTextureResource( handle );
		if( resource == nullptr )
		{
			throw std::runtime_error( "Invalid texture handle." );
		}
		return *resource;
	}

	void DeviceManager::AddDeferredRelease( SubmitHandle handle, std::function<void()>&& release )
	{
		GetGraphicsQueueContext().deferredReleases_.push_back( { handle, std::move( release ) } );
	}

	void DeviceManager::ProcessDeferredReleases()
	{
		ProcessDeferredReleases( GetGraphicsQueueContext() );
	}

	void DeviceManager::ProcessDeferredReleases( QueueContext& context )
	{
		while( !context.deferredReleases_.empty() )
		{
			if( context.immediateCommands_ == nullptr || !context.immediateCommands_->IsReady( context.deferredReleases_.front().handle_ ) )
			{
				break;
			}

			context.deferredReleases_.front().release_();
			context.deferredReleases_.pop_front();
		}
	}

	void DeviceManager::WaitForQueueIdle()
	{
		WaitForQueueIdle( GetGraphicsQueueContext() );
	}

	void DeviceManager::WaitForQueueIdle( QueueContext& context )
	{
		if( context.commandQueue_ == nullptr || context.queueIdleFence_ == nullptr )
		{
			return;
		}

		context.queueIdleFenceValue_++;
		C_RESULT( context.commandQueue_->Signal( context.queueIdleFence_.Get(), context.queueIdleFenceValue_ ), "Failed to signal queue idle fence." );
		if( context.queueIdleFence_->GetCompletedValue() < context.queueIdleFenceValue_ )
		{
			C_RESULT( context.queueIdleFence_->SetEventOnCompletion( context.queueIdleFenceValue_, context.queueIdleEvent_ ),
				"Failed to wait for queue idle fence." );
			WaitForSingleObject( context.queueIdleEvent_, INFINITE );
		}
	}

	void DeviceManager::WaitForQueueIdleNoThrow( QueueContext& context ) noexcept
	{
		if( context.commandQueue_ == nullptr || context.queueIdleFence_ == nullptr )
		{
			return;
		}

		context.queueIdleFenceValue_++;
		if( FAILED( context.commandQueue_->Signal( context.queueIdleFence_.Get(), context.queueIdleFenceValue_ ) ) )
		{
			OutputDebugStringA( "Ldx12 shutdown could not signal the queue idle fence.\n" );
			return;
		}
		if( context.queueIdleFence_->GetCompletedValue() >= context.queueIdleFenceValue_ )
		{
			return;
		}
		if( FAILED( context.queueIdleFence_->SetEventOnCompletion( context.queueIdleFenceValue_, context.queueIdleEvent_ ) ) )
		{
			OutputDebugStringA( "Ldx12 shutdown could not register the queue idle event.\n" );
			return;
		}

		WaitForSingleObject( context.queueIdleEvent_, INFINITE );
	}

	void DeviceManager::WaitIdle()
	{
		auto waitQueueIdle = [ this ]( QueueContext& context )
		{
			if( context.immediateCommands_ )
			{
				context.immediateCommands_->WaitAll();
			}

			WaitForQueueIdle( context );
			ProcessDeferredReleases( context );
			while( !context.deferredReleases_.empty() )
			{
				context.deferredReleases_.front().release_();
				context.deferredReleases_.pop_front();
			}
		};

		waitQueueIdle( graphicsQueue_ );
	}

	void DeviceManager::Shutdown() noexcept
	{
		if( graphicsQueue_.immediateCommands_ != nullptr )
		{
			graphicsQueue_.immediateCommands_->ReleaseAllCommandBuffers();
			graphicsQueue_.immediateCommands_->WaitAll();
		}
		WaitForQueueIdleNoThrow( graphicsQueue_ );
		graphicsQueue_.deferredReleases_.clear();

		stagingDevice_.reset();
		graphicsQueue_.immediateCommands_.reset();
		baseMips_.reset();

		for( ConstantBufferRing& ring : constantBufferRings_ )
		{
			if( ring.resource_ != nullptr && ring.mappedPtr_ != nullptr )
			{
				ring.resource_->Unmap( 0, nullptr );
			}

			ring.mappedPtr_ = nullptr;
			ring.resource_.Reset();
			ring.descriptorIndex_ = UINT32_MAX;
			ring.head_ = 0;
			ring.tail_ = 0;
			ring.ranges_.clear();
		}

		slotMapResources_.ForEach(
			[]( Resource& resource )
			{
				BufferResource* buffer = std::get_if<BufferResource>( &resource );

				if( buffer != nullptr && buffer->mappedPtr_ != nullptr && buffer->resource_ != nullptr )
				{
					buffer->resource_->Unmap( 0, nullptr );
					buffer->mappedPtr_ = nullptr;
				}
			} );

		slotMapSwapchains_.ForEach(
			[ this ]( SwapchainResource& swapchainResource )
			{
				if( swapchainResource.swapchain_ == nullptr )
				{
					return;
				}

				const HWND hwnd = detail::GetHwnd( swapchainResource.desc_.window );
				const bool hasLiveWindow = hwnd != nullptr && IsWindow( hwnd ) != FALSE;
				IDXGISwapChain4* nativeSwapchain = swapchainResource.swapchain_->GetSwapchain();
				if( factory_ != nullptr && hasLiveWindow )
				{
					factory_->MakeWindowAssociation( hwnd, 0 );
				}
				if( nativeSwapchain != nullptr && hasLiveWindow )
				{
					BOOL isFullscreen = FALSE;
					if( SUCCEEDED( nativeSwapchain->GetFullscreenState( &isFullscreen, nullptr ) ) && isFullscreen )
					{
						nativeSwapchain->SetFullscreenState( FALSE, nullptr );
					}
				}
			} );
		slotMapSwapchains_.Clear();

		slotMapResources_.Clear();
		slotMapSamplers_.Clear();
		graphicsQueue_.deferredReleases_.clear();

		commandSignature_.Reset();
		rootSignature_.Reset();
		dsvHeap_.Reset();
		rtvHeap_.Reset();
		samplerHeap_.Reset();
		bindlessHeap_.Reset();
		auto releaseQueueContext = []( QueueContext& context )
		{
			context.queueIdleFence_.Reset();
			if( context.queueIdleEvent_ != nullptr )
			{
				CloseHandle( context.queueIdleEvent_ );
				context.queueIdleEvent_ = nullptr;
			}

			context.commandQueue_.Reset();
		};

		releaseQueueContext( graphicsQueue_ );
		device_.Reset();
		adapter_.Reset();
		factory_.Reset();
	}

	void DeviceManager::ReportLiveObjects() noexcept
	{
#if defined( _DEBUG )
		if( !desc_.enableDebugLayer )
		{
			return;
		}

		if( device_ != nullptr )
		{
			ComPtr<ID3D12DebugDevice> debugDevice;
			if( SUCCEEDED( device_.As( &debugDevice ) ) && debugDevice != nullptr )
			{
				debugDevice->ReportLiveDeviceObjects( D3D12_RLDO_DETAIL | D3D12_RLDO_IGNORE_INTERNAL );
			}
		}
#endif
	}

	SwapchainHandle DeviceManager::CreateSwapchainInternal( const SwapchainDesc& desc )
	{
		SwapchainResource swapchainResource{};
		swapchainResource.desc_ = desc;
		const SwapchainHandle handle = slotMapSwapchains_.Create( std::move( swapchainResource ) );
		SwapchainResource* resource = slotMapSwapchains_.Get( handle );
		if( resource == nullptr )
		{
			throw std::runtime_error( "Failed to allocate swapchain slot." );
		}

		DeferredRelease::OnFailure cleanup( [ this, handle ]() noexcept { slotMapSwapchains_.Destroy( handle ); } );
		resource->swapchain_ = std::make_unique<Swapchain>( *this, handle, detail::GetHwnd( desc.window ), desc.width, desc.height );

		return handle;
	}

	void DeviceManager::DestroySwapchainInternal( SwapchainHandle swapchain ) noexcept
	{
		SwapchainResource* resource = slotMapSwapchains_.Get( swapchain );
		if( resource == nullptr )
		{
			return;
		}

		resource->swapchain_.reset();
		slotMapSwapchains_.Destroy( swapchain );
	}

	Swapchain* DeviceManager::GetSwapchain( SwapchainHandle swapchain ) noexcept
	{
		SwapchainResource* resource = slotMapSwapchains_.Get( swapchain );
		return resource != nullptr ? resource->swapchain_.get() : nullptr;
	}

	const Swapchain* DeviceManager::GetSwapchain( SwapchainHandle swapchain ) const noexcept
	{
		const SwapchainResource* resource = slotMapSwapchains_.Get( swapchain );
		return resource != nullptr ? resource->swapchain_.get() : nullptr;
	}

	SwapchainDesc* DeviceManager::GetSwapchainDesc( SwapchainHandle swapchain ) noexcept
	{
		SwapchainResource* resource = slotMapSwapchains_.Get( swapchain );
		return resource != nullptr ? &resource->desc_ : nullptr;
	}

	const SwapchainDesc* DeviceManager::GetSwapchainDesc( SwapchainHandle swapchain ) const noexcept
	{
		const SwapchainResource* resource = slotMapSwapchains_.Get( swapchain );
		return resource != nullptr ? &resource->desc_ : nullptr;
	}

	Swapchain* DeviceManager::GetOwningSwapchain( TextureHandle texture ) noexcept
	{
		const TextureResource* resource = FindTextureResource( texture );
		if( resource == nullptr || !resource->swapchain_.Valid() )
		{
			return nullptr;
		}

		return GetSwapchain( resource->swapchain_ );
	}

	DeviceManager::DeviceManager( const ContextDesc& desc ) : desc_( desc ), renderDevice_( *this )
	{
		DeferredRelease::OnFailure cleanup( [ this ]() noexcept { Shutdown(); } );
		Initialize();
	}

	DeviceManager& DeviceManager::Initialize( const ContextDesc& desc )
	{
		std::lock_guard lock( gDeviceManagerSingletonMutex );
		if( gDeviceManagerSingleton == nullptr )
		{
			gDeviceManagerSingleton = std::unique_ptr<DeviceManager>( new DeviceManager( desc ) );
		}
		else if( !ContextDescsAreCompatible( gDeviceManagerSingleton->desc_, desc ) )
		{
			throw std::runtime_error( "DeviceManager singleton already initialized with an incompatible ContextDesc." );
		}

		++gDeviceManagerSingletonReferenceCount;
		return *gDeviceManagerSingleton;
	}

	DeviceManager& DeviceManager::Initialize( const ContextDesc& desc, const SwapchainDesc& primarySwapchainDesc )
	{
		DeviceManager& manager = Initialize( desc );
		DeferredRelease::OnFailure cleanup( []() noexcept { ReleaseDeviceManagerSingleton(); } );
		if( !manager.primarySwapchain_.Valid() )
		{
			manager.primarySwapchain_ = manager.CreateSwapchain( primarySwapchainDesc );
		}

		return manager;
	}

	DeviceManager& DeviceManager::Get()
	{
		DeviceManager* manager = gDeviceManagerSingleton.get();
		if( manager == nullptr )
		{
			throw std::runtime_error( "DeviceManager singleton is not initialized." );
		}

		return *manager;
	}

	void DeviceManager::ShutdownSingleton()
	{
		ReleaseDeviceManagerSingleton();
	}

	DeviceManager::~DeviceManager()
	{
		Shutdown();
	}

	SwapchainHandle DeviceManager::CreateSwapchain( const SwapchainDesc& desc )
	{
		const SwapchainHandle handle = CreateSwapchainInternal( desc );
		if( !primarySwapchain_.Valid() )
		{
			primarySwapchain_ = handle;
		}

		return handle;
	}

	void DeviceManager::DestroySwapchain( SwapchainHandle swapchain )
	{
		if( !swapchain.Valid() )
		{
			return;
		}

		WaitIdle();
		DestroySwapchainInternal( swapchain );
		if( primarySwapchain_ == swapchain )
		{
			primarySwapchain_ = {};
		}
	}

	RenderDevice* DeviceManager::GetRenderDevice() noexcept
	{
		return &renderDevice_;
	}

	const RenderDevice* DeviceManager::GetRenderDevice() const noexcept
	{
		return &renderDevice_;
	}

	const DeviceProperties& DeviceManager::GetDeviceProperties() const noexcept
	{
		return deviceProperties_;
	}

	SwapchainHandle DeviceManager::RequirePrimarySwapchain() const
	{
		return primarySwapchain_;
	}

	void DeviceManager::Resize( uint32_t width, uint32_t height )
	{
		Resize( primarySwapchain_, width, height );
	}

	void DeviceManager::Resize( SwapchainHandle swapchain, uint32_t width, uint32_t height )
	{
		if( width == 0 || height == 0 )
		{
			return;
		}

		SwapchainDesc* swapchainDesc = GetSwapchainDesc( swapchain );
		Swapchain* nativeSwapchain = GetSwapchain( swapchain );
		if( swapchainDesc == nullptr || nativeSwapchain == nullptr )
		{
			return;
		}

		WaitIdle();
		swapchainDesc->width = width;
		swapchainDesc->height = height;
		nativeSwapchain->Resize( width, height );
	}

	uint32_t DeviceManager::GetWidth() const noexcept
	{
		return GetWidth( primarySwapchain_ );
	}

	uint32_t DeviceManager::GetWidth( SwapchainHandle swapchain ) const noexcept
	{
		const SwapchainDesc* swapchainDesc = GetSwapchainDesc( swapchain );
		return swapchainDesc != nullptr ? swapchainDesc->width : 0u;
	}

	uint32_t DeviceManager::GetHeight() const noexcept
	{
		return GetHeight( primarySwapchain_ );
	}

	uint32_t DeviceManager::GetHeight( SwapchainHandle swapchain ) const noexcept
	{
		const SwapchainDesc* swapchainDesc = GetSwapchainDesc( swapchain );
		return swapchainDesc != nullptr ? swapchainDesc->height : 0u;
	}

	bool DeviceManager::IsVsyncEnabled() const noexcept
	{
		return IsVsyncEnabled( primarySwapchain_ );
	}

	bool DeviceManager::IsVsyncEnabled( SwapchainHandle swapchain ) const noexcept
	{
		const SwapchainDesc* swapchainDesc = GetSwapchainDesc( swapchain );
		return swapchainDesc != nullptr ? swapchainDesc->vsync : true;
	}

	void DeviceManager::SetVsync( bool enabled ) noexcept
	{
		SetVsync( primarySwapchain_, enabled );
	}

	void DeviceManager::SetVsync( SwapchainHandle swapchain, bool enabled ) noexcept
	{
		SwapchainDesc* swapchainDesc = GetSwapchainDesc( swapchain );
		if( swapchainDesc != nullptr )
		{
			swapchainDesc->vsync = enabled;
		}
	}
}
