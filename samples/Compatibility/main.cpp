#include "Ldx12/Ldx12.hpp"

#include <exception>
#include <string>

int WINAPI wWinMain( HINSTANCE, HINSTANCE, PWSTR, int )
{
	ldx12::ContextDesc contextDesc{};
	std::string report;
	bool canContinue = false;

	try
	{
		if( ldx12::InitialTestReport( report, contextDesc ) )
		{
			ldx12::DeviceManager::Initialize( contextDesc );
			ldx12::DeviceManager::ShutdownSingleton();
			canContinue = true;
		}
	}
	catch( const std::exception& error )
	{
		report += "\nLdx12 initialization failed: ";
		report += error.what();
		report += '\n';
	}

	report += canContinue ? "\nLdx12 initialized successfully. You can continue with the samples." : "\nYou cannot continue with the samples.";

	const int reportLength = static_cast<int>( report.size() );
	const int wideReportLength = MultiByteToWideChar( CP_UTF8, 0, report.data(), reportLength, nullptr, 0 );
	std::wstring wideReport( wideReportLength, L'\0' );

	MultiByteToWideChar( CP_UTF8, 0, report.data(), reportLength, wideReport.data(), wideReportLength );
	MessageBoxW( nullptr, wideReport.c_str(), L"Ldx12 Compatibility", MB_OK | ( canContinue ? MB_ICONINFORMATION : MB_ICONWARNING ) );

	return canContinue ? 0 : 1;
}
