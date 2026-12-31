<p align="center">
  <img src="nuget/Ldx12Banner.png" alt="Ldx12 — DirectX 12" width="760">
</p>

# Ldx12

**Prototype Direct3D 12 bindless renderers quickly with a modern, lightweight API and low overhead.**

Ldx12 is a C++20 static library that removes repetitive Direct3D 12 setup while keeping rendering explicit. It follows modern design patterns through bindless resources, typed generational handles, reusable command buffers and GPU-safe deferred destruction.

Its philosophy is conceptually inspired by [lightweightvk](https://github.com/corporateshark/lightweightvk): a small, modern and bindless-oriented graphics API. Ldx12 applies that spirit to Direct3D 12 through an independent design and implementation.

It is intended for graphics experiments, tools and renderer prototypes—not as a full game engine.

## First run: check your GPU

1. Run `Compatibility.exe` with no arguments. From a GitHub Release, download it from the release assets when available. If building from source, run `GenerateSolution.bat`, open `build\Ldx12.sln`, and build `00_Compatibility`.
2. Read the console report. It lists every DXGI adapter, summarizes the compatible, incompatible and excluded indices, and prints `Active GPU` after attempting to initialize Ldx12. When you open the executable directly, press Enter to close the console after reading it.
3. If startup succeeds, run `01_Triangle`, the first rendering sample. No GPU configuration file is required.

### GPU FAQ

**What if my PC has several GPUs?**

By default, Ldx12 tries hardware adapters in DXGI's high-performance order, with no brand preference. The requirements are feature level 12_0, Shader Model 6.6 and Resource Binding Tier 3. Software adapters such as WARP are listed but excluded.

**How do I choose AMD or a specific card?**

Set the preference in your application's `ContextDesc` before `DeviceManager::Initialize`. To request AMD by brand, set `preferredAdapterVendor = LDX12_GPU_VENDOR_AMD` and `adapterIndex = UINT32_MAX`. To choose a specific card, use its number from `Compatibility.exe`, for example `contextDesc.adapterIndex = 3`. The index is global, not the position within a brand, and takes priority over the brand preference. Recheck the list rather than saving indices permanently. `Compatibility.exe` itself does not accept selection arguments.

**How do I tell two identical GPUs apart or confirm which one was used?**

Compare the LUID on the `Active GPU` line with the LUID beside each numbered adapter. In your own application, print the actual name after initialization with `std::printf( "Active GPU: %s\n", manager.GetDeviceProperties().adapterName );`. This requires `<cstdio>`. Use the LUID as well if the names are identical.

**What if the requested GPU cannot be used, or there is no active GPU?**

An unavailable or incompatible preference falls back to another compatible hardware adapter if available. A compatible adapter does not guarantee full startup: Ldx12 also needs `dxcompiler.dll` and `dxil.dll`, for example from the x64 Windows SDK. If startup fails, the executable reports the error and shows `Active GPU: none`.

For the API details, see [GPU selection and capability checks](Ldx12/docs/REFERENCE.md#gpu-selection-and-capability-checks).

## Migrating to 0.5.0

Run [00 Compatibility](samples/Compatibility/main.cpp) to identify the adapter before migrating. To keep the previous NVIDIA preference, set `contextDesc.preferredAdapterVendor = LDX12_GPU_VENDOR_NVIDIA;` before initialization. Use `ldx12::AdapterCompatibilityReport( report )` with a `std::string report` to inspect adapters before creating the device.

Move constant buffer uploads to the render device. Pass the command buffer as the first argument and keep the same ring index.

| Previous call | 0.5.0 call |
| --- | --- |
| `commands.SetConstantBuffer( data, ringIndex )` | `device.SetConstantBuffer( commands, data, ringIndex )` |
| `commands.SetConstantBuffer( ptr, sizeBytes, ringIndex )` | `device.SetConstantBuffer( commands, ptr, sizeBytes, ringIndex )` |

For automatic shader reload, call `desc.CacheFolder( "shaders" )` and set each stage's `sourceName` relative to that folder before creating the pipeline. See [example 30](samples/ReloadingShaderCache/main.cpp).

## Minimal setup

Initialize Ldx12 from an existing Win32 window (`hwnd`):

```cpp
#include "Ldx12/Ldx12.hpp"

using namespace ldx12;

ContextDesc contextDesc{};

SwapchainDesc swapchainDesc{};
swapchainDesc.window = MakeWin32WindowHandle( hwnd );
swapchainDesc.width = 1280;
swapchainDesc.height = 720;
swapchainDesc.vsync = true;

DeviceManager& manager = DeviceManager::Initialize( contextDesc, swapchainDesc );
RenderDevice& device = *manager.GetRenderDevice();
```

With the triangle pipeline, render pass and framebuffer prepared, record and submit the draw:

```cpp
CommandBuffer& commands = device.AcquireCommandBuffer();

commands.CmdBeginRendering( renderPass, framebuffer );
commands.CmdBindRenderPipeline( pipeline );
commands.CmdDraw( 3 );
commands.CmdEndRendering();

device.Submit( commands, backbuffer );
```

## Highlights

- Compact command recording and explicit submission.
- Bindless CBV, SRV and UAV resource access.
- Automatic resource-state transitions and command-list reuse.
- Runtime HLSL compilation with Shader Model 6.6.
- Typed resource handles instead of exposed ownership.
- Optional access to native D3D12 objects when required.

## Bindless: pass indices, not resource bindings

### Before: binding resources

With conventional descriptor tables, selecting a texture and a buffer can look like this (illustrative native D3D12):

```cpp
commandList->SetGraphicsRootDescriptorTable( 0, textureDescriptor );
commandList->SetGraphicsRootDescriptorTable( 1, bufferDescriptor );
```

The shader uses fixed registers matched by the root signature. Here the sampler is configured as a static sampler at `s0`:

```hlsl
Texture2D<float4> texture : register(t0);
StructuredBuffer<float4> colors : register(t1);
SamplerState linearClamp : register(s0);

float4 PSMain(float2 uv : TEXCOORD0) : SV_Target0
{
    return texture.Sample(linearClamp, uv) * colors[0];
}
```

### After: bindless with Ldx12

With Ldx12, pass their indices instead. Here `texture` is an existing sampled texture and `buffer` is a structured buffer of `float4` colors:

```cpp
const uint32_t indices[] =
{
    device.GetBindlessIndex( texture ),
    device.GetBindlessIndex( buffer )
};

commands.CmdPushConstants( indices, sizeof( indices ) );
```

The shader reads both directly from the shared heap:

```hlsl
cbuffer Resources : register(b0) { uint textureIndex; uint bufferIndex; }

float4 PSMain(float2 uv : TEXCOORD0) : SV_Target0
{
    Texture2D<float4> texture = ResourceDescriptorHeap[textureIndex];

    StructuredBuffer<float4> colors = ResourceDescriptorHeap[bufferIndex];

    SamplerState linearClamp = SamplerDescriptorHeap[0]; // Built into Ldx12.

    return texture.Sample(linearClamp, uv) * colors[0];
}
```

Changing either resource means changing an index, not binding another resource table. Ldx12 configures the heaps and root signature for you. The snippets assume a prepared render pass, pipeline and resource states; bindless does not remove draws or synchronization.

## Origin and license

Ldx12 began inside **IFNITY** and later became a standalone project.

Ldx12 is available under the [MIT License](LICENSE). Third-party attribution is documented in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

<details>
<summary><h1>Bindless layout</h1></summary>
<picture>
  <source media="(prefers-color-scheme: dark)" srcset="Ldx12/docs/images/bindless-layout-dark.png">
  <img alt="Ldx12 bindless layout" src="Ldx12/docs/images/bindless-layout-light.png">
</picture>

</details>

<details>
<summary><h1>Get started</h1></summary>

Requirements: Windows 10/11, Visual Studio 2022 with Desktop development with C++, CMake 3.24+, the Windows SDK with DXC, and an x64 target.

### NuGet

Ldx12 0.4.0 is available on [NuGet.org](https://www.nuget.org/packages/Ldx12/0.4.0):

```powershell
Install-Package Ldx12 -Version 0.4.0
```

The package includes the public Ldx12 and Ldx12Utils headers and automatically selects their Debug or Release static libraries.

### Build the repository

Run:

```bat
GenerateSolution.bat
```

Then open `build\Ldx12.sln`. It contains the library, tests and numbered samples, with `01_Triangle` as the startup project.

### CMake

```cmake
include(FetchContent)
FetchContent_Declare(
    Ldx12
    GIT_REPOSITORY https://github.com/alfonsmagd/LightDX12.git
    GIT_TAG v0.4.0
)
FetchContent_MakeAvailable(Ldx12)

target_link_libraries(MyApplication PRIVATE Ldx12::Ldx12)
```

The snippet targets the `v0.4.0` release tag. The NuGet command above installs the matching 0.4.0 package.

When used as a subproject, Ldx12 builds only the core library by default. Installation with `find_package` is demonstrated in [`examples/InstalledLdx12`](examples/InstalledLdx12/README.md).

<details>
<summary>CMake options</summary>

| Option | Top-level | As a subproject |
| --- | --- | --- |
| `LDX12_BUILD_APP` | `ON` | `OFF` |
| `LDX12_BUILD_EXAMPLES` | `ON` | `OFF` |
| `LDX12_BUILD_TESTS` | `ON` | `OFF` |
| `LDX12_BUILD_UTILS` | `OFF` | `OFF` |
| `LDX12_INSTALL` | `ON` | `OFF` |

</details>

</details>

<details>
<summary><h1>Features</h1></summary>

- Win32 `HWND` swapchains with VSync and tearing configuration.
- Color and depth rendering, viewport, scissor, vertex/index buffers, instancing and indirect indexed draws.
- Typed handles for buffers, 2D/3D textures and swapchains.
- Buffer and texture uploads, 2D texture downloads and mip generation.
- Fixed or dynamic bindless descriptors and push constants.
- Submission batches, fences, waits and deferred GPU-safe destruction.
- Debug layer, GPU labels, optional PIX capture attachment and native D3D12 access.
- Optional `Ldx12::Utils` renderer with indirectly batched cubes, spheres and colored arrows.

Normal rendering only requires `Ldx12.hpp`. Advanced integrations can include `Ldx12Native.hpp` and call `GetNative()` to obtain borrowed D3D12 objects.

<details>
<summary>Technical capacities</summary>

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

</details>

</details>

<details>
<summary><h1>Requirements</h1></summary>

Windows 10/11, Direct3D 12 feature level 12.0, Resource Binding Tier 3 and Shader Model 6.6.

**No ray tracing or mesh shaders yet.**

See the [tests documentation](tests/README.md), [technical reference](Ldx12/docs/REFERENCE.md) and [CMake guide](cmake/README.md) for more details.

</details>

<details>
<summary><h1>Samples</h1></summary>

| Sample |
| --- |
| **0. [Compatibility](samples/Compatibility)** — checks the GPU requirements, initializes Ldx12 and reports whether you can continue with the samples. |
| **1. [Triangle](samples/Triangle)**<br>[![Triangle](examples/images/01-triangle.png)](samples/Triangle) |
| **2. [ViewportScissor](samples/ViewportScissor)**<br>[![ViewportScissor](examples/images/02-viewport-scissor.png)](samples/ViewportScissor) |
| **3. [CBSRVCubes](samples/CBSRVCubes)**<br>[![CBSRVCubes](examples/images/03-cbsrv-cubes-0.4.0.png)](samples/CBSRVCubes) |
| **5. [Z-buffer + MSAA x4](samples/ZFighting)**<br>[![Z-buffer and MSAA x4](examples/images/05-zbuffer-msaa4.png)](samples/ZFighting) |
| **6. [TexturedCube](samples/TexturedCube)**<br>[![TexturedCube](examples/images/06-textured-cube-light-gray-0.4.0.png)](samples/TexturedCube) |
| **7. [TextureSamplers](samples/TextureSamplers)**<br>[![TextureSamplers](examples/images/07-texture-samplers.png)](samples/TextureSamplers) |
| **8. [Ldx12 + Dear ImGui](samples/ImGuiDemo)**<br>[![Ldx12 + Dear ImGui](examples/images/08-imgui-demo.png)](samples/ImGuiDemo) |
| **9. [WorldGeometry](samples/WorldGeometry)**<br>[![WorldGeometry](examples/images/09-world-geometry.png)](samples/WorldGeometry) |
| **10. [CubeMap](samples/CubeMap)**<br>[![CubeMap](examples/images/10-cubemap.png)](samples/CubeMap) |
| **11. [Texture2DArray](samples/Texture2DArray)**<br>[![Texture2DArray](examples/images/11-texture2d-array.png)](samples/Texture2DArray) |
| **12. [Transparency](samples/Transparency)**<br>[![Transparency](examples/images/12-transparency.png)](samples/Transparency) |
| **13. [CookbookChapter02](samples/CookbookChapter02)** |
| **14. [ImGuiDemoNative](samples/ImGuiDemoNative)** |
| **15. [DepthPass (depth buffer)](samples/DepthPass)**<br>[![Depth buffer visualization](examples/images/15-depth-prepass-0.4.0.png)](samples/DepthPass) |
| **19. [MultiDrawIndirect glTF](samples/DrawIndirectGltf)**<br>[![MultiDrawIndirect glTF](examples/images/19-multidraw-indirect-gltf-0.4.0.png)](samples/DrawIndirectGltf) |
| **20. [TriplanarMapping](samples/TriplanarMapping)**<br>[![Triplanar mapping](examples/images/20-triplanar-mapping-0.4.0.png)](samples/TriplanarMapping) |
| **21. [ConstantBufferRings](samples/ConstantBufferRings)**<br>[![Constant buffer rings](examples/images/21-constant-buffer-rings-0.4.0.png)](samples/ConstantBufferRings) |
| **24. [AnimatedBlur / Smol Gaussian](samples/AnimatedBlur)** — animated independent blur radii, HDR highlights, image loading and an ImGui comparison view. |
| **30. [Reloading Shader Cache](samples/ReloadingShaderCache)** — edit the vertex colors in [Triangle.hlsl](samples/ReloadingShaderCache/shaders/Triangle.hlsl) and save to reload the running triangle. |

</details>
