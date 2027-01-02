# Changelog

This file lists the main user-visible changes in each Ldx12 version.

## 0.5.0 - Unreleased

### Added

- Added `AdapterCompatibilityReport()` and `00_Compatibility` to list adapter capabilities and identify the active GPU by LUID.
- Added in-memory and disk shader caching, automatic pipeline reload with `CacheFolder()`, and sample `30_ReloadingShaderCache`.

### Changed

- Adapter selection now defaults to high-performance order across vendors. Set `preferredAdapterVendor` to `LDX12_GPU_VENDOR_NVIDIA` to retain the previous preference.
- Mipmap generation now defers UAV descriptor recycling until GPU completion.

### Additional features

- Added `CommandBuffer::CmdUavBarrier(TextureHandle)` to order dependent UAV accesses without changing the texture state.
- Added `InitialTestReport()` to check GPU compatibility before initialization. Adapter selection now requires feature level 12_0, Shader Model 6.6 and Resource Binding Tier 3. The report identifies the render-pass implementation selected for a compatible device.
- Added `24_AnimatedBlur`, an ImGui Smol Gaussian example with independent animated radii, HDR patterns, image loading and a draggable original/blur comparison.
- Added `26_NeuralTexture`, which trains a network on a generated RGB image and displays the reconstruction and per-pixel error. An optional LinAlg path compares GPU inference times.

### Deprecated

- Both `CommandBuffer::SetConstantBuffer` overloads still forward to `RenderDevice` in 0.5.0. Calls emit a compiler warning with the replacement and will be removed in a future release.

### Changed

- Simplified batch barrier preparation to avoid nested searches and large stack arrays.
- Nested render passes, missing depth-stencil views, mismatched sample counts and empty framebuffers now trigger debug assertions.

### Fixed

- Discarding a command buffer now reclaims its constant-buffer ring allocations.
- Devices reporting Render Passes Tier 0 or a failed tier query now use explicit attachment binding and color, depth and stencil clears. `LoadOp::Load` preserves existing contents.
- Allowed `CmdDraw()` and `CmdDrawIndexed()` after render targets are bound through the native command list.

## 0.4.0 - 2026-10-24

### Added

- Added SMALL/MEDIUM/HIGH resource profiles and regression coverage for fixed capacities, fragmented slot reuse and shared buffer/texture storage.
- Added support for selecting different GPU adapters by DXGI index or NVIDIA/AMD preference, with configurable defaults, fallback to a compatible adapter and Shader Model 6.6 validation.
- Added ring buffers to `CommandBuffer::SetConstantBuffer` for easy, fast per-draw constant-buffer uploads, with automatic offsets, typed HLSL `CB0.Load<T>()` / `CB1.Load<T>()` access and deferred reuse after GPU completion.
- Added `21_ConstantBufferRings`, demonstrating per-object data in CB0 and a shared point light in CB1.
- Added the `ByteAddressBuffer` rotating-cube sample.

- Added CPU initial-data uploads for sampled `Texture3D` resources, including row and depth-slice pitches.
- Added a cubemap skybox to `19_DrawIndirectGltf`, with single-sample and MSAA x4 pipelines.
- `20_TriplanarMapping` ports the LightweightVK triplanar-mapping demo to conventional D3D12 vertex and 16-bit index buffers. It renders 16 animated icosahedra, combines three projections from two textures without UV coordinates, and uses bindless texture and per-object matrix resources.

### Changed

- Consolidated the core CPU/GPU tests, added case filters, and kept test checks active in Release builds.
- Simplified GPU capability checks to Shader Model 6.6; adapter names now use fixed buffers and expose a LUID. Software adapters, including WARP, are no longer selected.
- Updated the shared cube-logo texture with a light-gray background and refreshed the `06_TexturedCube` README screenshot.
- Reserved root constant `b2` for constant-buffer ring offsets, reducing application push constants to 62 DWORDs (248 bytes). Consumers must rebuild their shaders and keep application constants within this limit.
- Removed ImGuiNodeEditor from the enabled sample catalogue. Skinning is not included in this release.
- Retained the deprecated `RenderPipelineDesc::colorFormat` compatibility fallback; new code should use `color[i].format`.

