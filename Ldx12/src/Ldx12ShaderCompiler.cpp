#include "Ldx12ShaderCompiler.hpp"

#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <mutex>
#include <string_view>
#include <system_error>
#include <utility>

namespace ldx12
{
	namespace
	{
		std::wstring ToWide( const char* text )
		{
			if( text == nullptr )
			{
				return {};
			}

			const int size = MultiByteToWideChar( CP_UTF8, 0, text, -1, nullptr, 0 );
			if( size <= 0 )
			{
				return {};
			}

			std::wstring wide( static_cast<size_t>( size ), L'\0' );
			MultiByteToWideChar( CP_UTF8, 0, text, -1, wide.data(), size );
			if( !wide.empty() )
			{
				wide.pop_back();
			}
			return wide;
		}

		uint64_t StableHashString( std::string_view text ) noexcept
		{
			uint64_t hash = 14695981039346656037ull;
			for( const unsigned char character : text )
			{
				hash ^= character;
				hash *= 1099511628211ull;
			}

			return hash;
		}

		std::wstring SanitizeFileName( std::wstring text )
		{
			for( wchar_t& character : text )
			{
				switch( character )
				{
				case L'\\':
				case L'/':
				case L':':
				case L'*':
				case L'?':
				case L'"':
				case L'<':
				case L'>':
				case L'|':
				case L' ':
					character = L'_';
					break;

				default:
					break;
				}
			}

			return text;
		}

		std::filesystem::path GetShaderDebugOutputDirectory()
		{
			std::array<wchar_t, MAX_PATH> modulePath{};
			const DWORD length = GetModuleFileNameW( nullptr, modulePath.data(), static_cast<DWORD>( modulePath.size() ) );
			if( length == 0 )
			{
				return std::filesystem::current_path() / "ShaderPdbs";
			}

			return std::filesystem::path( modulePath.data(), modulePath.data() + length ).parent_path() / "ShaderPdbs";
		}

		void WriteBlobToFile( const std::filesystem::path& path, IDxcBlob* blob )
		{
			if( blob == nullptr )
			{
				return;
			}

			std::filesystem::create_directories( path.parent_path() );
			std::ofstream file( path, std::ios::binary | std::ios::trunc );
			if( !file )
			{
				throw std::runtime_error( "Failed to open shader PDB output file." );
			}

			file.write( reinterpret_cast<const char*>( blob->GetBufferPointer() ), static_cast<std::streamsize>( blob->GetBufferSize() ) );
			if( !file )
			{
				throw std::runtime_error( "Failed to write shader PDB output file." );
			}
		}

		using Dependencies = std::map<std::filesystem::path, std::filesystem::file_time_type>;

		struct CachedShader
		{
			CompiledShader shader;
			Dependencies includes;
			uint64_t sourceHash;
		};

		std::mutex cacheMutex;
		using ShaderCache = std::map<std::string, CachedShader>;
		ShaderCache shaderCache;

		struct DxcComponents
		{
			ComPtr<IDxcUtils> utils;
			ComPtr<IDxcCompiler3> compiler;
			ComPtr<IDxcIncludeHandler> includeHandler;

			DxcComponents()
			{
				const DxcCreateInstanceProc createInstance = LoadDxcCreateInstance();

				C_RESULT( createInstance( CLSID_DxcUtils, IID_PPV_ARGS( utils.GetAddressOf() ) ), "Failed to create IDxcUtils." );
				C_RESULT( createInstance( CLSID_DxcCompiler, IID_PPV_ARGS( compiler.GetAddressOf() ) ), "Failed to create IDxcCompiler3." );
				C_RESULT( utils->CreateDefaultIncludeHandler( includeHandler.GetAddressOf() ), "Failed to create DXC include handler." );
			}
		};

		void AppendCacheField( std::string& key, const char* field )
		{
			key.push_back( '\0' );
			key.append( field );
		}

		std::string ShaderCacheKey( const ShaderStageSource& stage, const char* profile )
		{
			std::string key = stage.sourceName;
			AppendCacheField( key, profile );
			AppendCacheField( key, stage.entryPoint != nullptr ? stage.entryPoint : "main" );
			for( const std::string& directory : stage.includeDirectories )
			{
				AppendCacheField( key, directory.c_str() );
			}

			if( stage.sourceName.empty() )
			{
				AppendCacheField( key, stage.source );
			}
			return key;
		}

