#include "FogCommon.hlsli"

struct ObjectConstants
{
	row_major float4x4 model;
	float4 diffuseColor;
};

struct GeometryVertexOutput
{
	float4 position : SV_Position;
	float3 worldPosition : TEXCOORD0;
};

GeometryVertexOutput VSGeometry( float3 localPosition : POSITION )
{
	const DensityConstants frame = CB0.Load<DensityConstants>();
	const ObjectConstants object = CB1.Load<ObjectConstants>();
	const float3 worldPosition = mul( float4( localPosition, 1.0 ), object.model ).xyz;

	GeometryVertexOutput output;
	output.position = mul( float4( worldPosition, 1.0 ), frame.viewProjection );
	output.worldPosition = worldPosition;

	return output;
}

float4 PSPlane( GeometryVertexOutput input ) : SV_Target0
{
	const float2 tile = floor( input.worldPosition.xz );
	const float checker = frac( ( tile.x + tile.y ) * 0.5 ) * 2.0;
	const float gray = lerp( 0.23, 0.37, checker );

	return float4( gray, gray, gray, 1.0 );
}

float4 PSDiffuse() : SV_Target0
{
	const ObjectConstants object = CB1.Load<ObjectConstants>();

	return object.diffuseColor;
}

struct VertexOutput
{
	float4 position : SV_Position;
	float2 screenUV : TEXCOORD0;
};

VertexOutput VSMain( uint vertexId : SV_VertexID )
{
	const float2 screenUV = float2( ( vertexId << 1 ) & 2, vertexId & 2 );

	VertexOutput output;
	output.position = float4( screenUV * float2( 2.0, -2.0 ) + float2( -1.0, 1.0 ), 0.0, 1.0 );
	output.screenUV = screenUV;

	return output;
}

float4 PSMain( VertexOutput input ) : SV_Target0
{
	const DensityConstants frame = CB0.Load<DensityConstants>();
	const uint2 gridSize = uint2( frame.gridSizeAndFar.xy );
	const uint2 cellXY = min( uint2( input.screenUV * gridSize ), gridSize - 1 );
	Texture3D<float> densityGrid = ResourceDescriptorHeap[ frame.densitySrvIndex ];
	const float density = densityGrid.Load( int4( cellXY, frame.selectedSlice, 0 ) );

	return float4( density, density, density, 1.0 );
}
