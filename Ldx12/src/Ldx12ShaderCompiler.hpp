#pragma once

#include "Ldx12Internal.hpp"
#include "Ldx12/ShaderCompiler.hpp"

#include <dxcapi.h>

namespace ldx12
{
	struct CompiledShader final
	{
		ShaderFileWatcher::Files dependencies;
		std::function<void()> saveToDisk;
		ComPtr<ID3DBlob> d3dBlob_;
		ComPtr<IDxcBlob> dxcBlob_;

		[[nodiscard]] IUnknown* Blob() const noexcept
		{
			if( dxcBlob_ )
			{
				return dxcBlob_.Get();
			}

			return d3dBlob_.Get();
		}

		[[nodiscard]] D3D12_SHADER_BYTECODE Bytecode() const noexcept
		{
			if( dxcBlob_ != nullptr )
			{
				return { dxcBlob_->GetBufferPointer(), dxcBlob_->GetBufferSize() };
			}

			return { d3dBlob_->GetBufferPointer(), d3dBlob_->GetBufferSize() };
		}
	};

	DxcCreateInstanceProc LoadDxcCreateInstance();
	CompiledShader CompileShader( const ShaderStageSource& stage, const char* defaultProfile, std::string* diagnostics = nullptr );
	void ClearCompiledShaderCache() noexcept;
}
