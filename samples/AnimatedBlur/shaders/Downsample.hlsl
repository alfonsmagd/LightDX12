#include "Ldx12_ConstantBuffers.hlsli"
#include "BlurSampling.hlsli"

struct ReductionConstants
{
	uint sourceIndex;
	uint destinationIndex;
	uint width;
	uint height;
	uint sourceBorderX;
	uint sourceBorderY;
	uint destinationWidth;
	uint destinationHeight;
	uint destinationBorderX;
	uint destinationBorderY;
};

float2 SourceFootprint( uint pixel, uint outputSize, uint outputBorder, uint inputSize, uint inputBorder )
{
	const int contentPixel = int( pixel ) - int( outputBorder );

	// Preserve the original outermost pixels instead of averaging the interior into the border.
	if( contentPixel < 0 )
	{
		return float2( 0, 1 );
	}

	if( contentPixel >= int( outputSize ) )
	{
		const float end = float( inputSize + 2 * inputBorder );

		return float2( end - 1, end );
	}

	const float scale = float( inputSize ) / float( outputSize );

	return float2( contentPixel * scale, min( ( contentPixel + 1 ) * scale, float( inputSize ) ) ) + inputBorder;
}

float3 AreaSamples( float2 footprint )
{
	const float span = footprint.y - footprint.x;

	// A fused 4x reduction covers four complete source pixels with two bilinear samples.
	if( span > 3.0 )
	{
		return float3( footprint.x + 1.0, footprint.x + 3.0, 0.5 );
	}

	const float firstPixel = floor( footprint.x );
	const float firstWeight = min( footprint.y, firstPixel + 1.0 ) - footprint.x;
	const float secondWeight = max( 0.0, min( footprint.y, firstPixel + 2.0 ) - firstPixel - 1.0 );
	const float lastWeight = max( 0.0, footprint.y - firstPixel - 2.0 );
	const float firstPosition = firstPixel + 0.5 + secondWeight / ( firstWeight + secondWeight );

	// Fractional footprints integrate odd image sizes without dropping isolated bright pixels.
	return float3( firstPosition, firstPixel + 2.5, lastWeight / span );
}

[numthreads( 8, 8, 1 )]
void Downsample( uint3 thread : SV_DispatchThreadID )
{
	const ReductionConstants parameters = CB0.Load<ReductionConstants>();

	const uint2 sourceSize = uint2( parameters.width, parameters.height );
	const uint2 sourceBorder = uint2( parameters.sourceBorderX, parameters.sourceBorderY );
	const uint2 outputSize = uint2( parameters.destinationWidth, parameters.destinationHeight );
	const uint2 outputBorder = uint2( parameters.destinationBorderX, parameters.destinationBorderY );
	const uint2 writtenSize = outputSize + 2 * outputBorder;

	if( any( thread.xy >= writtenSize ) )
	{
		return;
	}

	Texture2D<float4> inputImage = ResourceDescriptorHeap[ parameters.sourceIndex ];
	RWTexture2D<float4> outputImage = ResourceDescriptorHeap[ parameters.destinationIndex ];
	const float2 footprintX = SourceFootprint( thread.x, outputSize.x, outputBorder.x, sourceSize.x, sourceBorder.x );
	const float2 footprintY = SourceFootprint( thread.y, outputSize.y, outputBorder.y, sourceSize.y, sourceBorder.y );
	const float3 samplesX = AreaSamples( footprintX );
	const float3 samplesY = AreaSamples( footprintY );
	const uint2 inputWrittenSize = sourceSize + 2 * sourceBorder;
	float4 top = ReadImage( inputImage, float2( samplesX.x, samplesY.x ), inputWrittenSize );

	if( samplesX.z > 0.0 )
	{
		top = lerp( top, ReadImage( inputImage, float2( samplesX.y, samplesY.x ), inputWrittenSize ), samplesX.z );
	}

	if( samplesY.z > 0.0 )
	{
		float4 bottom = ReadImage( inputImage, float2( samplesX.x, samplesY.y ), inputWrittenSize );

		if( samplesX.z > 0.0 )
		{
			bottom = lerp( bottom, ReadImage( inputImage, float2( samplesX.y, samplesY.y ), inputWrittenSize ), samplesX.z );
		}

		top = lerp( top, bottom, samplesY.z );
	}

	outputImage[ thread.xy ] = top;
}

