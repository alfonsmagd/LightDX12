#pragma once

#include "Ldx12/Ldx12.hpp"

#include <filesystem>
#include <functional>
#include <set>

namespace ldx12
{
	struct CompiledShader;

	class ShaderFileWatcher final
	{
	public:
		using Id = uint64_t;
		using Files = std::set<std::filesystem::path>;

		static Id Subscribe( std::function<void()> callback );
		static void UpdateFiles( Id id, const Files& files );
		static void Unsubscribe( Id id );

	private:
		ShaderFileWatcher() = delete;
	};

	class ShaderCompiler final
	{
	public:
		explicit ShaderCompiler( const std::filesystem::path& directory );
		CompiledShader CompileStage( ShaderStageSource stage, const char* profile, std::string& diagnostics ) const;

	private:
		std::filesystem::path directory_;
	};
}
