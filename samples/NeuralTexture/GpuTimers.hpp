#pragma once

#include "Ldx12/Ldx12Native.hpp"
#include "Network.hpp"

#include <stdexcept>

namespace neural
{
	struct GpuMeasurements
	{
		double trainingMs = 0.0;
		double scalarMs = 0.0;
		double linAlgMs = 0.0;
		double scalarMse = 0.0;
		double linAlgMse = 0.0;
	};

	class GpuTimers
	{
	public:
		enum Timestamp : uint32_t
		{
			TrainingStart,
			TrainingEnd,
			ScalarStart,
			ScalarEnd,
			LinAlgStart,
			LinAlgEnd,
			TimestampCount
		};

		explicit GpuTimers( const ldx12::D3D12Native& native )
		{
			D3D12_QUERY_HEAP_DESC queryDesc{};
			queryDesc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
			queryDesc.Count = TimestampCount;

			D3D12_HEAP_PROPERTIES heap{};
			heap.Type = D3D12_HEAP_TYPE_READBACK;
			heap.CreationNodeMask = 1;
			heap.VisibleNodeMask = 1;

			D3D12_RESOURCE_DESC buffer{};
			buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
			buffer.Width = timestampBytes + 2 * reconstructionBytes;
			buffer.Height = 1;
			buffer.DepthOrArraySize = 1;
			buffer.MipLevels = 1;
			buffer.SampleDesc.Count = 1;
			buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

			ID3D12Device* device = native.GetDevice();
			if( FAILED( native.GetCommandQueue()->GetTimestampFrequency( &frequency_ ) ) ||
				FAILED( device->CreateQueryHeap( &queryDesc, IID_PPV_ARGS( heap_.GetAddressOf() ) ) ) ||
				FAILED( device->CreateCommittedResource( &heap,
					D3D12_HEAP_FLAG_NONE,
					&buffer,
					D3D12_RESOURCE_STATE_COPY_DEST,
					nullptr,
					IID_PPV_ARGS( readback_.GetAddressOf() ) ) ) )
			{
				throw std::runtime_error( "Could not initialize GPU measurements." );
			}
		}

		void Mark( ID3D12GraphicsCommandList* commands, Timestamp timestamp ) const
		{
			commands->EndQuery( heap_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, timestamp );
		}

		void Resolve( ID3D12GraphicsCommandList* commands, ID3D12Resource* scalar, ID3D12Resource* linAlg ) const
		{
			const UINT queryCount = linAlg ? TimestampCount : ScalarEnd + 1;
			commands->ResolveQueryData( heap_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0, queryCount, readback_.Get(), 0 );
			commands->CopyBufferRegion( readback_.Get(), timestampBytes, scalar, 0, reconstructionBytes );
			if( linAlg )
			{
				commands->CopyBufferRegion( readback_.Get(), timestampBytes + reconstructionBytes, linAlg, 0, reconstructionBytes );
			}
		}

		GpuMeasurements Read( const TargetPixels& target, bool hasLinAlg ) const
		{
			// The caller waits for the submission before reading timestamps or pixels.
			const D3D12_RANGE readRange{ 0, timestampBytes + ( hasLinAlg ? 2 : 1 ) * reconstructionBytes };
			void* data = nullptr;

			if( FAILED( readback_->Map( 0, &readRange, &data ) ) )
			{
				throw std::runtime_error( "Could not read GPU measurements." );
			}

			const auto* timestamps = static_cast<const uint64_t*>( data );
			const auto* bytes = static_cast<const std::byte*>( data );
			const auto* scalar = reinterpret_cast<const float*>( bytes + timestampBytes );
			const auto* linAlg = reinterpret_cast<const float*>( bytes + timestampBytes + reconstructionBytes );
			const double millisecondsPerTick = 1000.0 / double( frequency_ );

			GpuMeasurements measurements{};
			measurements.trainingMs = double( timestamps[ TrainingEnd ] - timestamps[ TrainingStart ] ) * millisecondsPerTick;
			measurements.scalarMs = double( timestamps[ ScalarEnd ] - timestamps[ ScalarStart ] ) * millisecondsPerTick;
			measurements.scalarMse = MeasureError( target, scalar );
			if( hasLinAlg )
			{
				measurements.linAlgMs = double( timestamps[ LinAlgEnd ] - timestamps[ LinAlgStart ] ) * millisecondsPerTick;
				measurements.linAlgMse = MeasureError( target, linAlg );
			}

			const D3D12_RANGE writtenRange{ 0, 0 };
			readback_->Unmap( 0, &writtenRange );
			return measurements;
		}

	private:
		static double MeasureError( const TargetPixels& target, const float* prediction )
		{
			double sum = 0.0;
			for( uint32_t pixel = 0; pixel < pixelCount; ++pixel )
			{
				for( uint32_t channel = 0; channel < colorChannels; ++channel )
				{
					const double difference = double( target[ pixel ][ channel ] ) / 255.0 - prediction[ 4 * pixel + channel ];
					sum += difference * difference;
				}
			}

			return sum / ( pixelCount * colorChannels );
		}

		static constexpr size_t timestampBytes = TimestampCount * sizeof( uint64_t );
		Microsoft::WRL::ComPtr<ID3D12QueryHeap> heap_;
		Microsoft::WRL::ComPtr<ID3D12Resource> readback_;
		UINT64 frequency_ = 0;
	};
}
