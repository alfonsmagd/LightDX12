# Ldx12 examples

## 0. Compatibility

Build `00_Compatibility` and run `Compatibility.exe` without arguments. The console lists the DXGI adapters and summarizes their indices by compatibility. The sample attempts to initialize Ldx12 without a swapchain if at least one adapter is compatible. It reports the active GPU and its LUID, or reports that no GPU was initialized. When opened directly, the console waits for Enter before closing.

For a tagged release, download the `Ldx12-Compatibility` artifact from the tag's CI run and attach the extracted `Compatibility.exe` to the GitHub Release. The executable needs x64 DXC runtime DLLs to complete startup; it still reports adapter compatibility if those DLLs are missing.

[View source](../samples/Compatibility)

## 1. Triangle

Minimal graphics pipeline, runtime HLSL compilation and presentation of a color-interpolated triangle.

![1. Triangle](images/01-triangle.png)

[View source](../samples/Triangle)

## 2. ViewportScissor

Multiple viewport regions and a visibly clipped scissor region rendered in the same frame.

![2. ViewportScissor](images/02-viewport-scissor.png)

[View source](../samples/ViewportScissor)

## 3. CBSRVCubes

Instanced cubes using fixed bindless CBV/SRV positions, push constants and depth rendering.

![3. CBSRVCubes](images/03-cbsrv-cubes-0.4.0.png)

[View source](../samples/CBSRVCubes)

## 5. Z-buffer and MSAA x4

![5. Z-buffer and MSAA x4](images/05-zbuffer-msaa4.png)

[View source](../samples/ZFighting)

## 6. Textured cube

![6. Textured cube](images/06-textured-cube-0.4.0.png)

[View source](../samples/TexturedCube)

## 7. Texture samplers

![7. Texture samplers](images/07-texture-samplers.png)

[View source](../samples/TextureSamplers)

## 8. Ldx12 + Dear ImGui

![8. Ldx12 + Dear ImGui](images/08-imgui-demo.png)

[View source](../samples/ImGuiDemo)

## 9. World geometry

![9. World geometry](images/09-world-geometry.png)

[View source](../samples/WorldGeometry)

## 10. Cube map

Reflective cube or sphere rendered inside a six-face cubemap skybox.

![10. Cube map](images/10-cubemap.png)

[View source](../samples/CubeMap)

## 11. Texture2DArray

Four moving triangles, each sampling a different slice of the same texture array.

![11. Texture2DArray](images/11-texture2d-array.png)

[View source](../samples/Texture2DArray)

## 12. Transparency

An opaque cube followed by three depth-tested transparent quads with different alpha values.

![12. Transparency](images/12-transparency.png)

[View source](../samples/Transparency)

## 13. CookbookChapter02

[View source](../samples/CookbookChapter02)

## 14. ImGuiDemoNative

[View source](../samples/ImGuiDemoNative)

## 15. DepthPass

Three moving cubes at different distances rendered into the backbuffer after a depth prepass. Dear ImGui displays the sampled depth buffer over the scene.

Inspecting the depth buffer makes scene depth visible and can help identify incorrect clockwise/counter-clockwise winding, unexpected face culling and badly oriented primitives.

![15. Depth prepass](images/15-depth-prepass-0.4.0.png)

[View source](../samples/DepthPass)

## 19. MultiDrawIndirect glTF

glTF scene rendered with indexed indirect draws in one ExecuteIndirect batch.

![19. MultiDrawIndirect glTF](images/19-multidraw-indirect-gltf-0.4.0.png)

[View source](../samples/DrawIndirectGltf)

## 20. TriplanarMapping

Sixteen animated icosahedra textured without UV coordinates using object-space triplanar mapping.

![20. Triplanar mapping](images/20-triplanar-mapping-0.4.0.png)

[View source](../samples/TriplanarMapping)

## 21. ConstantBufferRings

A rotating red cube and an orbiting point-light sphere use CB0 for per-object data and CB1 for shared light data through `SetConstantBuffer`.

![21. Constant buffer rings](images/21-constant-buffer-rings-0.4.0.png)

[View source](../samples/ConstantBufferRings)

## 24. Animated Blur / Smol Gaussian

An ImGui playground for animated blur radii, independent X/Y filtering, HDR highlights and image loading, based on Aras Pranckevicius' Smol Gaussian algorithm.

[View source and controls](../samples/AnimatedBlur)

## 30. Reloading Shader Cache

Open [Triangle.hlsl](../samples/ReloadingShaderCache/shaders/Triangle.hlsl) and edit the three RGB values in `colors` while the triangle is running. Save to see the new colors. Compilation errors appear in the debugger output while the last working triangle stays on screen. Fix the shader and save again to resume live updates.

[View source](../samples/ReloadingShaderCache)
