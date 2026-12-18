find_program(MAJIN_DXC dxc REQUIRED)
set(motion_source "${CMAKE_CURRENT_SOURCE_DIR}/src/graphics/d3d12/camera_motion.hlsl")
set(motion_header "${CMAKE_CURRENT_BINARY_DIR}/camera_motion_tiled_generated.h")
add_custom_command(
    OUTPUT "${motion_header}"
    COMMAND "${MAJIN_DXC}" -E main -T cs_6_0 -O3 -WX -DMAJIN_TILED_DEPTH=1
            -Fh "${motion_header}" -Vn kMajinCameraMotionTiled "${motion_source}"
    DEPENDS "${motion_source}"
    VERBATIM)
target_sources(rexgpu-xenos PRIVATE "${motion_header}")
target_include_directories(rexgpu-xenos PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")

set(fsr_probe_headers "${CMAKE_CURRENT_SOURCE_DIR}/build/fidelityfx-1.1.4/ffx-api/include")
if(EXISTS "${fsr_probe_headers}/ffx_api/ffx_upscale.h")
    target_include_directories(rexgpu-xenos PRIVATE "${fsr_probe_headers}")
    target_compile_definitions(rexgpu-xenos PRIVATE MAJIN_HAS_FSR31_PROBE=1)
    set(scene_upscaler_available ON)
endif()
set(xess_headers "${CMAKE_CURRENT_SOURCE_DIR}/build/xess-3.0.2/inc")
if(EXISTS "${xess_headers}/xess/xess_d3d12.h")
    target_include_directories(rexgpu-xenos PRIVATE "${xess_headers}")
    target_compile_definitions(rexgpu-xenos PRIVATE MAJIN_HAS_XESS_SR=1)
    set(scene_upscaler_available ON)
endif()
if(scene_upscaler_available)
    target_compile_definitions(rexgpu-xenos PRIVATE MAJIN_HAS_SCENE_UPSCALER=1)
    set(fsr_scene_shader "${CMAKE_CURRENT_SOURCE_DIR}/src/graphics/d3d12/fsr31_scene.hlsl")
    foreach(entry IN ITEMS Unpack Composite)
        set(fsr_shader_header "${CMAKE_CURRENT_BINARY_DIR}/fsr31_scene_${entry}.h")
        add_custom_command(OUTPUT "${fsr_shader_header}"
            COMMAND "${MAJIN_DXC}" -E "${entry}" -T cs_6_0 -O3 -WX
                -Fh "${fsr_shader_header}" -Vn "kMajinFsrScene${entry}" "${fsr_scene_shader}"
            DEPENDS "${fsr_scene_shader}" VERBATIM)
        target_sources(rexgpu-xenos PRIVATE "${fsr_shader_header}")
    endforeach()
endif()
