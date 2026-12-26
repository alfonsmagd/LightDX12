# Neural Texture

Train a small neural network on a generated 128 × 128 RGB image. From left to right, the window shows the target image, the network's reconstruction, and an error heat map.

- **Space** pauses or resumes training.
- **R** resets the network to the same initial weights.
- **L** switches the displayed reconstruction when LinAlg is available. Both inference paths still run so their timings and error remain comparable.

## Follow the data

1. `Network.hpp` generates the target texture and initializes the weights.
2. `shaders/Network.hlsli` encodes each texel using 32 features, including its coordinates and frequencies along the axes and diagonals. The network has 64 hidden neurons and three color outputs.
3. `shaders/Train.hlsl` predicts RGB, backpropagates the error, and writes one gradient per example and parameter. A separate dispatch averages each gradient across 256 texels and uses Adam to update the weight. Adam keeps two running averages per weight to adapt the size of each update. The learning rate tapers during training, which stops after 8,192 batches to hold the final reconstruction steady. The last dispatch packs the weights to FP16 for inference.
4. `shaders/Reconstruct.hlsl` evaluates the network with HLSL dot products. `shaders/ReconstructLinAlg.hlsl` performs the hidden layer with a thread-scope Direct3D 12 matrix-vector operation. Both use the same features, packed weights, activation, and RGB output layer.
5. `GpuTimers.hpp` reads GPU timestamps and computes mean squared RGB error against the target. `shaders/Display.hlsl` draws the three panels.

The window title shows the initial and current mean squared error (MSE), the GPU time for the last eight training batches, and the inference time and throughput. Lower MSE means a closer match to the original. Each inference timing averages eight reconstructions, including the UAV barrier after each dispatch. Use Release and press Space to hold the current reconstructions and timings. Training also stops automatically at the final batch.

## Build

With the normal repository configuration, build `26_NeuralTexture` for the standard Shader Model 6.6 path.

To add the LinAlg path, unpack the Windows distribution of [DXC 1.10.2611](https://github.com/microsoft/DirectXShaderCompiler/releases/tag/v1.10.2611) and the [Agility SDK 1.621.0 package](https://www.nuget.org/packages/Microsoft.Direct3D.D3D12/1.621.0), then configure with their extraction folders:

```powershell
cmake -S . -B build -DLDX12_NEURAL_DXC_ROOT=C:/SDKs/dxc -DLDX12_NEURAL_AGILITY_ROOT=C:/SDKs/agility
cmake --build build --config Release --target 26_NeuralTexture
```

The sample checks whether the selected adapter supports the FP16 matrix-vector operation. It displays the HLSL reconstruction and a status message when the LinAlg path is unavailable.
