#pragma once

#include "Ldx12/Ldx12Native.hpp"

#if defined( NEURAL_TEXTURE_LINALG )
	#include "ReconstructLinAlg.hpp"
#endif

namespace neural
{
	class LinAlgReconstruction
	{
	public:
		explicit LinAlgReconstruction( ID3D12Device* device )
		{
#if defined( NEURAL_TEXTURE_LINALG )
			D3D12_FEATURE_DATA_SHADER_MODEL shaderModel{ D3D_SHADER_MODEL_6_10 };
			if( FAILED( device->CheckFeatureSupport( D3D12_FEATURE_SHADER_MODEL, &shaderModel, sizeof( shaderModel ) ) ) ||
				shaderModel.HighestShaderModel < D3D_SHADER_MODEL_6_10 )
			{
				status_ = L"SM 6.10 unavailable";
				return;
			}

			D3D12_FEATURE_DATA_LINEAR_ALGEBRA_MATRIX_OPERATION_SUPPORT support{};
			support.OperationType = D3D12_LINEAR_ALGEBRA_OPERATION_TYPE_THREAD_VECTOR_MATRIX_MULTIPLY;
			support.ThreadVectorMatrixMultiply.VectorInputType = D3D12_LINEAR_ALGEBRA_DATATYPE_FLOAT16;
			support.ThreadVectorMatrixMultiply.MatrixInputType = D3D12_LINEAR_ALGEBRA_DATATYPE_FLOAT16;
			support.ThreadVectorMatrixMultiply.BiasInputType = D3D12_LINEAR_ALGEBRA_DATATYPE_NONE;
			support.ThreadVectorMatrixMultiply.VectorResultType = D3D12_LINEAR_ALGEBRA_DATATYPE_FLOAT16;

			if( FAILED( device->CheckFeatureSupport( D3D12_FEATURE_LINEAR_ALGEBRA_MATRIX_OPERATION_SUPPORT, &support, sizeof( support ) ) ) ||
				( support.ThreadVectorMatrixMultiply.SupportFlags & D3D12_LINEAR_ALGEBRA_MULTIPLICATION_SUPPORT_FLAG_SUPPORTED ) == 0 )
			{
				status_ = L"FP16 LinAlg unavailable";
				return;
			}

			// The native compute pass takes two raw GPU buffers directly.
			D3D12_ROOT_PARAMETER parameters[ 2 ]{};
			parameters[ 0 ].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
			parameters[ 1 ].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;

			D3D12_ROOT_SIGNATURE_DESC rootDesc{};
			rootDesc.NumParameters = 2;
			rootDesc.pParameters = parameters;
			Microsoft::WRL::ComPtr<ID3DBlob> rootBlob;

			if( FAILED( D3D12SerializeRootSignature( &rootDesc, D3D_ROOT_SIGNATURE_VERSION_1, rootBlob.GetAddressOf(), nullptr ) ) ||
				FAILED( device->CreateRootSignature( 0, rootBlob->GetBufferPointer(), rootBlob->GetBufferSize(), IID_PPV_ARGS( root_.GetAddressOf() ) ) ) )
			{
				status_ = L"LinAlg root signature unavailable";
				return;
			}

			D3D12_COMPUTE_PIPELINE_STATE_DESC pipelineDesc{};
			pipelineDesc.pRootSignature = root_.Get();
			pipelineDesc.CS = { neuralLinAlgBytecode, sizeof( neuralLinAlgBytecode ) };

			if( FAILED( device->CreateComputePipelineState( &pipelineDesc, IID_PPV_ARGS( pipeline_.GetAddressOf() ) ) ) )
			{
				status_ = L"LinAlg pipeline unavailable";
				return;
			}

			status_ = L"LinAlg active";
#else
			(void)device;
#endif
		}

		bool Available() const
		{
			return pipeline_.Get() != nullptr;
		}
		const wchar_t* Status() const
		{
			return status_;
		}

		void Bind( ID3D12GraphicsCommandList* commands, ID3D12Resource* weights, ID3D12Resource* output ) const
		{
			commands->SetComputeRootSignature( root_.Get() );
			commands->SetPipelineState( pipeline_.Get() );
			commands->SetComputeRootShaderResourceView( 0, weights->GetGPUVirtualAddress() );
			commands->SetComputeRootUnorderedAccessView( 1, output->GetGPUVirtualAddress() );
		}

	private:
		Microsoft::WRL::ComPtr<ID3D12RootSignature> root_;
		Microsoft::WRL::ComPtr<ID3D12PipelineState> pipeline_;
		const wchar_t* status_ = L"LinAlg SDK not configured";
	};
}
