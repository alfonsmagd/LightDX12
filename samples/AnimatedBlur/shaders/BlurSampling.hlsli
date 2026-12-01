float4 ReadImage( Texture2D<float4> image, float2 pixelCenter, uint2 writtenSize )
{
	uint physicalWidth;
	uint physicalHeight;
	image.GetDimensions( physicalWidth, physicalHeight );

	// Only this rectangle was written; unused space in the reusable texture is never sampled.
	const float2 clampedCenter = clamp( pixelCenter, 0.5, float2( writtenSize ) - 0.5 );
	SamplerState linearClamp = SamplerDescriptorHeap[ 0 ];

	return image.SampleLevel( linearClamp, clampedCenter / float2( physicalWidth, physicalHeight ), 0 );
}

