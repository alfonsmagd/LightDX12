# Ldx12 technical reference

See the [README](../../README.md) for getting started and the [public header](../include/Ldx12/Ldx12.hpp) for API declarations.

## Shader cache and live editing

Pipeline creation checks memory first, then reads a compiled `.dxil` from `ShaderCache/v1` beside the executable. On a hit, Ldx12 restores the blob into memory. A missing or corrupt entry, edited source, or changed include causes a new compilation. The cache uses the source, entry point, profile and include directories. Each `.dxil.deps` stores a bytecode checksum and include modification times. The source files must be available to check for edits.

Set `ShaderStageSource::forceRecompile` to skip both caches and replace the saved bytecode on success. `HLSLLoader::ClearCache()` clears the in-memory cache and invalidates borrowed source pointers. Delete the application's `ShaderCache/v1` directory to clear the disk cache after closing it.

Call `CacheFolder()` on a render or compute descriptor to enable automatic reload. Give each stage a file name relative to the directory or an absolute path from `HLSLLoader::LoadStage`. Keep includes under the watched directory for automatic notifications.

```cpp
RenderPipelineDesc desc{};
desc.CacheFolder( "shaders" );
desc.vertexShader.sourceName = "Triangle.hlsl";
desc.vertexShader.entryPoint = "VSMain";
desc.fragmentShader.sourceName = "Triangle.hlsl";
desc.fragmentShader.entryPoint = "PSMain";

RenderPipelineState pipeline = device.CreateRenderPipeline( desc );
```

LDX12 shares a Windows notification handle across pipelines watching the same directory. It checks for saved changes when acquiring a command buffer with no other recordings active. Compilation runs synchronously. A successful replacement waits for pending GPU work, then swaps the PSO behind the existing handle. Errors go to the debugger and the last working pipeline stays active. If the first compilation fails, check `pipeline.Valid()` before drawing until a valid edit is saved.

[Example 30](../../samples/ReloadingShaderCache/main.cpp) watches the original [triangle shader](../../samples/ReloadingShaderCache/shaders/Triangle.hlsl).

## Command buffer lifetime

`AcquireCommandBuffer()` reserves a command buffer until it is submitted or discarded. Call `Discard()` when an acquired recording will not be submitted; this immediately returns its slot to the pool and drops its pending resource-state tracking. End an active render pass before submitting or discarding. A command-buffer reference is invalid after either operation.

## Pipeline color formats

Create the render-target texture first, then use its actual format when creating the pipeline. This keeps the texture as the source of truth.

```cpp
TextureDesc targetDesc{};
targetDesc.width = width;
targetDesc.height = height;
targetDesc.format = DXGI_FORMAT_R16G16B16A16_FLOAT;
targetDesc.usage = TextureUsage::RenderTarget;

TextureHandle target = device.CreateTexture( targetDesc );

RenderPipelineDesc pipelineDesc{};
pipelineDesc.color[ 0 ].format = device.GetTextureFormat( target );
```

For MRT, query every texture in framebuffer order:

```cpp
pipelineDesc.color[ 0 ].format = device.GetTextureFormat( albedo );
pipelineDesc.color[ 1 ].format = device.GetTextureFormat( normals );
pipelineDesc.color[ 2 ].format = device.GetTextureFormat( objectId );
```

When the D3D12 debug layer is enabled, binding a render pipeline reports debugger warnings if its color formats differ from the active framebuffer. `DXGI_FORMAT_UNKNOWN` also makes missing or additional color attachments visible through the same comparison. The warning does not interrupt command recording.

`color[0].format` defaults to `DXGI_FORMAT_R8G8B8A8_UNORM`. For a depth-only pipeline, set it to `DXGI_FORMAT_UNKNOWN`.

`RenderPipelineDesc::colorFormat` remains as a deprecated single-RTV compatibility fallback in `0.4.0`. Explicit `color[i].format` configuration takes precedence.

## Build options

Defaults for a fresh CMake configuration:

| Option | Top-level | As a subproject |
| --- | --- | --- |
| `LDX12_BUILD_APP` | `ON` | `OFF` |
| `LDX12_BUILD_EXAMPLES` | `ON` | `OFF` |
| `LDX12_BUILD_TESTS` | `ON` | `OFF` |
| `LDX12_BUILD_UTILS` | `OFF` | `OFF` |
| `LDX12_BUILD_THIRD_PARTY` | `ON` | `OFF` |
| `LDX12_INSTALL` | `ON` | `OFF` |

Examples also build Utils and ImGui support. Set `LDX12_BUILD_UTILS=ON` to include Utils in the installed package. `LDX12_BUILD_THIRD_PARTY=OFF` omits cgltf, the glTF loader and related samples/tests; it does not disable ImGui.

`LDX12_BUILD_DESKTOP_RETRO_OVERLAY` independently controls the desktop overlay and defaults to the value of `LDX12_BUILD_EXAMPLES`.

See [CMake organization](../../cmake/README.md) for target layout.

## Capacities

