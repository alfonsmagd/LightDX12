# 18. glTF Scene

Loads `media/gltfMesh/DamagedHelmet.gltf` with the vendored cgltf parser and renders it through Ldx12. Drag with the left mouse button to orbit the model. The scene bounds determine its initial framing.

The executable is Per-Monitor V2 DPI-aware and renders at the actual client-area resolution, avoiding Windows bitmap scaling. MSAA x4 is enabled initially, using multisampled color/depth targets and a resolve into the swapchain. The window title displays render resolution and the current MSAA/mipmap settings.

```bat
cmake --build build --config Debug --target 18_GltfScene --parallel
build\Debug\GltfScene.exe
```

## Follow the code

`LoadGltfScene()` in `Utils/Ldx12/src/GltfLoader.cpp` is the entry point:

1. `ReadDocument` parses the file, loads buffers and calls cgltf validation.
2. `LoadImages` decodes the images through the existing Windows image loader.
3. `LoadNode` visits each mesh and its children. `LoadPrimitive` reads vertices, indices and material, then bakes the node transforms into the vertices.
4. `CalculateBounds` provides the bounds used by the sample camera.

The loader returns CPU data. The sample uploads buffers and textures, sets the material constants and records ordinary indexed draws. No cgltf types appear in the public API.

## Rendering scope

This is a static-scene demo for triangle meshes and opaque metallic/roughness materials. It reads POSITION, NORMAL and TEXCOORD_0, generates normals when missing, and converts glTF right-handed coordinates to the renderer's left-handed coordinates. Indexed and non-indexed meshes, node hierarchies, external buffers, base64 buffers and GLB files are supported. Images can be external JPEG/PNG files or embedded GLB buffer views.

The shader uses all five maps: base color, metallic/roughness (G/B), normal, occlusion (R) and emission. Its lighting functions are a direct HLSL port of `Chapter06/04_MetallicRoughness/src/PBR.sp`: Cook-Torrance GGX direct lighting, Schlick Fresnel, prefiltered HDR reflections, irradiance and BRDF-LUT IBL with multiple-scattering energy compensation. The texture and sampler reads remain Ldx12 bindless. Ambient occlusion modulates accumulated lighting and emission is added afterwards, following the reference sample. Normal-map tangents are derived from screen derivatives, and back-facing normals are flipped.

Each texture preserves its glTF sampler: min/mag/mip filtering and independent wrap S/T. Non-mip filters clamp LOD to zero. Unspecified filtering uses anisotropic x16; unspecified wrapping uses repeat. Identical sampler descriptions are shared. The helmet references one shared sampler and uploads all five original 2048x2048 images with 12 mip levels each. Albedo and emission use sRGB resources, including correct decoding before filtering and mip generation; the other maps use linear UNORM resources. An image used in both roles receives separate color/data resources.

`SceneMaterials.hpp` handles texture and sampler uploads. `SceneEnvironment.hpp` reads the supplied uncompressed HDR KTX files; its nine prefiltered roughness levels are uploaded as individual cubes and interpolated in the shader. Credits are in `media/pbr/README.md`.

The demo does not implement texture transforms, extra UV sets, vertex colors, alpha blending/masking, animation, skinning, morph targets, sparse accessors, compression or glTF extensions. It is not a complete glTF renderer. Custom samplers remain subject to Ldx12's four runtime sampler slots.

## Inspect image quality

- `1`: shaded PBR with HDR environment lighting.
- `2`: albedo without lighting; useful for inspecting the original texture detail.
- `3`: world-space mapped normals.
- `4` / `5`: roughness / metallic.
- `6` / `7`: ambient occlusion / emission.
- `8`: selected albedo mip (green = mip 0, increasingly red = coarser levels).
- `M`: toggle normal mip selection versus forcing the base mip for comparison. Mipmaps are enabled initially.
- `A`: toggle MSAA x4 without changing camera position, materials or render resolution.
- Up / Down: zoom in / out to compare the helmet at the same on-screen size as another renderer.

Environment roughness filtering stays active when material mipmaps are toggled. It represents the material's reflections, not texture resolution.

## Verification

`Ldx12GltfTests` covers the small original fixture in `media/gltf` without requiring a GPU. To try a different scene, change `modelPath` at the start of `main.cpp`.

`Ldx12GltfMaterialTests` checks the real helmet uploads, color spaces, shared sampler, GPU mip counts, HDR levels and compilation of the PBR shader.

The helmet retains its separate asset license; see `media/gltfMesh/README.md`.