### Fixed

- Buffer descriptor preconditions now use assertions instead of exceptions, removing descriptor checks from `NDEBUG` builds while preserving runtime resource-creation and capacity errors.
- `15_DepthPass` now provides a `Depth enable` checkbox to omit the depth attachment from the color pass when disabled.
- Moving a `SlotMap` now leaves its source empty and reusable without reviving old handles.
- Corrected directional lighting in `19_DrawIndirectGltf` to use a fixed world-space direction.
- Core test checks and their required operations now remain active in Release builds.
- `20_TriplanarMapping` uses separate model-matrix buffers for three frames in flight and waits for each slot's submission before overwriting it.
- Installed packages now include `Ldx12_ConstantBuffers.hlsli` and `Ldx12_Defines.hlsli` for consumer shaders.

## 0.3.1 - 2026-09-15

### Fixed

- NuGet libraries are built with MSVC 14.38 so projects using the established Visual Studio 2022 v143 baseline do not fail to link against newer STL helper symbols.
- Debug information for the packaged static libraries is embedded with `/Z7`, removing `LNK4099` warnings without distributing compiler PDB files.

## 0.3.0 - 2026-09-15

### Added

#### Features

- Static glTF/GLB scene loading in `Ldx12Utils`, using vendored cgltf, with node transforms, geometry and metallic/roughness texture data.
- Bindless unordered-access views for GPU-local `Structured` and `Raw` buffers, with separate SRV and UAV indices for shader reads and writes.
- Explicit buffer state transitions and UAV barriers for compute-to-render workflows.
- `RenderDevice::Discard()` for abandoning an acquired command buffer and immediately returning its slot to the pool without submitting GPU work.
- `CmdPushConstants(const T&)` for sending an object directly, with a clear compile-time check for the 63-value limit.
- `RenderDevice::GetTextureFormat()` for configuring render-pipeline attachments from the textures that will be rendered into.

#### Examples

- `18_GltfScene` loads DamagedHelmet and renders its five material maps with GGX PBR, prefiltered HDR environment lighting, per-texture glTF samplers, sRGB color maps and full mip chains. Diagnostic views expose material channels and selected mip levels.
- The glTF sample renders at native client resolution with Per-Monitor V2 DPI awareness and optional MSAA x4, with toggles for image-quality comparisons.
- `17_ComputeParticles` updates and renders 8,388,608 particles entirely on the GPU. The particles form a cyan sphere and react to a radial impulse when the user clicks.

### Fixed

- Replaced internal exception-handler cleanup with `DeferredRelease::OnFailure` for device initialization, swapchain creation and native texture imports. It performs CPU cleanup during exception unwinding; GPU retirement continues to wait for its submission. Shutdown remains non-throwing and reports queue-fence failures to the debugger instead of silently swallowing them.
- Destroying a custom sampler now invalidates its handle immediately and defers descriptor reuse until earlier GPU submissions complete, without an implicit `WaitIdle`. Descriptor allocation is independent of handle slots, so pending releases continue to consume sampler capacity safely.
- Added a dedicated sampler retirement regression test that holds a GPU submission pending, verifies that its retired descriptor cannot be reused, and checks descriptor recycling and stale-handle invalidation after completion. Verified in Debug and Release.
- Replaced the `ICommandBuffer`/`CommandBufferImpl` split with one concrete `CommandBuffer`, removing virtual command dispatch and interface-to-implementation conversion during submission.
- Default-heap buffers now start in their real D3D12 `COMMON` state and use implicit read-state promotion, removing ignored-initial-state validation warnings. Pipelines driven entirely by `SV_VertexID` now pass a null input layout instead of an empty descriptor array.
- Binding a render pipeline now reports debugger warnings when its color formats do not match the active framebuffer. `RenderPipelineDesc::colorFormat` is deprecated in favor of `color[i].format` and remains available throughout `0.3.x`.
- Submission fixups now collect all required buffer and texture transitions and issue them through a single D3D12 `ResourceBarrier` call.
- `AppLdx` now initializes OLE for the lifetime of its Win32 window, preventing `MSCTF.dll` from reporting `CO_E_NOTINITIALIZED` when Windows activates text and handwriting services.