These are Ldx12 software capacities, not resources allocated immediately by the GPU.

Resource storage is a fixed contiguous array sized at compile time. Select one profile for both the library and its consumers:

| Profile define | Buffers + textures | Shared CBV/SRV/UAV | RTV | DSV | Tracked buffers/textures per command buffer |
| --- | ---: | ---: | ---: | ---: | ---: |
| `LDX12_SMALL_RESOURCES` | 256 | 256 | 16 | 4 | 16 per type |
| `LDX12_MEDIUM_RESOURCES` | 1,024 | 1,024 | 32 | 8 | 64 per type |
| `LDX12_HIGH_RESOURCES` (default) | 4,096 | 4,096 | 64 | 12 | 256 per type |

With CMake, configure `-DLDX12_RESOURCE_PROFILE=SMALL`, `MEDIUM` or `HIGH`. The `Ldx12::Ldx12` target propagates the selected define, including installed packages. For manual builds, use the same profile define in every library and application translation unit. Selecting more than one profile is a compilation error.

CBV, SRV and UAV descriptors share one heap. Index 0 is invalid, indices 1-25 are predefined and the dynamic portion starts at index 26: 230 slots for SMALL, 998 for MEDIUM and 4,070 for HIGH. `ContextDesc` can reduce heap capacities, but cannot exceed the compiled profile.

Buffers and textures share the resource limit. Imported textures and swapchain backbuffers also count. A sampled render target uses one resource slot, one SRV and one RTV; descriptor limits count all allocated views, including views retained for deferred GPU cleanup. All CPU resource and descriptor bookkeeping arrays have static storage; there are no resource pages.

The following maxima describe the default HIGH profile:

| API capacity | Maximum |
| --- | ---: |
| Live buffers and textures | 4,096 resources combined |
| Live swapchains | 16 swapchains |
| Backbuffers per swapchain | 2-3 backbuffers |
| Color attachments per render pass | 8 attachments |
| Vertex input elements per pipeline | 16 elements |
| Acquired command buffers awaiting submission | 64 command buffers |
| Command buffers per submission batch | 4 command buffers |
| Texture states tracked per command buffer | 256 textures |
| Push constants | 62 × 32-bit values (248 bytes) |

The predefined descriptor positions are conveniences, not resource limits. Applications can use five CBV, five SRV and three UAV predefined positions; other resources receive dynamic descriptor indices.

Engine slots 6 and 7 are named `EngineRingBuffer0` and `EngineRingBuffer1`. Slots 8-10 remain `EngineObject`, `EngineMaterial` and `EngineLighting`. These names identify fixed descriptor positions; they do not create buffers automatically.

The root signature uses all 64 DWORDs: 62 application constants at `b0`, the existing indirect draw index at `b1`, and one reserved constant at `b2`. The `b2` value packs the ring 0 byte offset in its low 16 bits and the ring 1 byte offset in its high 16 bits. Both offsets are initialized to zero for graphics and compute when a command buffer is acquired. `CmdPushConstants` only writes `b0` and cannot overwrite the reserved offsets.

## Platform and scope

### Migrating to 0.5.0

- Both `CommandBuffer::SetConstantBuffer` overloads forward to `RenderDevice` in 0.5.0 and emit a deprecation warning. They are scheduled for removal in a future release.
- Replace `commands.SetConstantBuffer(data, ringIndex)` with `device.SetConstantBuffer(commands, data, ringIndex)`. For raw bytes, use `device.SetConstantBuffer(commands, data, sizeBytes, ringIndex)`.

### Migrating to 0.4.0

- Rebuild applications and shaders against the same version and resource profile. Buffers and textures now share the profile's resource capacity.
- Application push constants at `b0` are limited to 62 DWORDs (248 bytes). `b1` is reserved for indirect drawing and `b2` for constant-buffer ring offsets.
- `SetConstantBuffer` copies data into a GPU-safe ring allocation. Include `Ldx12_ConstantBuffers.hlsli` to read it through `CB0.Load<T>()` and `CB1.Load<T>()`.
- CMake installations and NuGet packages place the HLSL headers in `include/Ldx12/shaders` and `build/native/include/Ldx12/shaders`, respectively. Add that directory to `ShaderStageSource::includeDirectories` when compiling consumer shaders.
- Buffer-descriptor preconditions use assertions; callers must satisfy them in Release builds as well. Resource creation and capacity failures retain their runtime errors.
- Software adapters, including WARP, are unsupported. Initialization requires a compatible hardware adapter.

Initialization requires a D3D12 device supporting feature level 12_0, Shader Model 6.6 and Resource Binding Tier 3. `ContextDesc::minimumFeatureLevel` is passed directly to device creation and defaults to `D3D_FEATURE_LEVEL_12_0`.

### GPU selection and capability checks

Use `InitialTestReport(contextDesc)` to check GPU compatibility before initializing Ldx12. It creates a temporary D3D12 device for each candidate as needed, prints the report to stdout and debugger output, and returns an `InitialTestResult` with adapter details and capability flags. The `InitialTestReport(report, contextDesc)` overload fills a `std::string` and returns the compatibility result for applications that display their own report.

