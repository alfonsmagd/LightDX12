#include "FogCommon.hlsli"

[numthreads( 8, 8, 1 )]
void CSMain( uint3 cell : SV_DispatchThreadID )
{
	const DensityConstants frame = CB0.Load<DensityConstants>();

	if( any( cell >= uint3( frame.gridSizeAndFar.xyz ) ) )
	{
		return;
	}

	const float2 screenUV = ( float2( cell.xy ) + 0.5 ) / frame.gridSizeAndFar.xy;
	const float viewDepth = SliceViewDepth( float( cell.z ) + 0.5, frame );
	const float3 ray = ViewRay( screenUV, frame );
	const float3 worldPosition = frame.cameraPosition.xyz + ray * viewDepth;

	float totalDensity = 0.0;

	[unroll]
	for( uint boxIndex = 0; boxIndex < 2; ++boxIndex )
	{
		const DensityBox box = frame.boxes[ boxIndex ];
		const bool inside = all( worldPosition >= box.minimumAndDensity.xyz ) && all( worldPosition <= box.maximum.xyz );

		if( inside )
		{
			totalDensity += box.minimumAndDensity.w;
		}
	}

	RWTexture3D<float> densityGrid = ResourceDescriptorHeap[ frame.densityUavIndex ];

	densityGrid[ cell ] = totalDensity;
}
