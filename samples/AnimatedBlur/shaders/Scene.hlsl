#include "Ldx12_ConstantBuffers.hlsli"

struct SceneConstants
{
	uint sourceIndex;
	uint photographIndex;
	uint width;
	uint height;
	uint blurredIndex;
	uint originalDisplayIndex;
	uint blurredDisplayIndex;
	uint pattern;
	float rotation;
	float highlightIntensity;
	float exposure;
	float padding;
};

float CircleCoverage( float2 position, float2 center, float radius, float pixelSize )
{
	return saturate( ( radius - length( position - center ) ) / pixelSize + 0.5 );
}

[numthreads( 8, 8, 1 )]
void GenerateSource( uint3 thread : SV_DispatchThreadID )
{
	const SceneConstants parameters = CB0.Load<SceneConstants>();

	if( any( thread.xy >= uint2( parameters.width, parameters.height ) ) )
	{
		return;
	}

	const float aspect = float( parameters.width ) / float( parameters.height );
	const float2 uv = ( float2( thread.xy ) + 0.5 ) / float2( parameters.width, parameters.height );
	const float2 centered = ( uv - 0.5 ) * float2( aspect, 1.0 );
	const float cosine = cos( parameters.rotation );
	const float sine = sin( parameters.rotation );
	const float2 position = float2( cosine * centered.x - sine * centered.y, sine * centered.x + cosine * centered.y );
	const float pixelSize = 1.0 / float( parameters.height );
	float3 color = float3( 0.012, 0.019, 0.035 );

	if( parameters.pattern == 0 )
	{
		const float grid = step( 0.97, frac( position.x * 12.0 ) ) + step( 0.97, frac( position.y * 12.0 ) );
		color += grid * float3( 0.02, 0.03, 0.045 );
		color += CircleCoverage( position, float2( -0.28, 0.02 ), 0.17, pixelSize ) * float3( 0.04, 1.7, 2.8 );

		const float2 rectangle = abs( position - float2( 0.22, 0.02 ) ) - float2( 0.12, 0.18 );
		const float rectangleCoverage = saturate( -max( rectangle.x, rectangle.y ) / pixelSize + 0.5 );

		color += rectangleCoverage * float3( 3.0, 0.15, 0.36 );
		color += CircleCoverage( position, float2( -0.06, -0.28 ), 0.008, pixelSize ) * parameters.highlightIntensity;
		color += CircleCoverage( position, float2( 0.53, 0.24 ), 0.022, pixelSize ) * parameters.highlightIntensity * float3( 0.1, 0.065, 0.015 );
	}
	else if( parameters.pattern == 1 )
	{
		const float2 cell = floor( ( position + 1.0 ) * 64.0 );
		const float checker = fmod( cell.x + cell.y, 2.0 );
		color = lerp( float3( 0.015, 0.03, 0.06 ), float3( 0.55, 0.8, 1.0 ), checker );
		color += CircleCoverage( position, float2( 0, 0 ), 0.22, pixelSize ) * float3( 1.6, 0.06, 0.12 );
	}
	else if( parameters.pattern == 2 )
	{
		const bool edge = uv.x < 0.035 || uv.x > 0.965 || uv.y < 0.035 || uv.y > 0.965;
		color = edge ? float3( 0.1, 0.25, 0.4 ) : float3( 0, 0, 0 );
		color += CircleCoverage( position, float2( 0, 0 ), 0.04, pixelSize ) * parameters.highlightIntensity;
	}
	else
	{
		Texture2D<float4> photograph = ResourceDescriptorHeap[ parameters.photographIndex ];
		SamplerState linearClamp = SamplerDescriptorHeap[ 0 ];
		uint imageWidth;
		uint imageHeight;
		photograph.GetDimensions( imageWidth, imageHeight );
		const float imageAspect = float( imageWidth ) / float( imageHeight );
		const float2 fittedSize = imageAspect > aspect ? float2( aspect, aspect / imageAspect ) : float2( imageAspect, 1.0 );
		const float2 imageUv = position / fittedSize + 0.5;

		color = 0;

		if( all( imageUv >= 0.0 ) && all( imageUv <= 1.0 ) )
		{
			color = photograph.SampleLevel( linearClamp, imageUv, 0 ).rgb;
		}
	}

	RWTexture2D<float4> source = ResourceDescriptorHeap[ parameters.sourceIndex ];

	source[ thread.xy ] = float4( color, 1 );
}

float3 DisplayColor( float3 linearColor, float exposure )
{
	const float3 mapped = 1.0 - exp2( -max( linearColor, 0.0 ) * exp2( exposure ) );
	const float3 low = 12.92 * mapped;
	const float3 high = 1.055 * pow( mapped, 1.0 / 2.4 ) - 0.055;

	return float3( mapped.x <= 0.0031308 ? low.x : high.x,
		mapped.y <= 0.0031308 ? low.y : high.y,
		mapped.z <= 0.0031308 ? low.z : high.z );
}

[numthreads( 8, 8, 1 )]
void PrepareDisplay( uint3 thread : SV_DispatchThreadID )
{
	const SceneConstants parameters = CB0.Load<SceneConstants>();

	if( any( thread.xy >= uint2( parameters.width, parameters.height ) ) )
	{
		return;
	}

	Texture2D<float4> source = ResourceDescriptorHeap[ parameters.sourceIndex ];
	Texture2D<float4> blurred = ResourceDescriptorHeap[ parameters.blurredIndex ];
	RWTexture2D<float4> originalDisplay = ResourceDescriptorHeap[ parameters.originalDisplayIndex ];
	RWTexture2D<float4> blurredDisplay = ResourceDescriptorHeap[ parameters.blurredDisplayIndex ];

	originalDisplay[ thread.xy ] = float4( DisplayColor( source.Load( int3( thread.xy, 0 ) ).rgb, parameters.exposure ), 1 );
	blurredDisplay[ thread.xy ] = float4( DisplayColor( blurred.Load( int3( thread.xy, 0 ) ).rgb, parameters.exposure ), 1 );
}
