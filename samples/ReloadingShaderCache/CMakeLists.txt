ldx12_add_example(30_ReloadingShaderCache ReloadingShaderCache
    SOURCES shaders/Triangle.hlsl
    LIBRARIES Ldx12::Ldx12 Ldx12::Utils)

target_compile_definitions(30_ReloadingShaderCache PRIVATE
    LDX12_SHADER_DIRECTORY="${CMAKE_CURRENT_SOURCE_DIR}/shaders")
