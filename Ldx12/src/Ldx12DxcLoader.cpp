#include "Ldx12ShaderCompiler.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cwctype>
#include <filesystem>
#include <optional>
#include <string_view>
#include <system_error>

namespace ldx12
{
	namespace
	{
		std::filesystem::path GetExecutableDirectory()
		{
			std::array<wchar_t, MAX_PATH> modulePath{};
			const DWORD length = GetModuleFileNameW( nullptr, modulePath.data(), static_cast<DWORD>( modulePath.size() ) );
			if( length == 0 )
			{
				return std::filesystem::current_path();
			}

			return std::filesystem::path( modulePath.data(), modulePath.data() + length ).parent_path();
		}

		std::wstring ToLowerAscii( std::wstring text )
		{
			std::transform( text.begin(), text.end(), text.begin(), []( wchar_t character ) { return static_cast<wchar_t>( towlower( character ) ); } );
			return text;
		}

		bool IsBlockedDxCompilerPath( const std::filesystem::path& path )
		{
			const std::wstring normalized = ToLowerAscii( path.wstring() );
			return normalized.find( L"\\renderdoc\\plugins\\d3d12\\dxcompiler.dll" ) != std::wstring::npos ||
				   normalized.find( L"\\bravesoftware\\brave-browser\\" ) != std::wstring::npos;
		}

		bool HasSiblingDxil( const std::filesystem::path& compilerPath )
		{
			std::error_code error;
			return std::filesystem::exists( compilerPath.parent_path() / "dxil.dll", error );
		}

		using VersionParts = std::array<uint32_t, 4>;

		std::optional<VersionParts> ParseDottedVersion( std::wstring_view versionText )
		{
			VersionParts parts = {};
			uint32_t partCount = 0;
			uint32_t current = 0;
			bool hasDigits = false;

			for( const wchar_t character : versionText )
			{
				if( character >= L'0' && character <= L'9' )
				{
					hasDigits = true;
					current = current * 10u + static_cast<uint32_t>( character - L'0' );
					continue;
				}

				if( character == L'.' )
				{
					if( partCount == parts.size() )
					{
						return std::nullopt;
					}
					parts[ partCount++ ] = hasDigits ? current : 0u;
					current = 0;
					hasDigits = false;
					continue;
				}

				return std::nullopt;
			}

			if( hasDigits )
			{
				if( partCount == parts.size() )
				{
					return std::nullopt;
				}
				parts[ partCount++ ] = current;
			}

			return partCount > 0 ? std::optional<VersionParts>( parts ) : std::nullopt;
		}

		bool IsVersionGreater( const VersionParts& left, const VersionParts& right )
		{
			for( size_t index = 0; index < left.size(); ++index )
			{
				const uint32_t leftPart = left[ index ];
				const uint32_t rightPart = right[ index ];
				if( leftPart != rightPart )
				{
					return leftPart > rightPart;
				}
			}

			return false;
		}

		std::filesystem::path FindLatestWindowsSdkDxCompiler()
		{
			wchar_t* programFilesX86Raw = nullptr;
			size_t programFilesX86Length = 0;
			if( _wdupenv_s( &programFilesX86Raw, &programFilesX86Length, L"ProgramFiles(x86)" ) != 0 || programFilesX86Raw == nullptr )
			{
				return {};
			}
			const std::filesystem::path programFilesX86Path( programFilesX86Raw );
			free( programFilesX86Raw );

			const std::filesystem::path sdkBinDirectory = programFilesX86Path / "Windows Kits" / "10" / "bin";
			std::error_code error;
			if( !std::filesystem::exists( sdkBinDirectory, error ) )
			{
				return {};
			}

			std::filesystem::path bestCompilerPath;
			VersionParts bestVersionParts = {};
			for( const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator( sdkBinDirectory, error ) )
			{
				if( error || !entry.is_directory( error ) )
				{
					continue;
				}

				const std::optional<VersionParts> parsedVersion = ParseDottedVersion( entry.path().filename().wstring() );
				if( !parsedVersion.has_value() )
				{
					continue;
				}
				const VersionParts& versionParts = *parsedVersion;

				const std::filesystem::path candidateCompiler = entry.path() / "x64" / "dxcompiler.dll";
				if( !HasSiblingDxil( candidateCompiler ) )
				{
					continue;
				}

				if( bestCompilerPath.empty() || IsVersionGreater( versionParts, bestVersionParts ) )
				{
					bestCompilerPath = candidateCompiler;
					bestVersionParts = versionParts;
				}
			}

			return bestCompilerPath;
		}

		HMODULE TryLoadDxCompilerFromPath( const std::filesystem::path& candidate )
		{
			std::error_code error;
			if( !std::filesystem::exists( candidate, error ) || IsBlockedDxCompilerPath( candidate ) )
			{
				return nullptr;
			}

			if( !HasSiblingDxil( candidate ) )
			{
				return nullptr;
			}

			return LoadLibraryExW( candidate.c_str(),
				nullptr,
				LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32 );
		}

		HMODULE LoadDxCompilerModule()
		{
			const std::filesystem::path executableDirectory = GetExecutableDirectory();
			const std::filesystem::path currentDirectory = std::filesystem::current_path();
			const std::filesystem::path sdkCompiler = FindLatestWindowsSdkDxCompiler();

			std::array<std::filesystem::path, 3> candidates = {};
			uint32_t candidateCount = 0;
			candidates[ candidateCount++ ] = executableDirectory / "dxcompiler.dll";
			if( currentDirectory != executableDirectory )
			{
				candidates[ candidateCount++ ] = currentDirectory / "dxcompiler.dll";
			}
			if( !sdkCompiler.empty() )
			{
				candidates[ candidateCount++ ] = sdkCompiler;
			}

			for( uint32_t candidateIndex = 0; candidateIndex < candidateCount; ++candidateIndex )
			{
				const std::filesystem::path& candidate = candidates[ candidateIndex ];
				if( HMODULE module = TryLoadDxCompilerFromPath( candidate ); module != nullptr )
				{
					return module;
				}
			}

			HMODULE module = LoadLibraryExW( L"dxcompiler.dll",
				nullptr,
				LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_USER_DIRS );
			if( module != nullptr )
			{
				std::array<wchar_t, MAX_PATH> loadedPath{};
				const DWORD length = GetModuleFileNameW( module, loadedPath.data(), static_cast<DWORD>( loadedPath.size() ) );
				if( length == 0 )
				{
					FreeLibrary( module );
					return nullptr;
				}

				const std::filesystem::path loadedModulePath( loadedPath.data(), loadedPath.data() + length );
				if( IsBlockedDxCompilerPath( loadedModulePath ) || !HasSiblingDxil( loadedModulePath ) )
				{
					FreeLibrary( module );
					return nullptr;
				}
			}

			return module;
		}

	}

	DxcCreateInstanceProc LoadDxcCreateInstance()
	{
		static DxcCreateInstanceProc ourCreateInstance = []() -> DxcCreateInstanceProc
		{
			HMODULE module = LoadDxCompilerModule();
			if( module == nullptr )
			{
				return nullptr;
			}

			return reinterpret_cast<DxcCreateInstanceProc>( GetProcAddress( module, "DxcCreateInstance" ) );
		}();

		if( ourCreateInstance == nullptr )
		{
			throw std::runtime_error( "Failed to locate dxcompiler.dll for DXC shader compilation." );
		}

		return ourCreateInstance;
	}
}