		bool IncludesAreCurrent( const Dependencies& includes )
		{
			for( const Dependencies::value_type& dependency : includes )
			{
				std::error_code error;
				if( std::filesystem::last_write_time( dependency.first, error ) != dependency.second || error )
				{
					return false;
				}
			}

			return true;
		}

		const CachedShader* FindCurrentShader( const std::string& key, uint64_t sourceHash )
		{
			const ShaderCache::const_iterator found = shaderCache.find( key );
			if( found == shaderCache.end() )
			{
				return nullptr;
			}

			const CachedShader& cached = found->second;
			if( cached.shader.Blob() == nullptr )
			{
				return nullptr;
			}

			if( cached.sourceHash != sourceHash )
			{
				return nullptr;
			}

			if( !IncludesAreCurrent( cached.includes ) )
			{
				return nullptr;
			}

			return &cached;
		}

		uint64_t BytecodeHash( const CompiledShader& shader )
		{
			const D3D12_SHADER_BYTECODE code = shader.Bytecode();
			const std::string_view bytes( static_cast<const char*>( code.pShaderBytecode ), code.BytecodeLength );

			return StableHashString( bytes );
		}

		bool LoadShaderFromDisk( const std::filesystem::path& path, CachedShader& cached )
		{
			std::ifstream metadata( path.wstring() + L".deps", std::ios::binary );
			uint64_t expectedHash = 0;
			size_t includeCount = 0;

			if( !( metadata >> expectedHash >> includeCount ) )
			{
				return false;
			}

			for( size_t index = 0; index < includeCount; ++index )
			{
				std::filesystem::path includePath;
				int64_t ticks = 0;

				if( !( metadata >> includePath >> ticks ) )
				{
					return false;
				}

				const std::filesystem::file_time_type modified( std::filesystem::file_time_type::duration{ ticks } );
				cached.includes.emplace( includePath, modified );
			}

			if( !IncludesAreCurrent( cached.includes ) )
			{
				return false;
			}

			// Read the DXIL container directly into a blob that can be passed to D3D12.
			if( FAILED( D3DReadFileToBlob( path.c_str(), cached.shader.d3dBlob_.GetAddressOf() ) ) )
			{
				return false;
			}

			return BytecodeHash( cached.shader ) == expectedHash;
		}

		bool SaveShaderToDisk( const std::filesystem::path& path, const CompiledShader& shader, const Dependencies& includes )
		{
			std::error_code error;
			std::filesystem::create_directories( path.parent_path(), error );
			if( error )
			{
				return false;
			}

			const D3D12_SHADER_BYTECODE code = shader.Bytecode();
			std::ofstream file( path, std::ios::binary | std::ios::trunc );

			file.write( static_cast<const char*>( code.pShaderBytecode ), code.BytecodeLength );
			file.close();
			if( !file )
			{
				return false;
			}

			std::ofstream metadata( path.wstring() + L".deps", std::ios::binary | std::ios::trunc );
			metadata << BytecodeHash( shader ) << ' ' << includes.size() << '\n';
			for( const Dependencies::value_type& dependency : includes )
			{
				metadata << dependency.first << ' ' << dependency.second.time_since_epoch().count() << '\n';
			}

			metadata.close();
			return metadata.good();
		}

		void RemovePreviousShaders( const std::filesystem::path& currentPath, uint64_t cacheId )
		{
			const std::wstring prefix = std::to_wstring( cacheId ) + L"_";
			std::error_code error;
			std::filesystem::directory_iterator entry( currentPath.parent_path(), error );
			const std::filesystem::directory_iterator end;

			while( !error && entry != end )
			{
				const std::filesystem::path path = entry->path();
				const std::wstring name = path.filename().wstring();

				if( path != currentPath && path.extension() == L".dxil" && name.starts_with( prefix ) )
				{
					std::error_code removeError;
					std::filesystem::remove( path, removeError );
					if( !removeError )
					{
						std::filesystem::remove( path.wstring() + L".deps", removeError );
					}
				}

				entry.increment( error );
			}
		}

