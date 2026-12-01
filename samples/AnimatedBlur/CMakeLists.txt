ldx12_add_example(24_AnimatedBlur AnimatedBlur
    SOURCES
        SmolGaussian.hpp
        SmolGaussian.cpp
        shaders/BlurSampling.hlsli
        shaders/Downsample.hlsl
        shaders/Gaussian.hlsl
        shaders/Reconstruct.hlsl
        shaders/Scene.hlsl
        README.md
    LIBRARIES Ldx12::App Ldx12::Utils comdlg32)
