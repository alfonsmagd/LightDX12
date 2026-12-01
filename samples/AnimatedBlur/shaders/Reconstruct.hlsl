#include "Ldx12_ConstantBuffers.hlsli"
#include "BlurSampling.hlsli"

struct ReconstructionConstants
{
	uint sourceIndex;
	uint destinationIndex;
	uint width;
	uint height;
	uint workingWidth;
	uint workingHeight;
	uint borderX;
	uint borderY;
};

float3 ReconstructionSamples( uint pixel, uint outputSize, uint inputSize, uint border )
{
	const float position = ( float( pixel ) + 0.5 ) * float( inputSize ) / float( outputSize );

	if( inputSize * 2 >= outputSize )
	{
		return float3( position + border, position + border, 0 );
	}

	const float sourcePixel = position - 0.5;
	const float basePixel = floor( sourcePixel );
	const float fraction = sourcePixel - basePixel;
	const float inverseFraction = 1.0 - fraction;
	const float firstWeight = inverseFraction * inverseFraction * inverseFraction / 6.0;
	const float secondWeight = ( 3.0 * fraction * fraction * fraction - 6.0 * fraction * fraction + 4.0 ) / 6.0;
	const float thirdWeight = ( -3.0 * fraction * fraction * fraction + 3.0 * fraction * fraction + 3.0 * fraction + 1.0 ) / 6.0;
	const float fourthWeight = fraction * fraction * fraction / 6.0;
	const float firstPairWeight = firstWeight + secondWeight;
	const float secondPairWeight = thirdWeight + fourthWeight;
	const float firstPosition = basePixel - 0.5 + secondWeight / firstPairWeight + border;
	const float secondPosition = basePixel + 1.5 + fourthWeight / secondPairWeight + border;

	// Positive cubic B-spline weights avoid ringing around HDR highlights.
	return float3( firstPosition, secondPosition, secondPairWeight );
}

[numthreads( 8, 8, 1 )]
void Reconstruct( uint3 thread : SV_DispatchThreadID )
{
	const ReconstructionConstants parameters = CB0.Load<ReconstructionConstants>();

	if( any( thread.xy >= uint2( parameters.width, parameters.height ) ) )
	{
		return;
	}

	Texture2D<float4> inputImage = ResourceDescriptorHeap[ parameters.sourceIndex ];
	RWTexture2D<float4> outputImage = ResourceDescriptorHeap[ parameters.destinationIndex ];
	const uint2 inputSize = uint2( parameters.workingWidth, parameters.workingHeight );
	const uint2 border = uint2( parameters.borderX, parameters.borderY );
	const uint2 writtenSize = inputSize + 2 * border;
	const float3 samplesX = ReconstructionSamples( thread.x, parameters.width, inputSize.x, border.x );
	const float3 samplesY = ReconstructionSamples( thread.y, parameters.height, inputSize.y, border.y );
	float4 top = ReadImage( inputImage, float2( samplesX.x, samplesY.x ), writtenSize );

	if( samplesX.z > 0.0 )
	{
		top = lerp( top, ReadImage( inputImage, float2( samplesX.y, samplesY.x ), writtenSize ), samplesX.z );
	}

	if( samplesY.z > 0.0 )
	{
		float4 bottom = ReadImage( inputImage, float2( samplesX.x, samplesY.y ), writtenSize );

		if( samplesX.z > 0.0 )
		{
			bottom = lerp( bottom, ReadImage( inputImage, float2( samplesX.y, samplesY.y ), writtenSize ), samplesX.z );
		}

		top = lerp( top, bottom, samplesY.z );
	}

	outputImage[ thread.xy ] = top;
}
