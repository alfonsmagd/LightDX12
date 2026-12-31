#include "Ldx12/Ldx12.hpp"

#include <cstdio>
#include <exception>
#include <string>

int main()
{
	const UINT previousOutputCodePage = GetConsoleOutputCP();
	SetConsoleOutputCP( CP_UTF8 );

	ldx12::ContextDesc contextDesc{};
	std::string report;
	bool initialized = false;

	try
	{
		const bool hasCompatibleAdapter = ldx12::AdapterCompatibilityReport( report, contextDesc.minimumFeatureLevel );
		std::printf( "%s", report.c_str() );
		std::fflush( stdout );

		if( hasCompatibleAdapter )
		{
			ldx12::DeviceManager& manager = ldx12::DeviceManager::Initialize( contextDesc );
			const ldx12::DeviceProperties& properties = manager.GetDeviceProperties();

			std::printf( "\nActive GPU: %s (LUID %08lX:%08lX)\n", properties.adapterName,
				static_cast<unsigned long>( properties.adapterLuid.HighPart ), static_cast<unsigned long>( properties.adapterLuid.LowPart ) );
			ldx12::DeviceManager::ShutdownSingleton();
			initialized = true;
		}
	}
	catch( const std::exception& error )
	{
		std::printf( "\nLdx12 startup check failed: %s\n", error.what() );
	}

	if( !initialized )
	{
		std::printf( "\nActive GPU: none\n" );
	}

	DWORD consoleProcesses[ 2 ] = {};
	DWORD inputMode = 0;
	DWORD outputMode = 0;

	if( GetConsoleProcessList( consoleProcesses, 2 ) == 1 &&
		GetConsoleMode( GetStdHandle( STD_INPUT_HANDLE ), &inputMode ) &&
		GetConsoleMode( GetStdHandle( STD_OUTPUT_HANDLE ), &outputMode ) )
	{
		std::printf( "\nPress Enter to close..." );
		std::fflush( stdout );
		std::getchar();
	}

	std::fflush( stdout );
	if( previousOutputCodePage != 0 )
	{
		SetConsoleOutputCP( previousOutputCodePage );
	}

	return initialized ? 0 : 1;
}