Use `AdapterCompatibilityReport(report)` to list every DXGI adapter in explicit-index order, including excluded software adapters. It probes each hardware adapter, fills the text and summarizes the indices in each category. Its return value means at least one adapter met the requirements, not that a `DeviceManager` was initialized. `Compatibility.exe` uses this report before attempting real startup.

Use `DeviceManager::Initialize(contextDesc)` to select and create a compatible device, then `GetDeviceProperties()` to inspect its name, LUID, memory and Shader Model.

```cpp
ContextDesc contextDesc{};
contextDesc.adapterIndex = 1;

DeviceManager& manager = DeviceManager::Initialize( contextDesc );
const DeviceProperties& properties = manager.GetDeviceProperties();

std::cout << properties.adapterName << '\n';
```

The selection defaults can be changed in `Ldx12_Defines.hpp`, or overridden with compiler defines shared by the library and every consumer:

```cpp
#define LDX12_PREFERRED_GPU_VENDOR LDX12_GPU_VENDOR_NVIDIA
#define LDX12_PREFERRED_GPU_INDEX UINT32_MAX
```

Use `LDX12_GPU_VENDOR_DEFAULT` (no brand preference), `LDX12_GPU_VENDOR_NVIDIA` or `LDX12_GPU_VENDOR_AMD`. With `UINT32_MAX` as the index, a vendor preference selects the first compatible GPU from that vendor. If none is available, selection falls back to the first compatible hardware adapter in DXGI's unspecified order.

To choose a specific GPU when several are installed, use its index from `Compatibility.exe` or `AdapterCompatibilityReport`. It is the index from `EnumAdapterByGpuPreference` with `DXGI_GPU_PREFERENCE_UNSPECIFIED` (for example `1u`). The index takes priority over the vendor flag. If that adapter is unavailable or incompatible, selection falls back to the first compatible hardware adapter in the same DXGI order. The index is global, not relative to a vendor's filtered list.

`ContextDesc::preferredAdapterVendor` and `ContextDesc::adapterIndex` use these defines as defaults and can also be assigned at runtime. With no vendor or index preference, `preferHighPerformanceAdapter` controls whether automatic selection follows DXGI's high-performance order (default) or unspecified order.

The standalone probe and device initialization use the same adapter selection order and capability evaluation. If every candidate fails, initialization throws `std::runtime_error` with the first recorded rejection reason or a generic compatibility message when no candidate was found. Indices may change after hardware changes, so enumerate again instead of persisting them across runs. `GetDeviceProperties().adapterLuid` identifies the selected adapter in the current Windows session.

Software adapters are always excluded, including when explicitly selected by index. WARP is not supported. If no compatible hardware adapter is available, initialization throws.

`IsCompatible(result)` evaluates the three required capabilities. `RenderDevice::BindlessSupported()` can also query Resource Binding Tier 3 on the initialized device.

Render-pass capability is informational for adapter compatibility. With Tier 1 or higher, `CmdBeginRendering()` and `CmdEndRendering()` record native D3D12 render-pass commands. On Tier 0 devices, or when the tier query fails, Ldx12 uses `OMSetRenderTargets()` and explicit color, depth and stencil clears. The same `RenderPass` and `Framebuffer` API applies on both paths. `DontCare` leaves attachment contents unspecified at the corresponding beginning or end of the pass.

- Swapchains use Win32 `HWND`.
- Compute and graphics use the graphics queue; there is no dedicated compute queue.
- Binding is bindless-only; traditional per-draw descriptor tables are not provided.
- Ray tracing, mesh shaders and amplification shaders are not provided.
- Texture data can be supplied at creation; the public API does not yet expose runtime CPU texture updates.

For native interoperability, include `Ldx12Native.hpp` and use `GetNative()`. Returned native pointers are borrowed. `device.GetNative().GetCommandList(commands)` exposes the D3D12 command list of an acquired `CommandBuffer`. Applications can bind their render targets through that list and record draws with `commands.CmdDraw()` or `commands.CmdDrawIndexed()`. The caller is responsible for setting the appropriate graphics state and maintaining resource states consistent with Ldx12's tracking.

## glTF examples

[18_GltfScene](../../samples/GltfScene) and [19_DrawIndirectGltf](../../samples/DrawIndirectGltf) share loading and material support through `GltfSampleCommon`.

The first issues a `CmdDrawIndexed` per primitive. The second packs geometry into shared buffers and submits it through `CmdDrawIndexedIndirect`.

## Desktop retro overlay

[DesktopRetroOverlay](../../samples/thirdParty/DesktopRetroOverlay) contains separate capture, effect-rendering and control modules. Capture uses D3D11 and Windows Graphics Capture; effects run through Ldx12/D3D12.

Enable `LDX12_BUILD_DESKTOP_RETRO_OVERLAY` and build the `DesktopRetroOverlay` target. Presets include CRTV, amber, green, PS2 Clean and NewPixie.
