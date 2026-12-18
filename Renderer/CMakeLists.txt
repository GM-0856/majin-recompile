cmake_minimum_required(VERSION 3.25)
project(MajinSceneProbe LANGUAGES CXX)
add_library(rexgpu-xenos SHARED
"${MAJIN_SDK_SOURCE}/src/graphics/plugin_main.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/flags.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/register_file.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/registers.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/pipeline/shader/shader.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/format/ucode.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/sampler_info.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/graphics_system.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/command_processor.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/util/draw_extent_estimator.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/util/draw.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/packet_disassembler.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/primitive_processor.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/pipeline/render_target/cache.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/shared_memory.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/pipeline/texture/cache.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/pipeline/shader/interpreter.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/src/graphics/pipeline/shader/translator.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/pipeline/shader/translator_disasm.cpp"
"${MAJIN_SDK_SOURCE}/thirdparty/dxbc/DXBCChecksum.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/pipeline/shader/dxbc.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/pipeline/shader/dxbc_translator.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/pipeline/shader/dxbc_translator_alu.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/pipeline/shader/dxbc_translator_fetch.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/pipeline/shader/dxbc_translator_memexport.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/pipeline/shader/dxbc_translator_om.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/d3d12/graphics_system.cpp"
"${CMAKE_CURRENT_SOURCE_DIR}/src/graphics/d3d12/command_processor.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/d3d12/primitive_processor.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/d3d12/render_target_cache.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/d3d12/shader.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/d3d12/shared_memory.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/d3d12/texture_cache.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/d3d12/deferred_command_list.cpp"
"${MAJIN_SDK_SOURCE}/src/graphics/d3d12/pipeline_cache.cpp"
)
target_compile_features(rexgpu-xenos PRIVATE cxx_std_23)
target_compile_definitions(rexgpu-xenos PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN REX_HAS_D3D12=1 REX_PLATFORM_WINDOWS=1 SPDLOG_COMPILED_LIB SPDLOG_FMT_EXTERNAL REXGLUE_BUILD_CONFIG="Release")
target_include_directories(rexgpu-xenos PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include" "${MAJIN_SDK_SOURCE}/include" "${MAJIN_SDK_SOURCE}/." "${MAJIN_SDK_SOURCE}/src/graphics/d3d12" "${MAJIN_SDK_SOURCE}/thirdparty/renderdoc" "${MAJIN_SDK_SOURCE}/thirdparty/simde" "${MAJIN_SDK_SOURCE}/thirdparty/simde/simde" "${MAJIN_SDK_SOURCE}/thirdparty/fmt/include" "${MAJIN_SDK_SOURCE}/thirdparty/spdlog/include" "${MAJIN_SDK_SOURCE}/thirdparty/sdl3/include" "${MAJIN_SDK_SOURCE}/thirdparty/dxc/include" "${MAJIN_SDK_SOURCE}/thirdparty/xxHash" "${MAJIN_SDK_SOURCE}/thirdparty/tomlplusplus/include" "${MAJIN_SDK_BUILD}/include" "${MAJIN_SDK_BUILD}/thirdparty/sdl3/include-revision")
target_compile_options(rexgpu-xenos PRIVATE -march=x86-64-v2 -O2 -fno-char8_t -fno-strict-aliasing -ffp-model=strict -Wno-nontrivial-memcall)
target_precompile_headers(rexgpu-xenos PRIVATE "${MAJIN_SDK_BUILD}/src/graphics/CMakeFiles/rexgpu-xenos.dir/Release/cmake_pch.hxx")
target_link_options(rexgpu-xenos PRIVATE -fuse-ld=lld-link)
target_link_libraries(rexgpu-xenos PRIVATE "${MAJIN_SDK_INSTALL}/lib/xxhash.lib" "${MAJIN_SDK_INSTALL}/lib/spdlog.lib" "${MAJIN_SDK_INSTALL}/lib/fmt.lib" "${MAJIN_SDK_INSTALL}/lib/SDL3-static.lib" d3d12 dxgi dxguid kernel32 user32 gdi32 winmm imm32 ole32 oleaut32 version uuid advapi32 setupapi shell32 hid dinput8)
if(MAJIN_USA_ABI_ROOT)
    target_include_directories(rexgpu-xenos BEFORE PRIVATE "${MAJIN_USA_ABI_ROOT}/include")
    target_link_libraries(rexgpu-xenos PRIVATE "${MAJIN_USA_ABI_ROOT}/rexruntime.lib")
    set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/graphics/d3d12/command_processor.cpp"
                 APPEND PROPERTY COMPILE_DEFINITIONS MAJIN_FSR_USA_RUNTIME=1)
else()
    target_link_libraries(rexgpu-xenos PRIVATE "${MAJIN_SDK_INSTALL}/lib/rexruntime.lib")
endif()
include(camera-motion.cmake)