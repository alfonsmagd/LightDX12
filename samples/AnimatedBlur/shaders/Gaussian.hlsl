#include "Ldx12_ConstantBuffers.hlsli"
#include "BlurSampling.hlsli"

struct GaussianConstants
{
	uint sourceIndex;
	uint destinationIndex;
	uint width;
	uint height;
	float directionX;
	float directionY;
	float centerWeight;
	uint pairCount;
	float4 samplePairs[ 12 ];
};

[numthreads( 8, 8, 1 )]
void Gaussian( uint3 thread : SV_DispatchThreadID )
{
	const GaussianConstants parameters = CB0.Load<GaussianConstants>();

	if( any( thread.xy >= uint2( parameters.width, parameters.height ) ) )
	{
		return;
	}

	Texture2D<float4> inputImage = ResourceDescriptorHeap[ parameters.sourceIndex ];
	RWTexture2D<float4> outputImage = ResourceDescriptorHeap[ parameters.destinationIndex ];
	const float2 center = float2( thread.xy ) + 0.5;
	const uint2 writtenSize = uint2( parameters.width, parameters.height );
	float4 color = ReadImage( inputImage, center, writtenSize ) * parameters.centerWeight;

	[loop]
	for( uint pairIndex = 0; pairIndex < parameters.pairCount; ++pairIndex )
	{
		const float2 offset = float2( parameters.directionX, parameters.directionY ) * parameters.samplePairs[ pairIndex ].x;
		const float weight = parameters.samplePairs[ pairIndex ].y;
		const float4 left = ReadImage( inputImage, center - offset, writtenSize );
		const float4 right = ReadImage( inputImage, center + offset, writtenSize );

		color += ( left + right ) * weight;
	}

	outputImage[ thread.xy ] = color;
}
