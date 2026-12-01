#include "TestTemplate.hpp"

namespace ldx12::tests
{
	namespace
	{
		InitialTestResult MakeCompatibleCapabilities()
		{
			InitialTestResult result;
			result.featureLevel12.supported = true;
			result.shaderModel66.supported = true;
			result.resourceBindingTier3.supported = true;
			result.renderPasses.supported = false;

			return result;
		}
	}

	void TestCapabilityCompatibilityRequirements()
	{
		const InitialTestResult emptyResult;
		Require( !IsCompatible( emptyResult ), "An empty capability result must not be compatible." );

		// Desktop drivers can report RenderPassesTier 0 while render passes still
		// work through runtime emulation, so this case must remain compatible.
		const InitialTestResult withoutRenderPasses = MakeCompatibleCapabilities();
		Require( IsCompatible( withoutRenderPasses ), "A device without native render passes must remain compatible." );

		InitialTestResult withoutShaderModel = MakeCompatibleCapabilities();
		withoutShaderModel.shaderModel66.supported = false;
		Require( !IsCompatible( withoutShaderModel ), "Shader Model 6.6 must be required." );

		InitialTestResult withoutBindingTier = MakeCompatibleCapabilities();
		withoutBindingTier.resourceBindingTier3.supported = false;
		Require( !IsCompatible( withoutBindingTier ), "Resource Binding Tier 3 must be required." );

		InitialTestResult withoutFeatureLevel = MakeCompatibleCapabilities();
		withoutFeatureLevel.featureLevel12.supported = false;
		Require( !IsCompatible( withoutFeatureLevel ), "Feature level 12_0 must be required." );
	}
}