## 0.2.0 - 2026-08-30

### Added

- GPU capability validation during initialization, including feature level, Shader Model 6.6 and Resource Binding Tier 3.
- `DeviceProperties` for querying the selected adapter, memory and supported D3D12 capabilities.
- A bindless sampler heap with four built-in samplers and four slots for samplers created at runtime.
- `SamplerHandle`, `SamplerDesc` and the API required to create, query and destroy custom samplers.
- A native Ldx12 renderer for Dear ImGui that accepts `TextureHandle` directly in `ImGui::Image()`.
- An optional `Ldx12::Utils` `DebugRenderer` with predefined cube, sphere and arrow geometry, per-instance colors and multi-draw indirect batching.
- Reusable `Ldx12::Utils` geometry, orbit-camera, image/cubemap-loading and resize-aware depth-target helpers.
- Configurable multisample rendering through `TextureDesc::sampleCount`, `RenderPipelineDesc::sampleCount`, capability queries and `CmdResolveTexture()`.
- New textured-cube, Cookbook cube, texture-sampler, Z-fighting, Ldx12 ImGui and native D3D12 ImGui samples.
- A full-capacity test covering the documented resource, attachment, command-buffer and push-constant limits.
- A GPU multisample test covering MSAA color/depth creation, rendering, resolve and texture readback.
- Optional PIX GPU capture loading and HUD settings through `PixSettings`.
- Native sampled `TextureCube` support through `TextureDimension::TextureCube`: six packed faces are uploaded into one resource and exposed as a bindless `TextureCube` SRV.
- Sampled `Texture2DArray` resources with packed slice uploads and bindless SRVs.
- A complete cubemap sample with six image faces, a reflective cube or sphere, an orbit camera, a skybox and separate HLSL shader files.
- Reusable `CreateQuad()` geometry in `Ldx12Utils`.
- A `Texture2DArray` sample with four independently moving triangles, each sampling a different array slice.
- A transparency sample that separates opaque depth-writing from alpha-blended rendering over a cubemap skybox.
- A depth-prepass sample that renders three moving cubes at different distances into the backbuffer and displays the sampled depth buffer through Dear ImGui.

### Changed

- Buffer creation now uses a compact typed `BufferDesc` with simple `BufferType` and `BufferMemory` enums instead of exposing raw D3D12 heap, flag and view options.
- Buffer creation was reorganized into validation, resource creation and descriptor creation steps, with automatic resource states and initial-data handling.
- Command buffers now reuse a fixed internal pool instead of allocating their implementation dynamically.
- Descriptor heaps and graphics/compute root signatures are bound once when command recording begins.
- The CBV + SRV cubes sample was simplified to make its resource layout and rendering flow easier to follow.
- Core implementation variables now use explicit types where type inference made the code harder to read.
- Context initialization and the App ImGui integration were simplified.
- Sampler selection is now bindless and available to graphics, compute, mip generation and ImGui shaders.
- Utils geometry is uploaded once; object changes rebuild only instance and indirect buffers, while transform changes update only instances.
- Utils arrows now render as continuous line geometry with an outline arrowhead.
- The Z-fighting sample can switch between single-sample rendering and MSAA x4 at runtime through a fixed ImGui control panel.
- Repeated Win32 window, resize, input and message-loop boilerplate is shared by all Ldx12 samples through `ldx12::utils::AppLdx`; the intentionally native D3D12 sample remains standalone.
- The cubemap sample now receives ready-to-draw GPU buffer handles from `CreateCube()` and `CreateSphere()` and keeps the Ldx12 rendering commands explicit.
- TexturedCube reuses the cube buffers from `Ldx12Utils`, while texture-focused samples reuse the common checker-texture generator.
- Sample projects are numbered consistently from 01 to 15 in Visual Studio and in the documentation.
- Sampled depth SRVs replicate their depth value across RGB, so they can be inspected directly with `ImGui::Image()`.

### Fixed

- GitHub Actions now builds and runs the full-capacity test with the rest of the core test suite.
- Changed-file detection now recognizes modifications to the full-capacity test.

## 0.1.0

- Initial packaged release of Ldx12.
