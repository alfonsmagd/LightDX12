ldx12_add_example(26_NeuralTexture NeuralTexture
    SOURCES Network.hpp GpuTimers.hpp LinAlg.hpp
        shaders/Network.hlsli shaders/Train.hlsl shaders/Reconstruct.hlsl
        shaders/ReconstructLinAlg.hlsl shaders/Display.hlsl README.md
    LIBRARIES Ldx12::Ldx12 Ldx12::Utils)

set(LDX12_NEURAL_DXC_ROOT "" CACHE PATH "DXC 1.10.2611 Windows distribution")
set(LDX12_NEURAL_AGILITY_ROOT "" CACHE PATH "Unpacked Microsoft.Direct3D.D3D12 1.621.0 package")

if(LDX12_NEURAL_DXC_ROOT AND LDX12_NEURAL_AGILITY_ROOT)
    set(dxc "${LDX12_NEURAL_DXC_ROOT}/bin/x64/dxc.exe")
    set(agility_native "${LDX12_NEURAL_AGILITY_ROOT}/build/native")
    set(shader "${CMAKE_CURRENT_SOURCE_DIR}/shaders/ReconstructLinAlg.hlsl")
    set(bytecode "${CMAKE_CURRENT_BINARY_DIR}/ReconstructLinAlg.hpp")

    add_custom_command(OUTPUT "${bytecode}"
        COMMAND "${dxc}" -HV 2021 -T cs_6_10 -E main -enable-16bit-types
            -Fh "${bytecode}" -Vn neuralLinAlgBytecode "${shader}"
        DEPENDS "${shader}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/Network.hlsli"
        VERBATIM)
    target_sources(26_NeuralTexture PRIVATE "${bytecode}")
    target_include_directories(26_NeuralTexture BEFORE PRIVATE "${agility_native}/include" "${CMAKE_CURRENT_BINARY_DIR}")
    target_compile_definitions(26_NeuralTexture PRIVATE NEURAL_TEXTURE_LINALG=1)

    add_custom_command(TARGET 26_NeuralTexture POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:26_NeuralTexture>/D3D12"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${agility_native}/bin/x64/D3D12Core.dll"
            "$<TARGET_FILE_DIR:26_NeuralTexture>/D3D12"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${LDX12_NEURAL_DXC_ROOT}/bin/x64/dxcompiler.dll" "${LDX12_NEURAL_DXC_ROOT}/bin/x64/dxil.dll"
            "$<TARGET_FILE_DIR:26_NeuralTexture>"
        VERBATIM)
endif()