		ComPtr<IDxcResult> RunDxc( DxcComponents& dxc, const ShaderStageSource& stage, const char* profile, uint64_t shaderHash, std::filesystem::path& pdbPath )
		{
			const std::wstring entryPoint = ToWide( stage.entryPoint != nullptr ? stage.entryPoint : "main" );
			const std::wstring targetProfile = ToWide( profile );
			const std::wstring sanitizedEntryPoint = SanitizeFileName( entryPoint );
			const std::wstring sanitizedProfile = SanitizeFileName( targetProfile );

			const std::filesystem::path shaderDebugDirectory = GetShaderDebugOutputDirectory();
			pdbPath =
				shaderDebugDirectory / ( sanitizedEntryPoint + L"_" + sanitizedProfile + L"_" + std::to_wstring( shaderHash ) + L".pdb" );
			const std::wstring pdbPathWide = pdbPath.wstring();

			std::array<LPCWSTR, 12u + ourMaxShaderIncludeDirectories * 2u> arguments = {
				L"-E", entryPoint.c_str(),
				L"-T", targetProfile.c_str(),
				L"-HV", L"2021",
				DXC_ARG_WARNINGS_ARE_ERRORS,
				DXC_ARG_PACK_MATRIX_ROW_MAJOR,
				L"-Zi",
				L"-Fd", pdbPathWide.c_str(),
				DXC_ARG_DEBUG
			};

			std::array<std::wstring, ourMaxShaderIncludeDirectories> directories{};
			uint32_t argumentCount = 12;

			for( size_t index = 0; index < stage.includeDirectories.size(); ++index )
			{
				if( stage.includeDirectories[ index ].empty() )
				{
					continue;
				}

				directories[ index ] = ToWide( stage.includeDirectories[ index ].c_str() );
				arguments[ argumentCount++ ] = L"-I";
				arguments[ argumentCount++ ] = directories[ index ].c_str();
			}

			DxcBuffer sourceBuffer{};
			sourceBuffer.Ptr = stage.source;
			sourceBuffer.Size = std::strlen( stage.source );
			sourceBuffer.Encoding = DXC_CP_UTF8;

			ComPtr<IDxcResult> result;
			C_RESULT( dxc.compiler->Compile( &sourceBuffer,
						  arguments.data(),
						  argumentCount,
						  dxc.includeHandler.Get(),
						  IID_PPV_ARGS( result.GetAddressOf() ) ),
				"Failed to invoke DXC shader compilation." );

			return result;
		}

		bool CompilationSucceeded( IDxcResult* result, std::string* diagnostics )
		{
			HRESULT status = S_OK;
			C_RESULT( result->GetStatus( &status ), "Failed to query DXC compilation status." );
			if( FAILED( status ) )
			{
				ComPtr<IDxcBlobUtf8> errors;
				result->GetOutput( DXC_OUT_ERRORS, IID_PPV_ARGS( errors.GetAddressOf() ), nullptr );

				const char* message = errors && errors->GetStringLength() ? errors->GetStringPointer() : "Failed to compile shader with DXC.";
				if( diagnostics == nullptr )
				{
					throw std::runtime_error( message );
				}

				*diagnostics = message;
				return false;
			}

			return true;
		}

		bool ReadDependencies( IDxcBlob* pdbBlob, const char* source, Dependencies& includes )
		{
			// DXC records resolved include paths in the debug information.

			ComPtr<IDxcPdbUtils2> debugInfo;
			UINT32 sourceCount = 0;

			if( pdbBlob && SUCCEEDED( LoadDxcCreateInstance()( CLSID_DxcPdbUtils, IID_PPV_ARGS( debugInfo.GetAddressOf() ) ) ) &&
				SUCCEEDED( debugInfo->Load( pdbBlob ) ) && SUCCEEDED( debugInfo->GetSourceCount( &sourceCount ) ) )
			{
				for( UINT32 index = 1; index < sourceCount; ++index )
				{
					ComPtr<IDxcBlobWide> name;
					if( FAILED( debugInfo->GetSourceName( index, name.GetAddressOf() ) ) )
					{
						return false;
					}

					const std::filesystem::path path( name->GetStringPointer() );
					std::error_code error;
					const std::filesystem::file_time_type modified = std::filesystem::last_write_time( path, error );

					if( error )
					{
						return false;
					}

					includes.emplace( path, modified );
				}
			}
			else if( std::strstr( source, "include" ) != nullptr )
			{
				return false;
			}

			return true;
		}
	}

