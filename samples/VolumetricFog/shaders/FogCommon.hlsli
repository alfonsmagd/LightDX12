#ifndef FOG_COMMON_HLSLI
#define FOG_COMMON_HLSLI

#include "Ldx12_ConstantBuffers.hlsli"

struct DensityBox
{
	float4 minimumAndDensity;
	float4 maximum;
};

struct DensityConstants
{
	row_major float4x4 viewProjection;
	row_major float4x4 inverseViewProjection;
	float4 cameraPosition;
	float4 cameraForwardAndNear;
	float4 gridSizeAndFar;
	DensityBox boxes[ 2 ];
	uint densitySrvIndex;
	uint densityUavIndex;
	uint selectedSlice;
	uint padding;
};

float SliceViewDepth( float slice, DensityConstants frame )
{
	const float nearDistance = frame.cameraForwardAndNear.w;
	const float farDistance = frame.gridSizeAndFar.w;
	const float sliceFraction = slice / frame.gridSizeAndFar.z;

	return nearDistance * pow( farDistance / nearDistance, sliceFraction );
}

// Advancing by one unit along this vector advances by one unit of camera-view Z.
float3 ViewRay( float2 screenUV, DensityConstants frame )
{
	const float2 ndcXY = float2( screenUV.x * 2.0 - 1.0, 1.0 - screenUV.y * 2.0 );
	const float4 worldFar = mul( float4( ndcXY, 1.0, 1.0 ), frame.inverseViewProjection );
	const float3 ray = worldFar.xyz / worldFar.w - frame.cameraPosition.xyz;
	const float forwardComponent = dot( ray, frame.cameraForwardAndNear.xyz );

	return ray / max( forwardComponent, 0.0001 );
}

#endif
