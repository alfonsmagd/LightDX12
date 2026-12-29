#include "Ldx12/HLSLLoader.hpp"
#include "Ldx12ShaderCompiler.hpp"

#include <fstream>
#include <mutex>
#include <stdexcept>
#include <unordered_set>

namespace ldx12
{
	namespace
	{
		struct HlslLoaderState
		{
			std::filesystem::path rootDirectory = std::filesystem::current_path();
			std::unordered_set<std::string> sources;
			std::mutex mutex;
		};

		HlslLoaderState& GetState()
		{
			static HlslLoaderState state;
			return state;
		}

		std::filesystem::path NormalizePath( const std::filesystem::path& path )
		{
			return std::filesystem::absolute( path ).lexically_normal();
		}

		std::filesystem::path ResolvePathUnlocked( HlslLoaderState& state, const std::filesystem::path& shaderPath )
		{
			if( shaderPath.is_absolute() )
			{
				return NormalizePath( shaderPath );
			}

			return NormalizePath( state.rootDirectory / shaderPath );
		}

		std::string ReadTextFile( const std::filesystem::path& path )
		{
			std::ifstream file( path, std::ios::binary );
			if( !file )
			{
				throw std::runtime_error( "Failed to open HLSL file: " + path.string() );
			}

			const std::string source( ( std::istreambuf_iterator<char>( file ) ), std::istreambuf_iterator<char>() );
			if( source.size() >= 3 && static_cast<unsigned char>( source[ 0 ] ) == 0xef && static_cast<unsigned char>( source[ 1 ] ) == 0xbb &&
				static_cast<unsigned char>( source[ 2 ] ) == 0xbf )
			{
				return source.substr( 3 );
			}

			return source;
		}

		std::filesystem::path GetInternalShaderIncludeDirectory()
		{
			return NormalizePath( std::filesystem::path( __FILE__ ).parent_path() / "shaders" );
		}
	}

	void HLSLLoader::SetRootDirectory( const std::filesystem::path& rootDirectory )
	{
		HlslLoaderState& state = GetState();
		std::lock_guard lock( state.mutex );
		state.rootDirectory = NormalizePath( rootDirectory );
	}

	std::filesystem::path HLSLLoader::GetRootDirectory()
	{
		HlslLoaderState& state = GetState();
		std::lock_guard lock( state.mutex );
		return state.rootDirectory;
	}

	std::filesystem::path HLSLLoader::ResolvePath( const std::filesystem::path& shaderPath )
	{
		HlslLoaderState& state = GetState();
		std::lock_guard lock( state.mutex );
		return ResolvePathUnlocked( state, shaderPath );
	}

	const char* HLSLLoader::LoadSource( const std::filesystem::path& shaderPath )
	{
		HlslLoaderState& state = GetState();
		std::lock_guard lock( state.mutex );
		const std::filesystem::path resolvedPath = ResolvePathUnlocked( state, shaderPath );

		// Keep earlier pointers valid when a file is edited or shared by several stages.
		const auto source = state.sources.emplace( ReadTextFile( resolvedPath ) ).first;

		return source->c_str();
	}

	ShaderStageSource HLSLLoader::LoadStage( const std::filesystem::path& shaderPath, const char* profile, const char* entryPoint )
	{
		const std::filesystem::path resolvedPath = ResolvePath( shaderPath );
		ShaderStageSource stage{};
		stage.source = LoadSource( resolvedPath );
		stage.entryPoint = entryPoint;
		stage.profile = profile;
		stage.sourceName = resolvedPath.string();
		stage.includeDirectories[ 0 ] = resolvedPath.parent_path().string();
		stage.includeDirectories[ 1 ] = GetInternalShaderIncludeDirectory().string();
		return stage;
	}

	void HLSLLoader::ClearCache() noexcept
	{
		HlslLoaderState& state = GetState();
		std::lock_guard lock( state.mutex );
		state.sources.clear();
		ClearCompiledShaderCache();
	}
}
