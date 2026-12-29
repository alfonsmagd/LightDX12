#pragma once

#include "Ldx12ShaderCompiler.hpp"
#include "Ldx12/HLSLLoader.hpp"

namespace ldx12
{
	template<typename Desc, typename Pipeline>
	struct WatchedPipeline final
	{
		Desc desc;
		std::array<DXGI_FORMAT, ourMaxColorAttachments> colorFormats{};
		ComPtr<IUnknown> vertexBlob;
		ComPtr<IUnknown> fragmentBlob;
		ComPtr<IUnknown> computeBlob;
		std::array<std::string, 2> entries;
		std::array<std::string, 2> profiles;

		std::atomic<ID3D12PipelineState*> published{ nullptr };
		// Recorded lists can still reference earlier versions until the pipeline is released.
		std::list<ComPtr<ID3D12PipelineState>> versions;
		ShaderCompiler compiler;
		ShaderFileWatcher::Id subscription = 0;
		ShaderFileWatcher::Files sources;
		ShaderFileWatcher::Files watchedFiles;

		~WatchedPipeline()
		{
			ShaderFileWatcher::Unsubscribe( subscription );
		}

		explicit WatchedPipeline( const Desc& settings )
			: desc( settings ),
			  compiler( settings.shaderDirectory )
		{
			if constexpr( std::is_same_v<Desc, RenderPipelineDesc> )
			{
				KeepStage( desc.vertexShader, 0 );
				KeepStage( desc.fragmentShader, 1 );
			}
			else
			{
				KeepStage( desc.computeShader, 0 );
			}
		}

		void KeepStage( ShaderStageSource& stage, size_t index )
		{
			if( stage.sourceName.empty() )
			{
				throw std::invalid_argument( "CacheFolder requires file-backed shader stages." );
			}

			sources.insert( HLSLLoader::ResolvePath( desc.shaderDirectory ) / stage.sourceName );
			entries[ index ] = stage.entryPoint ? stage.entryPoint : "main";
			stage.entryPoint = entries[ index ].c_str();
			stage.source = nullptr;
			if( stage.profile )
			{
				profiles[ index ] = stage.profile;
				stage.profile = profiles[ index ].c_str();
			}
		}

		void Start( RenderDevice& device, Pipeline& pipeline )
		{
			if( subscription )
			{
				return;
			}

			watchedFiles = sources;
			pipeline.pipelineState_.replacement = &published;
			Update( device );
			if constexpr( std::is_same_v<Desc, RenderPipelineDesc> )
			{
				pipeline.topology_ = desc.topology;
				pipeline.colorFormats_ = colorFormats;
			}

			subscription = ShaderFileWatcher::Subscribe( [ this, &device ] { Update( device ); } );
			ShaderFileWatcher::UpdateFiles( subscription, watchedFiles );
		}

		void Update( RenderDevice& device )
		{
			std::string error;
			Pipeline candidate;
			CompiledShader vertex;
			CompiledShader fragment;
			CompiledShader compute;
			ShaderFileWatcher::Files files = sources;

			if constexpr( std::is_same_v<Desc, RenderPipelineDesc> )
			{
				vertex = compiler.CompileStage( desc.vertexShader, "vs_6_6", error );
				if( !vertex.Blob() )
				{
					OutputDebugStringA( error.c_str() );
					return;
				}

				fragment = compiler.CompileStage( desc.fragmentShader, "ps_6_6", error );
				if( !fragment.Blob() )
				{
					OutputDebugStringA( error.c_str() );
					return;
				}

				if( vertex.Blob() == vertexBlob.Get() && fragment.Blob() == fragmentBlob.Get() )
				{
					return;
				}

				files.insert( vertex.dependencies.begin(), vertex.dependencies.end() );
				files.insert( fragment.dependencies.begin(), fragment.dependencies.end() );
				candidate = device.CreateRenderPipeline( desc, vertex.Bytecode(), fragment.Bytecode(), error );
			}
			else
			{
				compute = compiler.CompileStage( desc.computeShader, "cs_6_6", error );
				if( !compute.Blob() )
				{
					OutputDebugStringA( error.c_str() );
					return;
				}

				if( compute.Blob() == computeBlob.Get() )
				{
					return;
				}

				files.insert( compute.dependencies.begin(), compute.dependencies.end() );
				candidate = device.CreateComputePipeline( compute.Bytecode(), error );
			}

			if( !candidate.Valid() )
			{
				OutputDebugStringA( error.c_str() );
				return;
			}

			if constexpr( std::is_same_v<Desc, RenderPipelineDesc> )
			{
				colorFormats = candidate.colorFormats_;
			}

			versions.push_back( std::move( candidate.pipelineState_.native ) );
			published.store( versions.back().Get() );

			vertexBlob = vertex.Blob();
			fragmentBlob = fragment.Blob();
			computeBlob = compute.Blob();

			if( files != watchedFiles )
			{
				watchedFiles = std::move( files );
				if( subscription )
				{
					ShaderFileWatcher::UpdateFiles( subscription, watchedFiles );
				}
			}

			if( vertex.saveToDisk )
			{
				vertex.saveToDisk();
			}

			if( fragment.saveToDisk )
			{
				fragment.saveToDisk();
			}

			if( compute.saveToDisk )
			{
				compute.saveToDisk();
			}
		}
	};
}