	void ClearCompiledShaderCache() noexcept
	{
		std::lock_guard<std::mutex> lock( cacheMutex );
		shaderCache.clear();
	}

	CompiledShader CompileShader( const ShaderStageSource& stage, const char* defaultProfile, std::string* diagnostics )
	{
		// The target selects the shader stage and shader model, e.g. vs_6_6 or ps_6_6.
		const char* targetProfile = defaultProfile;
		if( stage.profile != nullptr )
		{
			targetProfile = stage.profile;
		}

		if( stage.source == nullptr )
		{
			throw std::invalid_argument( "Missing HLSL source." );
		}

		if( targetProfile == nullptr )
		{
			throw std::invalid_argument( "Missing DXC target profile." );
		}

		const uint64_t sourceHash = StableHashString( stage.source );
		std::string key = ShaderCacheKey( stage, targetProfile );

		std::lock_guard<std::mutex> lock( cacheMutex );
		if( !stage.forceRecompile )
		{
			const CachedShader* cached = FindCurrentShader( key, sourceHash );
			if( cached != nullptr )
			{
				return cached->shader;
			}
		}

		// A new process starts with empty memory. Restore a previous successful build from disk.
		const uint64_t cacheId = StableHashString( key );
		const std::filesystem::path cacheDirectory = GetShaderDebugOutputDirectory().parent_path() / "ShaderCache" / "v1";
		const std::filesystem::path blobPath = cacheDirectory / ( std::to_wstring( cacheId ) + L"_" + std::to_wstring( sourceHash ) + L".dxil" );

		if( !stage.forceRecompile )
		{
			CachedShader restored{};
			if( LoadShaderFromDisk( blobPath, restored ) )
			{
				for( const Dependencies::value_type& dependency : restored.includes )
				{
					restored.shader.dependencies.insert( dependency.first );
				}

				restored.sourceHash = sourceHash;
				shaderCache.insert_or_assign( key, restored );
				return restored.shader;
			}
		}

		// Compile on the calling thread only when the cache cannot supply valid bytecode.
		DxcComponents dxc;
		std::filesystem::path pdbPath;

		// Distinguish debug files for different sources and compilation settings.
		const uint64_t debugFileId = sourceHash ^ cacheId;
		const ComPtr<IDxcResult> result = RunDxc( dxc, stage, targetProfile, debugFileId, pdbPath );

		if( !CompilationSucceeded( result.Get(), diagnostics ) )
		{
			return {};
		}

		// Retrieve the new DXIL blob only after DXC reports success.
		CompiledShader compiledShader;
		C_RESULT( result->GetOutput( DXC_OUT_OBJECT, IID_PPV_ARGS( compiledShader.dxcBlob_.GetAddressOf() ), nullptr ),
			"Failed to retrieve DXC shader bytecode." );

		ComPtr<IDxcBlob> pdbBlob;
		if( SUCCEEDED( result->GetOutput( DXC_OUT_PDB, IID_PPV_ARGS( pdbBlob.GetAddressOf() ), nullptr ) ) &&
			pdbBlob != nullptr )
		{
			WriteBlobToFile( pdbPath, pdbBlob.Get() );
		}

		Dependencies includes;
		if( ReadDependencies( pdbBlob.Get(), stage.source, includes ) )
		{
			for( const Dependencies::value_type& dependency : includes )
			{
				compiledShader.dependencies.insert( dependency.first );
			}

			shaderCache.insert_or_assign( std::move( key ), CachedShader{ compiledShader, includes, sourceHash } );

			// A watched pipeline commits both stages only after publishing a valid PSO.
			const std::function<void()> save = [ blobPath, cacheId, compiledShader, includes = std::move( includes ) ]
			{
				if( SaveShaderToDisk( blobPath, compiledShader, includes ) )
				{
					RemovePreviousShaders( blobPath, cacheId );
				}
			};

			if( diagnostics )
			{
				compiledShader.saveToDisk = save;
			}
			else
			{
				save();
			}
		}

		return compiledShader;
	}
}
