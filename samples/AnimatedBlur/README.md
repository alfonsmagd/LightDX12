# Animated Blur / Smol Gaussian

A Direct3D 12 example of [Fast blur with animated radius](https://aras-p.info/blog/2026/10/01/Fast-blur-with-animated-radius/) by Aras Pranckevicius. This is an independent C++/HLSL implementation of the Smol Gaussian algorithm described in the article.

## Try it

```powershell
cmake --build build --config Debug --target 24_AnimatedBlur
.\build\samples\AnimatedBlur\Debug\AnimatedBlur.exe
```

Configure with `LDX12_BUILD_EXAMPLES=ON` and `LDX12_BUILD_APP=ON` to include the example and its ImGui support.

- Drag **Radius X** and **Radius Y**, or use **Sharp**, **Large** and **Anamorphic**.
- Enable **Animate radius** and **Rotate image** to inspect changing radii and bright highlights.
- Drag the comparison line across the preview. Both sides use the same exposure and tone mapping.
- Choose an HDR test pattern or load a PNG/JPEG/BMP/TIFF image. Loaded images fit the canvas without stretching.

The canvas is deliberately **1023 × 575**: odd dimensions make sampling errors around small highlights easier to notice. Radius is measured in canvas pixels; `sigma = radius / 3`. All filtering uses linear HDR color in RGBA16F textures. Tone mapping and sRGB encoding happen only for display.

## Read the code in this order

1. `main.cpp`: window, ImGui controls, animation, source generation and presentation. Pass parameters use `device.SetConstantBuffer(commands, data, 0)`.
2. `SmolGaussian.cpp`: the three numbered stages in `ApplySmolGaussian`.
3. `shaders/Downsample.hlsl`, `Gaussian.hlsl`, `Reconstruct.hlsl`: one shader per stage, with named parameters loaded through `CB0.Load<T>()`.

The reduction integrates source-pixel footprints, preserves a one-pixel border on reduced axes, and merges exact pairs of 2× reductions when possible. A small, normalized Gaussian subtracts the variance already introduced by resizing. Adjacent taps share bilinear samples; the kernel fades between three and four sigma. Reconstruction uses bilinear filtering through 2× enlargement and positive cubic B-spline filtering beyond that, independently for X and Y.

Two full-canvas working textures are allocated once and reused. Each pass writes a smaller rectangle, including its border; shader sampling clamps to that written rectangle. Changing the radius therefore needs no texture allocation or GPU idle wait.

As in the reference playground, the Gaussian is capped at twelve paired taps. Extremely large radii on tiny input dimensions are an approximation. This example focuses on Smol Gaussian, rather than implementing the article's other blur comparisons or benchmark/video-export tools.

