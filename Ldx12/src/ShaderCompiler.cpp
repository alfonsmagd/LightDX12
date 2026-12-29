#include "Ldx12/ShaderCompiler.hpp"
#include "Ldx12/HLSLLoader.hpp"
#include "Ldx12ShaderCompiler.hpp"

#include <fstream>



namespace ldx12
{
	ShaderCompiler::ShaderCompiler( const std::filesystem::path& directory )
		: directory_( HLSLLoader::ResolvePath( directory ) )
	{
	}

	CompiledShader ShaderCompiler::CompileStage( ShaderStageSource stage, const char* profile, std::string& diagnostics ) const
	{
		std::string source;
		if( !stage.sourceName.empty() )
		{
			const std::filesystem::path path = directory_ / stage.sourceName;
			std::ifstream file( path, std::ios::binary );

			if( !file )
			{
				diagnostics = "Cannot open shader: " + path.string();
				return {};
			}

			source.assign( std::istreambuf_iterator<char>( file ), std::istreambuf_iterator<char>() );
			stage.source = source.c_str();
			stage.sourceName = path.string();
			if( stage.includeDirectories[ 0 ].empty() )
			{
				stage.includeDirectories[ 0 ] = path.parent_path().string();
			}
		}

		return CompileShader( stage, profile, &diagnostics );
	}

}
