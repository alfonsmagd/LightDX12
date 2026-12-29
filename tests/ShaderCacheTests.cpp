#include "Ldx12ShaderCompiler.hpp"
#include "Ldx12/HLSLLoader.hpp"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

using namespace ldx12;

int main()
{
	const std::filesystem::path directory = std::filesystem::temp_directory_path() / ( "ldx12-shader-test-" + std::to_string( GetCurrentProcessId() ) );
	std::filesystem::create_directories( directory );

	const std::filesystem::path path = directory / "test.hlsl";
	const std::filesystem::path otherPath = directory / "other.hlsl";

	const std::function<void( const std::filesystem::path&, const char* )> write = []( const std::filesystem::path& file, const char* text )
	{
		std::ofstream output( file, std::ios::binary | std::ios::trunc );
		output << text;
	};

	write( path, "float4 main() : SV_Target { return float4(1,0,0,1); }" );
	write( otherPath, "initial" );

	ShaderCompiler compiler( directory );
	ShaderStageSource stage{};
	stage.sourceName = "test.hlsl";
	std::string error;

	const CompiledShader first = compiler.CompileStage( stage, "ps_6_6", error );
	const CompiledShader memory = compiler.CompileStage( stage, "ps_6_6", error );
	if( !first.Blob() || first.Blob() != memory.Blob() )
	{
		std::cerr << "Memory cache failed: " << error << '\n';
		return 1;
	}

	if( first.saveToDisk )
	{
		first.saveToDisk();
	}

	HLSLLoader::ClearCache();
	const CompiledShader disk = compiler.CompileStage( stage, "ps_6_6", error );
	if( !disk.d3dBlob_ )
	{
		std::cerr << "Disk cache was not loaded\n";
		return 1;
	}

	stage.forceRecompile = true;
	const CompiledShader forced = compiler.CompileStage( stage, "ps_6_6", error );
	if( !forced.dxcBlob_ )
	{
		std::cerr << "Forced compilation did not invoke DXC\n";
		return 1;
	}

	stage.forceRecompile = false;
	write( path, "float4 main() : SV_Target { return float4(0,1,0,1); }" );
	const CompiledShader changed = compiler.CompileStage( stage, "ps_6_6", error );
	if( !changed.dxcBlob_ )
	{
		std::cerr << "Changed source was not compiled\n";
		return 1;
	}

	write( path, "invalid shader" );
	const CompiledShader invalid = compiler.CompileStage( stage, "ps_6_6", error );
	if( invalid.Blob() || error.empty() )
	{
		std::cerr << "Invalid source should report an error\n";
		return 1;
	}

	std::atomic<unsigned> notifications = 0;
	const ShaderFileWatcher::Id subscription = ShaderFileWatcher::Subscribe( [&notifications] { ++notifications; } );
	ShaderFileWatcher::Files files;
	files.insert( path );
	ShaderFileWatcher::UpdateFiles( subscription, files );

	write( path, "changed" );
	const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 5 );
	while( notifications.load() == 0 && std::chrono::steady_clock::now() < deadline )
	{
		std::this_thread::sleep_for( std::chrono::milliseconds( 20 ) );
	}

	ShaderFileWatcher::Unsubscribe( subscription );
	std::filesystem::remove_all( directory );
	if( notifications.load() == 0 )
	{
		std::cerr << "File watcher did not notify\n";
		return 1;
	}

	return 0;
}

