cmake_minimum_required(VERSION 3.25)

project(mikumikudesu VERSION 0.1.0 LANGUAGES CXX)

# Native application version is independent of the upstream compatibility baseline.
set(DAYO_UPSTREAM_VERSION "1.30")

include(CTest)
include(FetchContent)

set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "Minimum policy version for FetchContent dependencies")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(DAYO_BACKEND "VULKAN" CACHE STRING "Graphics backend (VULKAN or D3D12)")
set_property(CACHE DAYO_BACKEND PROPERTY STRINGS VULKAN D3D12)
option(DAYO_ENABLE_IMGUI "Build the Dear ImGui SDL3/Vulkan UI" ON)
option(DAYO_ENABLE_OIDN "Detect Open Image Denoise support" ON)
option(DAYO_ENABLE_MEDIA "Detect FFmpeg media support" ON)
option(DAYO_ENABLE_PHYSICS "Build Bullet PMX physics" ON)
option(DAYO_ENABLE_VALIDATION "Enable Vulkan validation when available" ON)
option(DAYO_FETCH_DEPENDENCIES "Fetch small missing source dependencies" ON)
option(DAYO_ENABLE_VMA "Use AMD/Vulkan Memory Allocator for generic resources" ON)
option(DAYO_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(DAYO_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(DAYO_BUILD_BENCHMARKS "Build opt-in CPU model loading measurement tools" OFF)
option(DAYO_ENABLE_NATIVE_TUNING "Enable -march=native/-mtune=native for local Linux builds" OFF)
option(DAYO_ENABLE_BOLT "Run LLVM BOLT on the Linux executable after linking" OFF)
set(DAYO_BOLT_PROFILE "" CACHE FILEPATH "perf2bolt/fdata profile used by LLVM BOLT")
set(DAYO_BOLT_EXECUTABLE "" CACHE FILEPATH "LLVM BOLT executable (auto-detected when empty)")
option(DAYO_ENABLE_THIN_LTO "Enable Clang ThinLTO for native targets" OFF)
option(DAYO_ENABLE_PGO_GENERATE "Instrument native targets for PGO profile generation" OFF)
option(DAYO_ENABLE_PGO_USE "Use an existing PGO profile for native targets" OFF)
set(DAYO_PGO_PROFILE_DIR "${CMAKE_BINARY_DIR}/pgo" CACHE PATH "Directory containing or receiving PGO data")

find_package(argparse 3.2 CONFIG QUIET)
if(NOT TARGET argparse::argparse)
  if(NOT DAYO_FETCH_DEPENDENCIES)
    message(FATAL_ERROR "argparse was not found. Install argparse or enable DAYO_FETCH_DEPENDENCIES.")
  endif()
  message(STATUS "System argparse was not found; fetching argparse v3.2")
  set(ARGPARSE_INSTALL OFF CACHE BOOL "" FORCE)
  set(ARGPARSE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(ARGPARSE_BUILD_SAMPLES OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(
    argparse
    URL https://github.com/p-ranav/argparse/archive/refs/tags/v3.2.tar.gz
    URL_HASH SHA256=9dcb3d8ce0a41b2a48ac8baa54b51a9f1b6a2c52dd374e28cc713bab0568ec98
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  )
  FetchContent_MakeAvailable(argparse)
endif()

if(DAYO_ENABLE_PGO_GENERATE AND DAYO_ENABLE_PGO_USE)
  message(FATAL_ERROR "DAYO_ENABLE_PGO_GENERATE and DAYO_ENABLE_PGO_USE are mutually exclusive")
endif()
if(DAYO_ENABLE_THIN_LTO AND NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
  message(FATAL_ERROR "DAYO_ENABLE_THIN_LTO currently requires Clang")
endif()
if((DAYO_ENABLE_PGO_GENERATE OR DAYO_ENABLE_PGO_USE) AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  message(FATAL_ERROR "DAYO_ENABLE_PGO_GENERATE and DAYO_ENABLE_PGO_USE require Clang or GNU")
endif()
if(DAYO_ENABLE_PGO_USE AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
  set(DAYO_CLANG_PGO_PROFILE "${DAYO_PGO_PROFILE_DIR}/default.profdata")
  if(NOT EXISTS "${DAYO_CLANG_PGO_PROFILE}")
    message(FATAL_ERROR "Clang PGO profile not found: ${DAYO_CLANG_PGO_PROFILE}")
  endif()
endif()
if(DAYO_ENABLE_PGO_USE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  if(NOT IS_DIRECTORY "${DAYO_PGO_PROFILE_DIR}")
    message(FATAL_ERROR "GCC PGO profile directory not found: ${DAYO_PGO_PROFILE_DIR}")
  endif()
  file(GLOB_RECURSE DAYO_GCC_PGO_PROFILES CONFIGURE_DEPENDS "${DAYO_PGO_PROFILE_DIR}/*.gcda")
  if(NOT DAYO_GCC_PGO_PROFILES)
    message(FATAL_ERROR "GCC PGO profile data not found in: ${DAYO_PGO_PROFILE_DIR}")
  endif()
endif()
if(DAYO_ENABLE_PGO_GENERATE)
  if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    find_program(DAYO_LLVM_PROFDATA_EXECUTABLE NAMES llvm-profdata REQUIRED)
  endif()
  file(MAKE_DIRECTORY "${DAYO_PGO_PROFILE_DIR}")
endif()

if(NOT DAYO_BACKEND STREQUAL "VULKAN")
  message(
    FATAL_ERROR
    "The native target currently supports DAYO_BACKEND=VULKAN. The original D3D12 source remains under MikuMikuDayo/src."
  )
endif()

if(DAYO_ENABLE_NATIVE_TUNING AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
  message(FATAL_ERROR "DAYO_ENABLE_NATIVE_TUNING is only supported on Linux")
endif()

if(DAYO_ENABLE_BOLT AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
  message(FATAL_ERROR "DAYO_ENABLE_BOLT is only supported on Linux")
endif()

find_package(Vulkan 1.3 QUIET)
if(NOT Vulkan_FOUND)
  if(NOT DAYO_FETCH_DEPENDENCIES)
    message(
      FATAL_ERROR
      "Vulkan development headers were not found. Install vulkan-headers or enable DAYO_FETCH_DEPENDENCIES."
    )
  endif()
  message(STATUS "System Vulkan headers not found; fetching Khronos Vulkan-Headers v1.4.321")
  FetchContent_Declare(
    vulkan_headers
    URL https://github.com/KhronosGroup/Vulkan-Headers/archive/refs/tags/v1.4.321.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  )
  FetchContent_MakeAvailable(vulkan_headers)
  find_library(DAYO_VULKAN_LOADER NAMES vulkan REQUIRED)
  if(NOT TARGET Vulkan::Vulkan)
    add_library(Vulkan::Vulkan UNKNOWN IMPORTED)
    set_target_properties(
      Vulkan::Vulkan
      PROPERTIES IMPORTED_LOCATION "${DAYO_VULKAN_LOADER}" INTERFACE_LINK_LIBRARIES Vulkan::Headers
    )
  endif()
endif()
find_package(SDL3 CONFIG QUIET)
if(NOT TARGET SDL3::SDL3)
  if(NOT DAYO_FETCH_DEPENDENCIES)
    message(FATAL_ERROR "SDL3 was not found. Install SDL3 or enable DAYO_FETCH_DEPENDENCIES")
  endif()
  message(STATUS "System SDL3 was not found; fetching SDL3 release-3.2.8")
  set(SDL_SHARED ON CACHE BOOL "" FORCE)
  set(SDL_STATIC OFF CACHE BOOL "" FORCE)
  set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
  set(SDL_TESTS OFF CACHE BOOL "" FORCE)
  set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(
    SDL3
    URL https://github.com/libsdl-org/SDL/archive/refs/tags/release-3.2.8.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  )
  FetchContent_MakeAvailable(SDL3)
endif()

find_path(DAYO_STB_INCLUDE_DIR stb_image.h PATH_SUFFIXES stb)
if(NOT DAYO_STB_INCLUDE_DIR)
  if(NOT DAYO_FETCH_DEPENDENCIES)
    message(FATAL_ERROR "stb_image.h was not found; install stb or enable DAYO_FETCH_DEPENDENCIES")
  endif()
  FetchContent_Declare(
    stb
    URL https://github.com/nothings/stb/archive/f0569113c93ad095470c54bf34a17b36646bbbb5.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  )
  FetchContent_MakeAvailable(stb)
  set(DAYO_STB_INCLUDE_DIR "${stb_SOURCE_DIR}")
endif()

include(cmake/LibMmd.cmake)

add_library(
  dayo_core
  src/core/asset.cpp
  src/core/denoiser.cpp
  src/core/effect.cpp
  src/core/ffmpeg_utils.cpp
  src/core/fx/fx_expr.cpp
  src/core/fx_debug.cpp
  src/core/fx/fx_size.cpp
  src/core/fx/fx_symbol.cpp
  src/core/cache_key.cpp
  src/core/image.cpp
  src/core/image_hdr.cpp
  src/core/audio_export.cpp
  src/core/video_export.cpp
  src/core/media.cpp
  src/core/model_execution.cpp
  src/core/editor.cpp
  src/core/output.cpp
  src/core/sequence_path.cpp
  src/core/profiling.cpp
  src/core/project.cpp
  src/core/scene.cpp
  src/core/upload_ring.cpp
  src/core/task_scheduler.cpp
  src/core/subayai_hair.cpp
  src/core/subayai_material.cpp
  src/core/fx/fx_condition.cpp
  src/core/fx/fx_controller_resolver.cpp
  src/core/fx/fx_material.cpp
  src/core/fx/fx_pass.cpp
  src/core/vmdayo.cpp
)
target_include_directories(dayo_core PUBLIC src)
target_include_directories(dayo_core PRIVATE "${DAYO_STB_INCLUDE_DIR}")
target_link_libraries(dayo_core PUBLIC SDL3::SDL3 mmd::core mmd::animation mmd::physics)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  set_source_files_properties(
    src/core/image.cpp
    PROPERTIES COMPILE_OPTIONS "-Wno-conversion;-Wno-unused-but-set-variable"
  )
  set_source_files_properties(src/core/media.cpp PROPERTIES COMPILE_OPTIONS "-Wno-conversion;-Wno-old-style-cast")
  set_source_files_properties(
    src/core/output.cpp
    PROPERTIES COMPILE_OPTIONS "-Wno-conversion;-Wno-missing-field-initializers"
  )
  set_source_files_properties(src/core/vmdayo.cpp PROPERTIES COMPILE_OPTIONS "-Wno-cpp;-Wno-deprecated-declarations")
  set_source_files_properties(
    src/core/effect.cpp
    PROPERTIES COMPILE_OPTIONS "-Wno-conversion;-Wno-shadow;-Wno-cpp;-Wno-deprecated-declarations"
  )
  set_source_files_properties(
    src/core/audio_export.cpp
    PROPERTIES COMPILE_OPTIONS "-Wno-conversion;-Wno-shadow;-Wno-deprecated-declarations"
  )
  set_source_files_properties(
    src/core/video_export.cpp
    PROPERTIES COMPILE_OPTIONS "-Wno-conversion;-Wno-shadow;-Wno-deprecated-declarations"
  )
  set_source_files_properties(src/core/ffmpeg_utils.cpp PROPERTIES COMPILE_OPTIONS "-Wno-deprecated-declarations")
  set_source_files_properties(src/core/project.cpp PROPERTIES COMPILE_OPTIONS "-Wno-cpp;-Wno-deprecated-declarations")
endif()

add_library(dayo_platform src/platform/sdl_platform.cpp)
target_include_directories(dayo_platform PUBLIC src)
target_link_libraries(dayo_platform PUBLIC SDL3::SDL3)

if(DAYO_ENABLE_VMA)
  find_path(DAYO_VMA_INCLUDE_DIR vk_mem_alloc.h PATH_SUFFIXES include)
  if(NOT DAYO_VMA_INCLUDE_DIR)
    if(NOT DAYO_FETCH_DEPENDENCIES)
      message(FATAL_ERROR "Vulkan Memory Allocator was not found; install VMA or enable DAYO_FETCH_DEPENDENCIES")
    endif()
    FetchContent_Declare(
      vulkan_memory_allocator
      URL https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator/archive/refs/tags/v3.3.0.tar.gz
      DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(vulkan_memory_allocator)
    set(DAYO_VMA_INCLUDE_DIR "${vulkan_memory_allocator_SOURCE_DIR}/include")
  endif()
endif()

add_library(
  dayo_fx
  src/fx/fx_catalog.cpp
  src/fx/fx_condition_runtime.cpp
  src/fx/fx_compiler.cpp
  src/fx/fx_resource_sizes.cpp
  src/fx/fx_preview_path.cpp
  src/fx/fx_resource_registry.cpp
  src/fx/fx_runtime_requirements.cpp
  src/fx/fx_scheduler.cpp
  src/fx/fx_shader_compiler.cpp
  src/fx/fx_shader_cache.cpp
  src/fx/fx_shader_source.cpp
  src/fx/fx_texture_cache.cpp
  src/fx/fx_watcher.cpp
)
target_include_directories(dayo_fx PUBLIC src)
target_link_libraries(dayo_fx PUBLIC dayo_core)

add_library(dayo_i18n STATIC src/ui/i18n.cpp)
target_include_directories(dayo_i18n PUBLIC src)

add_library(
  dayo_graphics
  src/graphics/bdpt_accumulation.cpp
  src/graphics/bdpt_runtime.cpp
  src/graphics/camera_matrices.cpp
  src/graphics/dayo_host_resources.cpp
  src/graphics/dayo_fx_runtime.cpp
  src/graphics/deformer_resource_registry.cpp
  src/graphics/fx_shared_resource_registry.cpp
  src/graphics/fx_debug_readback.cpp
  src/graphics/fx_material_gpu_runtime.cpp
  src/graphics/fx_material_scene_runtime.cpp
  src/graphics/device.cpp
  src/graphics/native_renderer.cpp
  src/graphics/native_oidn_provider.cpp
  src/graphics/native_dayo_environment_runtime.cpp
  src/graphics/output_sample_accumulator.cpp
  src/graphics/native_screen_runtime.cpp
  src/graphics/native_controller_runtime.cpp
  src/graphics/native_fx_global_variable_runtime.cpp
  src/graphics/native_scene_frame_runtime.cpp
  src/graphics/native_scene_data.cpp
  src/graphics/native_scene_derived_runtime.cpp
  src/graphics/native_scene_model_runtime.cpp
  src/graphics/native_scene_resource_store.cpp
  src/graphics/native_frame_constants.cpp
  src/graphics/native_scene_bindings.cpp
  src/graphics/native_scene_binding_runtime.cpp
  src/graphics/native_scene_resource_runtime.cpp
  src/graphics/sbt.cpp
  src/graphics/subayai_acceleration_structure.cpp
  src/graphics/subayai_deform.cpp
  src/graphics/subayai_geometry.cpp
  src/graphics/subayai_environment.cpp
  src/graphics/subayai_environment_runtime.cpp
  src/graphics/subayai_bindings.cpp
  src/graphics/subayai_light_sampling.cpp
  src/graphics/subayai_material_gpu.cpp
  src/graphics/subayai_material_runtime.cpp
  src/graphics/subayai_runtime.cpp
  src/graphics/fx_pipeline_runtime.cpp
  src/graphics/fx_resource_runtime.cpp
  src/graphics/native_fx_runtime.cpp
  src/graphics/vulkan/vulkan_device.cpp
  src/graphics/vulkan/vulkan_preview_temporal.cpp
  src/graphics/vulkan/vulkan_preview_quality.cpp
  src/graphics/vulkan/vulkan_acceleration_structure.cpp
  src/graphics/vulkan/vulkan_acceleration_resources.cpp
  src/graphics/vulkan/vulkan_command_list.cpp
  src/graphics/vulkan/vulkan_upload_context.cpp
  src/graphics/vulkan_fx_executor.cpp
  src/ui/i18n_platform.cpp
  src/ui/fonts.cpp
  src/ui/theme.cpp
)
target_include_directories(dayo_graphics PUBLIC src)
target_include_directories(dayo_graphics SYSTEM PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/third_party")
target_link_libraries(
  dayo_graphics
  PUBLIC dayo_fx dayo_core dayo_i18n Vulkan::Vulkan SDL3::SDL3
)
target_compile_definitions(dayo_graphics PRIVATE DAYO_ENABLE_VALIDATION=$<BOOL:${DAYO_ENABLE_VALIDATION}>)
if(DAYO_ENABLE_VMA)
  target_sources(dayo_graphics PRIVATE src/graphics/vulkan/vma_impl.cpp)
  target_include_directories(dayo_graphics SYSTEM PRIVATE "${DAYO_VMA_INCLUDE_DIR}")
  target_compile_definitions(dayo_graphics PUBLIC DAYO_ENABLE_VMA=1)
  set_source_files_properties(src/graphics/vulkan/vma_impl.cpp PROPERTIES COMPILE_OPTIONS "-w")
else()
  target_compile_definitions(dayo_graphics PUBLIC DAYO_ENABLE_VMA=0)
endif()

set(DAYO_HAS_BULLET 0)
if(DAYO_ENABLE_PHYSICS)
  find_package(Bullet QUIET)
  if(NOT Bullet_FOUND AND DAYO_FETCH_DEPENDENCIES)
    set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "" FORCE)
    set(BUILD_BULLET2_DEMOS OFF CACHE BOOL "" FORCE)
    set(BUILD_BULLET3 OFF CACHE BOOL "" FORCE)
    set(BUILD_EXTRAS OFF CACHE BOOL "" FORCE)
    set(BUILD_CPU_DEMOS OFF CACHE BOOL "" FORCE)
    set(BUILD_OPENGL3_DEMOS OFF CACHE BOOL "" FORCE)
    set(BUILD_UNIT_TESTS OFF CACHE BOOL "" FORCE)
    set(USE_GRAPHICAL_BENCHMARK OFF CACHE BOOL "" FORCE)
    set(INSTALL_LIBS OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
      bullet
      URL https://github.com/bulletphysics/bullet3/archive/refs/tags/3.25.tar.gz
      DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(bullet)
    set(BULLET_INCLUDE_DIRS "${bullet_SOURCE_DIR}/src")
    set(BULLET_LIBRARIES BulletDynamics BulletCollision LinearMath)
    set(Bullet_FOUND TRUE)
  endif()
  if(Bullet_FOUND)
    set(DAYO_HAS_BULLET 1)
    target_include_directories(dayo_core PRIVATE ${BULLET_INCLUDE_DIRS})
    target_link_libraries(dayo_core PUBLIC ${BULLET_LIBRARIES})
  endif()
endif()
target_compile_definitions(dayo_core PUBLIC DAYO_HAS_BULLET=${DAYO_HAS_BULLET})

include(cmake/CompileHlsl.cmake)
dayo_compile_hlsl(
  DAYO_PREVIEW_DEFORM_SPV
  SOURCE shaders/preview_deform.hlsl
  ENTRY PreviewDeform
  PROFILE cs_6_6
  STAGE comp
)
dayo_compile_hlsl(
  DAYO_PREVIEW_VERTEX_SPV
  SOURCE shaders/preview.hlsl
  ENTRY VS
  PROFILE vs_6_6
  STAGE vert
  DEPENDS shaders/preview_normal.hlsli shaders/preview_color.hlsli
)
dayo_compile_hlsl(
  DAYO_PREVIEW_EDGE_VERTEX_SPV
  SOURCE shaders/preview.hlsl
  ENTRY EdgeVS
  PROFILE vs_6_6
  STAGE vert
  DEPENDS shaders/preview_normal.hlsli shaders/preview_color.hlsli
)
dayo_compile_hlsl(
  DAYO_PREVIEW_SHADOW_VERTEX_SPV
  SOURCE shaders/preview.hlsl
  ENTRY ShadowVS
  PROFILE vs_6_6
  STAGE vert
  DEPENDS shaders/preview_normal.hlsli shaders/preview_color.hlsli
)
dayo_compile_hlsl(
  DAYO_PREVIEW_SHADOW_FRAGMENT_SPV
  SOURCE shaders/preview.hlsl
  ENTRY ShadowPS
  PROFILE ps_6_6
  STAGE frag
  DEPENDS shaders/preview_normal.hlsli shaders/preview_color.hlsli
)
dayo_compile_hlsl(
  DAYO_PREVIEW_BACKGROUND_VERTEX_SPV
  SOURCE shaders/preview_background.hlsl
  ENTRY BackgroundVS
  PROFILE vs_6_6
  STAGE vert
)
dayo_compile_hlsl(
  DAYO_PREVIEW_BACKGROUND_FRAGMENT_SPV
  SOURCE shaders/preview_background.hlsl
  ENTRY BackgroundPS
  PROFILE ps_6_6
  STAGE frag
)
dayo_compile_hlsl(
  DAYO_PREVIEW_NORMAL_FRAGMENT_SPV
  SOURCE shaders/preview.hlsl
  ENTRY NormalPS
  PROFILE ps_6_6
  STAGE frag
  DEPENDS shaders/preview_normal.hlsli shaders/preview_color.hlsli
)
dayo_compile_hlsl(
  DAYO_PREVIEW_MOTION_VERTEX_SPV
  SOURCE shaders/preview.hlsl
  ENTRY NormalMotionVS
  PROFILE vs_6_6
  STAGE vert
  DEPENDS shaders/preview_normal.hlsli shaders/preview_color.hlsli
)
dayo_compile_hlsl(
  DAYO_PREVIEW_MOTION_FRAGMENT_SPV
  SOURCE shaders/preview.hlsl
  ENTRY NormalMotionPS
  PROFILE ps_6_6
  STAGE frag
  DEPENDS shaders/preview_normal.hlsli shaders/preview_color.hlsli
)
dayo_compile_hlsl(
  DAYO_PREVIEW_PICK_FRAGMENT_SPV
  SOURCE shaders/preview.hlsl
  ENTRY NormalPickPS
  PROFILE ps_6_6
  STAGE frag
  DEPENDS shaders/preview_normal.hlsli shaders/preview_color.hlsli
)
dayo_compile_hlsl(
  DAYO_PREVIEW_AO_GTAO_SPV
  SOURCE shaders/preview_ao.hlsl
  ENTRY ComputeGtao
  PROFILE cs_6_6
  STAGE comp
  DEPENDS shaders/preview_normal.hlsli
)
dayo_compile_hlsl(
  DAYO_PREVIEW_AO_LEGACY_SPV
  SOURCE shaders/preview_ao.hlsl
  ENTRY ComputeLegacy
  PROFILE cs_6_6
  STAGE comp
  DEPENDS shaders/preview_normal.hlsli
)
dayo_compile_hlsl(
  DAYO_PREVIEW_AO_BLUR_SPV
  SOURCE shaders/preview_ao.hlsl
  ENTRY BlurAo
  PROFILE cs_6_6
  STAGE comp
  DEPENDS shaders/preview_normal.hlsli
)
dayo_compile_hlsl(
  DAYO_PREVIEW_AO16_GTAO_SPV
  SOURCE shaders/preview_ao16.hlsl
  ENTRY ComputeGtao
  PROFILE cs_6_6
  STAGE comp
  DEPENDS shaders/preview_ao.hlsl shaders/preview_normal.hlsli
)
dayo_compile_hlsl(
  DAYO_PREVIEW_AO16_LEGACY_SPV
  SOURCE shaders/preview_ao16.hlsl
  ENTRY ComputeLegacy
  PROFILE cs_6_6
  STAGE comp
  DEPENDS shaders/preview_ao.hlsl shaders/preview_normal.hlsli
)
dayo_compile_hlsl(
  DAYO_PREVIEW_AO16_BLUR_SPV
  SOURCE shaders/preview_ao16.hlsl
  ENTRY BlurAo
  PROFILE cs_6_6
  STAGE comp
  DEPENDS shaders/preview_ao.hlsl shaders/preview_normal.hlsli
)
dayo_compile_hlsl(
  DAYO_PREVIEW_AO32_GTAO_SPV
  SOURCE shaders/preview_ao32.hlsl
  ENTRY ComputeGtao
  PROFILE cs_6_6
  STAGE comp
  DEPENDS shaders/preview_ao.hlsl shaders/preview_normal.hlsli
)
dayo_compile_hlsl(
  DAYO_PREVIEW_AO32_LEGACY_SPV
  SOURCE shaders/preview_ao32.hlsl
  ENTRY ComputeLegacy
  PROFILE cs_6_6
  STAGE comp
  DEPENDS shaders/preview_ao.hlsl shaders/preview_normal.hlsli
)
dayo_compile_hlsl(
  DAYO_PREVIEW_AO32_BLUR_SPV
  SOURCE shaders/preview_ao32.hlsl
  ENTRY BlurAo
  PROFILE cs_6_6
  STAGE comp
  DEPENDS shaders/preview_ao.hlsl shaders/preview_normal.hlsli
)
dayo_compile_hlsl(
  DAYO_PREVIEW_TONEMAP_VERTEX_SPV
  SOURCE shaders/preview_tonemap.hlsl
  ENTRY VS
  PROFILE vs_6_6
  STAGE vert
  DEPENDS shaders/preview_color.hlsli
)
dayo_compile_hlsl(
  DAYO_PREVIEW_TONEMAP_FRAGMENT_SPV
  SOURCE shaders/preview_tonemap.hlsl
  ENTRY PS
  PROFILE ps_6_6
  STAGE frag
  DEPENDS shaders/preview_color.hlsli
)
dayo_compile_hlsl(
  DAYO_PREVIEW_CONTACT_SHADOW_SPV
  SOURCE shaders/preview_contact_shadow.hlsl
  ENTRY ContactShadow
  PROFILE cs_6_6
  STAGE comp
  DEPENDS
    shaders/preview_quality.hlsli
    shaders/preview_color.hlsli
    shaders/preview_normal.hlsli
    third_party/smaa/SMAA.hlsl
)
dayo_compile_hlsl(
  DAYO_PREVIEW_CONTACT_BLUR_SPV
  SOURCE shaders/preview_contact_shadow.hlsl
  ENTRY ContactBlur
  PROFILE cs_6_6
  STAGE comp
  DEPENDS
    shaders/preview_quality.hlsli
    shaders/preview_color.hlsli
    shaders/preview_normal.hlsli
    third_party/smaa/SMAA.hlsl
)
dayo_compile_hlsl(
  DAYO_PREVIEW_SCREEN_REFLECTION_SPV
  SOURCE shaders/preview_screen_space.hlsl
  ENTRY ScreenReflection
  PROFILE cs_6_6
  STAGE comp
  DEPENDS
    shaders/preview_quality.hlsli
    shaders/preview_color.hlsli
    shaders/preview_normal.hlsli
    third_party/smaa/SMAA.hlsl
)
dayo_compile_hlsl(
  DAYO_PREVIEW_SCREEN_COMPOSITE_SPV
  SOURCE shaders/preview_screen_space.hlsl
  ENTRY ScreenComposite
  PROFILE cs_6_6
  STAGE comp
  DEPENDS
    shaders/preview_quality.hlsli
    shaders/preview_color.hlsli
    shaders/preview_normal.hlsli
    third_party/smaa/SMAA.hlsl
)
dayo_compile_hlsl(
  DAYO_PREVIEW_TEMPORAL_RESOLVE_SPV
  SOURCE shaders/preview_postprocess.hlsl
  ENTRY TemporalResolve
  PROFILE cs_6_6
  STAGE comp
  DEPENDS
    shaders/preview_quality.hlsli
    shaders/preview_color.hlsli
    shaders/preview_normal.hlsli
    third_party/smaa/SMAA.hlsl
)
dayo_compile_hlsl(
  DAYO_PREVIEW_PREPARE_DISPLAY_SPV
  SOURCE shaders/preview_postprocess.hlsl
  ENTRY PrepareDisplay
  PROFILE cs_6_6
  STAGE comp
  DEPENDS
    shaders/preview_quality.hlsli
    shaders/preview_color.hlsli
    shaders/preview_normal.hlsli
    third_party/smaa/SMAA.hlsl
)
dayo_compile_hlsl(
  DAYO_PREVIEW_FXAA_RESOLVE_SPV
  SOURCE shaders/preview_postprocess.hlsl
  ENTRY FxaaResolve
  PROFILE cs_6_6
  STAGE comp
  DEPENDS
    shaders/preview_quality.hlsli
    shaders/preview_color.hlsli
    shaders/preview_normal.hlsli
    third_party/smaa/SMAA.hlsl
)
dayo_compile_hlsl(
  DAYO_PREVIEW_SMAA_EDGES_SPV
  SOURCE shaders/preview_smaa.hlsl
  ENTRY SmaaEdges
  PROFILE cs_6_6
  STAGE comp
  DEPENDS
    shaders/preview_quality.hlsli
    shaders/preview_color.hlsli
    shaders/preview_normal.hlsli
    third_party/smaa/SMAA.hlsl
)
dayo_compile_hlsl(
  DAYO_PREVIEW_SMAA_WEIGHTS_SPV
  SOURCE shaders/preview_smaa.hlsl
  ENTRY SmaaWeights
  PROFILE cs_6_6
  STAGE comp
  DEPENDS
    shaders/preview_quality.hlsli
    shaders/preview_color.hlsli
    shaders/preview_normal.hlsli
    third_party/smaa/SMAA.hlsl
)
dayo_compile_hlsl(
  DAYO_PREVIEW_SMAA_NEIGHBORHOOD_SPV
  SOURCE shaders/preview_smaa.hlsl
  ENTRY SmaaNeighborhood
  PROFILE cs_6_6
  STAGE comp
  DEPENDS
    shaders/preview_quality.hlsli
    shaders/preview_color.hlsli
    shaders/preview_normal.hlsli
    third_party/smaa/SMAA.hlsl
)
dayo_compile_hlsl(DAYO_PREVIEW_BLOOM_SPV SOURCE shaders/preview_bloom.hlsl ENTRY BloomFilter PROFILE cs_6_6 STAGE comp)
dayo_compile_hlsl(DAYO_PREVIEW_DOF_SPV SOURCE shaders/preview_dof.hlsl ENTRY DofFilter PROFILE cs_6_6 STAGE comp)
dayo_compile_hlsl(
  DAYO_PREVIEW_DOF32_SPV
  SOURCE shaders/preview_dof32.hlsl
  ENTRY DofFilter
  PROFILE cs_6_6
  STAGE comp
  DEPENDS shaders/preview_dof.hlsl
)
dayo_compile_hlsl(
  DAYO_PREVIEW_FRAGMENT_SPV
  SOURCE shaders/preview.hlsl
  ENTRY PS
  PROFILE ps_6_6
  STAGE frag
  DEPENDS shaders/preview_normal.hlsli shaders/preview_color.hlsli
)
dayo_compile_hlsl(DAYO_NATIVE_OUTPUT_VERTEX_SPV SOURCE shaders/native_output.hlsl ENTRY VS PROFILE vs_6_6 STAGE vert)
dayo_compile_hlsl(DAYO_NATIVE_OUTPUT_FRAGMENT_SPV SOURCE shaders/native_output.hlsl ENTRY PS PROFILE ps_6_6 STAGE frag)
# Recompile the adapter when the pinned upstream algorithms or math change.
set(DAYO_SKINNING_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/MikuMikuDayo/hlsl")
file(GLOB DAYO_SKINNING_HEADERS CONFIGURE_DEPENDS "${DAYO_SKINNING_INCLUDE_DIR}/*.hlsli")
if(EXISTS "${DAYO_SKINNING_INCLUDE_DIR}/skinning.hlsli" AND DAYO_DXC)
  dayo_compile_hlsl(
    DAYO_NATIVE_DEFORM_SPV
    SOURCE shaders/native_deform.hlsl
    ENTRY NativeDeform
    PROFILE cs_6_6
    STAGE comp
    INCLUDES "${DAYO_SKINNING_INCLUDE_DIR}"
    DEPENDS ${DAYO_SKINNING_HEADERS}
  )
else()
  set(DAYO_NATIVE_DEFORM_SPV "")
  message(STATUS "Native Dayo skinning requires fetched runtime headers and DXC; Preview remains available")
endif()

dayo_compile_hlsl(
  DAYO_NATIVE_ENVIRONMENT_EQUIRECT_SPV
  SOURCE shaders/native_environment_equirect.hlsl
  ENTRY EquirectToCube
  PROFILE cs_6_6
  STAGE comp
)
dayo_compile_hlsl(
  DAYO_NATIVE_ENVIRONMENT_PREFILTER_SPV
  SOURCE shaders/native_environment_prefilter.hlsl
  ENTRY PrefilterCube
  PROFILE cs_6_6
  STAGE comp
)
add_custom_target(
  dayo_shaders
  ALL
  DEPENDS
    ${DAYO_PREVIEW_VERTEX_SPV}
    ${DAYO_PREVIEW_DEFORM_SPV}
    ${DAYO_PREVIEW_EDGE_VERTEX_SPV}
    ${DAYO_PREVIEW_SHADOW_VERTEX_SPV}
    ${DAYO_PREVIEW_SHADOW_FRAGMENT_SPV}
    ${DAYO_PREVIEW_BACKGROUND_VERTEX_SPV}
    ${DAYO_PREVIEW_BACKGROUND_FRAGMENT_SPV}
    ${DAYO_PREVIEW_NORMAL_FRAGMENT_SPV}
    ${DAYO_PREVIEW_PICK_FRAGMENT_SPV}
    ${DAYO_PREVIEW_MOTION_VERTEX_SPV}
    ${DAYO_PREVIEW_MOTION_FRAGMENT_SPV}
    ${DAYO_PREVIEW_AO_GTAO_SPV}
    ${DAYO_PREVIEW_AO_LEGACY_SPV}
    ${DAYO_PREVIEW_AO_BLUR_SPV}
    ${DAYO_PREVIEW_AO16_GTAO_SPV}
    ${DAYO_PREVIEW_AO16_LEGACY_SPV}
    ${DAYO_PREVIEW_AO16_BLUR_SPV}
    ${DAYO_PREVIEW_AO32_GTAO_SPV}
    ${DAYO_PREVIEW_AO32_LEGACY_SPV}
    ${DAYO_PREVIEW_AO32_BLUR_SPV}
    ${DAYO_PREVIEW_TONEMAP_VERTEX_SPV}
    ${DAYO_PREVIEW_TONEMAP_FRAGMENT_SPV}
    ${DAYO_PREVIEW_CONTACT_SHADOW_SPV}
    ${DAYO_PREVIEW_CONTACT_BLUR_SPV}
    ${DAYO_PREVIEW_SCREEN_REFLECTION_SPV}
    ${DAYO_PREVIEW_SCREEN_COMPOSITE_SPV}
    ${DAYO_PREVIEW_TEMPORAL_RESOLVE_SPV}
    ${DAYO_PREVIEW_PREPARE_DISPLAY_SPV}
    ${DAYO_PREVIEW_FXAA_RESOLVE_SPV}
    ${DAYO_PREVIEW_SMAA_EDGES_SPV}
    ${DAYO_PREVIEW_SMAA_WEIGHTS_SPV}
    ${DAYO_PREVIEW_SMAA_NEIGHBORHOOD_SPV}
    ${DAYO_PREVIEW_BLOOM_SPV}
    ${DAYO_PREVIEW_DOF_SPV}
    ${DAYO_PREVIEW_DOF32_SPV}
    ${DAYO_PREVIEW_FRAGMENT_SPV}
    ${DAYO_NATIVE_OUTPUT_VERTEX_SPV}
    ${DAYO_NATIVE_OUTPUT_FRAGMENT_SPV}
    ${DAYO_NATIVE_DEFORM_SPV}
    ${DAYO_NATIVE_ENVIRONMENT_EQUIRECT_SPV}
    ${DAYO_NATIVE_ENVIRONMENT_PREFILTER_SPV}
)
add_dependencies(dayo_graphics dayo_shaders)
file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/shaders/native_environment_equirect.hlsl" DAYO_ENV_EQUIRECT_DIGEST)
file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/shaders/native_environment_prefilter.hlsl" DAYO_ENV_PREFILTER_DIGEST)
set_property(
  DIRECTORY
  APPEND
  PROPERTY CMAKE_CONFIGURE_DEPENDS shaders/native_environment_equirect.hlsl shaders/native_environment_prefilter.hlsl
)
target_compile_definitions(
  dayo_graphics
  PRIVATE
    DAYO_ENVIRONMENT_CACHE_VERSION="${DAYO_ENV_EQUIRECT_DIGEST}-${DAYO_ENV_PREFILTER_DIGEST}-samples-1-64-48-32-16-v1"
    DAYO_PREVIEW_VERTEX_SPV="${DAYO_PREVIEW_VERTEX_SPV}"
    DAYO_PREVIEW_DEFORM_SPV="${DAYO_PREVIEW_DEFORM_SPV}"
    DAYO_PREVIEW_EDGE_VERTEX_SPV="${DAYO_PREVIEW_EDGE_VERTEX_SPV}"
    DAYO_PREVIEW_SHADOW_VERTEX_SPV="${DAYO_PREVIEW_SHADOW_VERTEX_SPV}"
    DAYO_PREVIEW_SHADOW_FRAGMENT_SPV="${DAYO_PREVIEW_SHADOW_FRAGMENT_SPV}"
    DAYO_PREVIEW_BACKGROUND_VERTEX_SPV="${DAYO_PREVIEW_BACKGROUND_VERTEX_SPV}"
    DAYO_PREVIEW_BACKGROUND_FRAGMENT_SPV="${DAYO_PREVIEW_BACKGROUND_FRAGMENT_SPV}"
    DAYO_PREVIEW_NORMAL_FRAGMENT_SPV="${DAYO_PREVIEW_NORMAL_FRAGMENT_SPV}"
    DAYO_PREVIEW_PICK_FRAGMENT_SPV="${DAYO_PREVIEW_PICK_FRAGMENT_SPV}"
    DAYO_PREVIEW_MOTION_VERTEX_SPV="${DAYO_PREVIEW_MOTION_VERTEX_SPV}"
    DAYO_PREVIEW_MOTION_FRAGMENT_SPV="${DAYO_PREVIEW_MOTION_FRAGMENT_SPV}"
    DAYO_PREVIEW_AO_GTAO_SPV="${DAYO_PREVIEW_AO_GTAO_SPV}"
    DAYO_PREVIEW_AO_LEGACY_SPV="${DAYO_PREVIEW_AO_LEGACY_SPV}"
    DAYO_PREVIEW_AO_BLUR_SPV="${DAYO_PREVIEW_AO_BLUR_SPV}"
    DAYO_PREVIEW_AO16_GTAO_SPV="${DAYO_PREVIEW_AO16_GTAO_SPV}"
    DAYO_PREVIEW_AO16_LEGACY_SPV="${DAYO_PREVIEW_AO16_LEGACY_SPV}"
    DAYO_PREVIEW_AO16_BLUR_SPV="${DAYO_PREVIEW_AO16_BLUR_SPV}"
    DAYO_PREVIEW_AO32_GTAO_SPV="${DAYO_PREVIEW_AO32_GTAO_SPV}"
    DAYO_PREVIEW_AO32_LEGACY_SPV="${DAYO_PREVIEW_AO32_LEGACY_SPV}"
    DAYO_PREVIEW_AO32_BLUR_SPV="${DAYO_PREVIEW_AO32_BLUR_SPV}"
    DAYO_PREVIEW_TONEMAP_VERTEX_SPV="${DAYO_PREVIEW_TONEMAP_VERTEX_SPV}"
    DAYO_PREVIEW_TONEMAP_FRAGMENT_SPV="${DAYO_PREVIEW_TONEMAP_FRAGMENT_SPV}"
    DAYO_PREVIEW_CONTACT_SHADOW_SPV="${DAYO_PREVIEW_CONTACT_SHADOW_SPV}"
    DAYO_PREVIEW_CONTACT_BLUR_SPV="${DAYO_PREVIEW_CONTACT_BLUR_SPV}"
    DAYO_PREVIEW_SCREEN_REFLECTION_SPV="${DAYO_PREVIEW_SCREEN_REFLECTION_SPV}"
    DAYO_PREVIEW_SCREEN_COMPOSITE_SPV="${DAYO_PREVIEW_SCREEN_COMPOSITE_SPV}"
    DAYO_PREVIEW_TEMPORAL_RESOLVE_SPV="${DAYO_PREVIEW_TEMPORAL_RESOLVE_SPV}"
    DAYO_PREVIEW_PREPARE_DISPLAY_SPV="${DAYO_PREVIEW_PREPARE_DISPLAY_SPV}"
    DAYO_PREVIEW_FXAA_RESOLVE_SPV="${DAYO_PREVIEW_FXAA_RESOLVE_SPV}"
    DAYO_PREVIEW_SMAA_EDGES_SPV="${DAYO_PREVIEW_SMAA_EDGES_SPV}"
    DAYO_PREVIEW_SMAA_WEIGHTS_SPV="${DAYO_PREVIEW_SMAA_WEIGHTS_SPV}"
    DAYO_PREVIEW_SMAA_NEIGHBORHOOD_SPV="${DAYO_PREVIEW_SMAA_NEIGHBORHOOD_SPV}"
    DAYO_PREVIEW_BLOOM_SPV="${DAYO_PREVIEW_BLOOM_SPV}"
    DAYO_PREVIEW_DOF_SPV="${DAYO_PREVIEW_DOF_SPV}"
    DAYO_PREVIEW_DOF32_SPV="${DAYO_PREVIEW_DOF32_SPV}"
    DAYO_PREVIEW_FRAGMENT_SPV="${DAYO_PREVIEW_FRAGMENT_SPV}"
    DAYO_NATIVE_OUTPUT_VERTEX_SPV="${DAYO_NATIVE_OUTPUT_VERTEX_SPV}"
    DAYO_NATIVE_OUTPUT_FRAGMENT_SPV="${DAYO_NATIVE_OUTPUT_FRAGMENT_SPV}"
    DAYO_NATIVE_DEFORM_SPV="${DAYO_NATIVE_DEFORM_SPV}"
    DAYO_NATIVE_ENVIRONMENT_EQUIRECT_SPV="${DAYO_NATIVE_ENVIRONMENT_EQUIRECT_SPV}"
    DAYO_NATIVE_ENVIRONMENT_PREFILTER_SPV="${DAYO_NATIVE_ENVIRONMENT_PREFILTER_SPV}"
)

if(DAYO_ENABLE_IMGUI)
  if(NOT DAYO_FETCH_DEPENDENCIES)
    message(FATAL_ERROR "DAYO_ENABLE_IMGUI requires DAYO_FETCH_DEPENDENCIES in this source tree")
  endif()
  FetchContent_Declare(
    imgui
    URL https://github.com/ocornut/imgui/archive/refs/tags/v1.92.9-docking.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  )
  FetchContent_MakeAvailable(imgui)
  add_library(
    dayo_imgui
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp
  )
  target_include_directories(dayo_imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
  target_link_libraries(dayo_imgui PUBLIC SDL3::SDL3 Vulkan::Vulkan)
  target_link_libraries(dayo_graphics PUBLIC dayo_imgui)
  target_link_libraries(dayo_platform PUBLIC dayo_imgui)
  target_compile_definitions(dayo_graphics PUBLIC DAYO_HAS_IMGUI=1)
  target_sources(dayo_graphics PRIVATE src/ui/keyframe_editor.cpp)
  target_compile_definitions(dayo_platform PUBLIC DAYO_HAS_IMGUI=1)
else()
  target_compile_definitions(dayo_graphics PUBLIC DAYO_HAS_IMGUI=0)
  target_compile_definitions(dayo_platform PUBLIC DAYO_HAS_IMGUI=0)
endif()

set(DAYO_HAS_OIDN 0)
if(DAYO_ENABLE_OIDN)
  find_package(OpenImageDenoise CONFIG QUIET)
  if(OpenImageDenoise_FOUND)
    set(DAYO_HAS_OIDN 1)
  endif()
endif()
target_compile_definitions(dayo_core PUBLIC DAYO_HAS_OIDN=${DAYO_HAS_OIDN})
if(DAYO_HAS_OIDN)
  target_link_libraries(dayo_core PUBLIC OpenImageDenoise)
endif()

find_package(cereal CONFIG QUIET)
find_package(directxtex CONFIG QUIET)
set(DAYO_HAS_JSONNET 0)
find_package(jsonnet CONFIG QUIET)
if(NOT TARGET jsonnet::libjsonnet)
  find_path(DAYO_JSONNET_INCLUDE_DIR libjsonnet.h)
  find_library(DAYO_JSONNET_LIBRARY NAMES jsonnet)
  if(DAYO_JSONNET_INCLUDE_DIR AND DAYO_JSONNET_LIBRARY)
    add_library(jsonnet::libjsonnet UNKNOWN IMPORTED)
    set_target_properties(
      jsonnet::libjsonnet
      PROPERTIES IMPORTED_LOCATION "${DAYO_JSONNET_LIBRARY}" INTERFACE_INCLUDE_DIRECTORIES "${DAYO_JSONNET_INCLUDE_DIR}"
    )
  endif()
endif()
if(TARGET jsonnet::libjsonnet)
  set(DAYO_JSONNET_TARGET jsonnet::libjsonnet)
  set(DAYO_HAS_JSONNET 1)
elseif(DAYO_FETCH_DEPENDENCIES)
  set(BUILD_JSONNET ON CACHE BOOL "" FORCE)
  set(BUILD_JSONNETFMT OFF CACHE BOOL "" FORCE)
  set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(BUILD_STATIC_LIBS ON CACHE BOOL "" FORCE)
  set(USE_SYSTEM_GTEST OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(
    jsonnet_source
    URL https://github.com/google/jsonnet/archive/refs/tags/v0.21.0.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  )
  FetchContent_MakeAvailable(jsonnet_source)
  # Jsonnet publishes its bundled JSON headers to consumers. Treat them as third-party code.
  if(TARGET nlohmann_json AND NOT USE_SYSTEM_JSON)
    set_property(TARGET nlohmann_json PROPERTY SYSTEM TRUE)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
      # The bundled version includes ciso646, which emits a preprocessor warning in C++20.
      set_source_files_properties(
        src/app/application.cpp
        src/app/render_service.cpp
        src/app/rpc_server.cpp
        PROPERTIES COMPILE_OPTIONS "-Wno-cpp"
      )
    endif()
  endif()
  if(BUILD_TESTING)
    set_property(TEST regression_test DIRECTORY "${jsonnet_source_SOURCE_DIR}/test_suite" PROPERTY DISABLED TRUE)
  endif()
  set(DAYO_JSONNET_TARGET libjsonnet_static)
  set(DAYO_HAS_JSONNET 1)
endif()
target_compile_definitions(dayo_core PUBLIC DAYO_HAS_JSONNET=${DAYO_HAS_JSONNET})
if(DAYO_HAS_JSONNET)
  target_link_libraries(dayo_core PUBLIC ${DAYO_JSONNET_TARGET})
endif()
if(NOT TARGET nlohmann_json::nlohmann_json)
  find_package(nlohmann_json 3.6.1 QUIET)
endif()
if(NOT TARGET nlohmann_json::nlohmann_json AND DAYO_FETCH_DEPENDENCIES)
  FetchContent_Declare(
    nlohmann_json_source
    URL https://github.com/nlohmann/json/archive/refs/tags/v3.11.3.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  )
  FetchContent_MakeAvailable(nlohmann_json_source)
endif()
if(NOT TARGET nlohmann_json::nlohmann_json)
  message(FATAL_ERROR "nlohmann_json is required for .dayo project support")
endif()
target_link_libraries(dayo_core PUBLIC nlohmann_json::nlohmann_json)

set(DAYO_HAS_MEDIA 0)
if(DAYO_ENABLE_MEDIA)
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    pkg_check_modules(
      FFMPEG
      QUIET
      IMPORTED_TARGET
      libavcodec
      libavformat
      libavutil
      libswresample
      libswscale
    )
    if(FFMPEG_FOUND)
      set(DAYO_HAS_MEDIA 1)
    endif()
  endif()
endif()
target_compile_definitions(dayo_core PUBLIC DAYO_HAS_MEDIA=${DAYO_HAS_MEDIA})
if(DAYO_HAS_MEDIA)
  target_link_libraries(dayo_core PUBLIC PkgConfig::FFMPEG)
endif()

set(DAYO_HAS_OPENEXR 0)
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(OPENEXR QUIET IMPORTED_TARGET OpenEXR)
  if(OPENEXR_FOUND)
    set(DAYO_HAS_OPENEXR 1)
    target_link_libraries(dayo_core PUBLIC PkgConfig::OPENEXR)
  endif()
endif()
target_compile_definitions(dayo_core PUBLIC DAYO_HAS_OPENEXR=${DAYO_HAS_OPENEXR})

add_executable(
  mikumikudesu
  src/app/application.cpp
  src/app/render_service.cpp
  src/app/rpc_server.cpp
  src/app/asset_management.cpp
  src/app/scene_panel.cpp
  src/app/audio_export_command.cpp
  src/app/audio_export_job.cpp
  src/app/video_export_job.cpp
  src/app/main.cpp
)
target_include_directories(mikumikudesu PRIVATE src)
add_library(dayo_cli src/app/cli.cpp)
target_include_directories(dayo_cli PUBLIC src)
target_link_libraries(dayo_cli PRIVATE argparse::argparse)
target_compile_definitions(dayo_cli PRIVATE DAYO_VERSION="${PROJECT_VERSION}")
target_link_libraries(mikumikudesu PRIVATE dayo_cli dayo_core dayo_platform dayo_graphics)
target_compile_definitions(
  mikumikudesu
  PRIVATE DAYO_HAS_OIDN=${DAYO_HAS_OIDN} DAYO_HAS_MEDIA=${DAYO_HAS_MEDIA} DAYO_VERSION="${PROJECT_VERSION}"
)
if(DAYO_HAS_MEDIA)
  target_link_libraries(mikumikudesu PRIVATE PkgConfig::FFMPEG)
endif()

function(dayo_enable_warnings target)
  if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    return()
  endif()
  target_compile_options(
    ${target}
    PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow ${ARGN}
  )
  if(DAYO_WARNINGS_AS_ERRORS)
    target_compile_options(${target} PRIVATE -Werror)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
      target_compile_options(${target} PRIVATE -Wno-error=deprecated-literal-operator)
    endif()
  endif()
endfunction()
dayo_enable_warnings(dayo_i18n)
if(DAYO_BUILD_BENCHMARKS)
  add_executable(dayo_model_load_bench EXCLUDE_FROM_ALL tools/model_load_benchmark.cpp)
  target_link_libraries(dayo_model_load_bench PRIVATE dayo_core)
  dayo_enable_warnings(dayo_model_load_bench)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  set(
    DAYO_OPTIMIZATION_TARGETS
    dayo_core
    dayo_fx
    dayo_platform
    dayo_graphics
    dayo_cli
    mikumikudesu
  )
  foreach(target IN LISTS DAYO_OPTIMIZATION_TARGETS)
    dayo_enable_warnings(${target})
  endforeach()
  if(TARGET dayo_model_load_bench)
    list(APPEND DAYO_OPTIMIZATION_TARGETS dayo_model_load_bench)
  endif()
  # These are our source targets. System Bullet is precompiled and deliberately
  # remains outside the tuning list.
  list(APPEND DAYO_OPTIMIZATION_TARGETS mmd_core mmd_animation mmd_physics)
  foreach(target IN LISTS DAYO_OPTIMIZATION_TARGETS)
    if(NOT TARGET ${target})
      continue()
    endif()
    get_target_property(DAYO_OPTIMIZATION_IMPORTED ${target} IMPORTED)
    if(DAYO_OPTIMIZATION_IMPORTED)
      continue()
    endif()
    if(DAYO_ENABLE_NATIVE_TUNING)
      target_compile_options(${target} PRIVATE -march=native -mtune=native)
    endif()
    if(DAYO_ENABLE_THIN_LTO)
      target_compile_options(${target} PRIVATE -flto=thin)
      target_link_options(${target} PUBLIC -flto=thin)
    endif()
    # The benchmark measures the optimized libraries. Its separate main must
    # not consume the application's main profile or add conflicting counters.
    if(target STREQUAL "dayo_model_load_bench")
      continue()
    endif()
    if(DAYO_ENABLE_PGO_GENERATE)
      if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        target_compile_options(${target} PRIVATE "-fprofile-instr-generate=${DAYO_PGO_PROFILE_DIR}/%p.profraw")
        target_link_options(${target} PUBLIC "-fprofile-instr-generate=${DAYO_PGO_PROFILE_DIR}/%p.profraw")
      else()
        target_compile_options(${target} PRIVATE "-fprofile-generate=${DAYO_PGO_PROFILE_DIR}")
        target_link_options(${target} PUBLIC "-fprofile-generate=${DAYO_PGO_PROFILE_DIR}")
      endif()
    elseif(DAYO_ENABLE_PGO_USE)
      if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        target_compile_options(${target} PRIVATE "-fprofile-instr-use=${DAYO_CLANG_PGO_PROFILE}")
      else()
        target_compile_options(${target} PRIVATE "-fprofile-use=${DAYO_PGO_PROFILE_DIR}" -fprofile-correction)
        target_link_options(${target} PUBLIC "-fprofile-use=${DAYO_PGO_PROFILE_DIR}")
      endif()
    endif()
  endforeach()
  target_compile_options(dayo_graphics PRIVATE -Wno-missing-field-initializers)
endif()

if(DAYO_ENABLE_BOLT)
  if(NOT DAYO_BOLT_PROFILE)
    message(FATAL_ERROR "DAYO_ENABLE_BOLT requires DAYO_BOLT_PROFILE=/path/to/profile.fdata")
  endif()
  if(NOT DAYO_BOLT_EXECUTABLE)
    find_program(DAYO_BOLT_EXECUTABLE NAMES llvm-bolt bolt REQUIRED)
  endif()
  target_link_options(mikumikudesu PRIVATE LINKER:--emit-relocs)
  add_custom_command(
    TARGET mikumikudesu
    POST_BUILD
    COMMAND
      "${DAYO_BOLT_EXECUTABLE}" "$<TARGET_FILE:mikumikudesu>" -o "$<TARGET_FILE_DIR:mikumikudesu>/mikumikudesu.bolt"
      -data "${DAYO_BOLT_PROFILE}" -reorder-blocks=ext-tsp -reorder-functions=hfsort+ -split-functions -split-all-cold
    VERBATIM
    COMMENT "Optimizing mikumikudesu with LLVM BOLT"
  )
endif()

if(DAYO_ENABLE_BOLT)
  install(PROGRAMS "$<TARGET_FILE_DIR:mikumikudesu>/mikumikudesu.bolt" DESTINATION bin RENAME mikumikudesu)
else()
  install(TARGETS mikumikudesu RUNTIME DESTINATION bin)
endif()
install(DIRECTORY assets/fonts/ DESTINATION share/mikumikudesu/fonts)
include(cmake/InstallMikuMikuDayo.cmake)
if(DAYO_ENABLE_PGO_GENERATE AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
  add_custom_target(
    dayo_pgo_merge
    COMMAND
      "${CMAKE_COMMAND}" "-DLLVM_PROFDATA=${DAYO_LLVM_PROFDATA_EXECUTABLE}" "-DPGO_PROFILE_DIR=${DAYO_PGO_PROFILE_DIR}"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/MergePgoProfiles.cmake"
    DEPENDS mikumikudesu
    USES_TERMINAL
    COMMENT "Merging Clang PGO profiles"
  )
endif()

if(BUILD_TESTING)
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  add_test(NAME upstream_fetch COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/fetch_mikumikudayo_tests.py")
  add_executable(dayo_i18n_tests tests/i18n_tests.cpp)
  target_link_libraries(dayo_i18n_tests PRIVATE dayo_i18n)
  dayo_enable_warnings(dayo_i18n_tests)
  add_test(NAME i18n COMMAND dayo_i18n_tests)
  add_test(NAME i18n_catalog COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/i18n_catalog_tests.py")
  add_library(dayo_test_assets STATIC tests/test_assets.cpp)
  dayo_enable_warnings(dayo_test_assets)
  add_executable(dayo_cli_tests tests/cli_tests.cpp)
  target_link_libraries(dayo_cli_tests PRIVATE dayo_cli)
  add_executable(dayo_preview_effects_tests tests/preview_effects_tests.cpp)
  target_link_libraries(dayo_preview_effects_tests PRIVATE dayo_core)
  dayo_enable_warnings(dayo_preview_effects_tests)
  add_test(NAME preview_effect_settings COMMAND dayo_preview_effects_tests)

  add_executable(dayo_image_block_tests tests/image_block_tests.cpp)
  target_link_libraries(dayo_image_block_tests PRIVATE dayo_core dayo_test_assets)
  dayo_enable_warnings(dayo_image_block_tests)
  add_test(NAME image_blocks COMMAND dayo_image_block_tests)
  add_executable(dayo_core_tests tests/core_tests.cpp)
  target_link_libraries(dayo_core_tests PRIVATE dayo_core dayo_test_assets)
  add_executable(dayo_interpolation_bezier_tests tests/interpolation_bezier_tests.cpp)
  target_include_directories(dayo_interpolation_bezier_tests PRIVATE src)
  dayo_enable_warnings(dayo_interpolation_bezier_tests)
  add_executable(dayo_viewport_navigation_tests tests/viewport_navigation_tests.cpp)
  target_include_directories(dayo_viewport_navigation_tests PRIVATE src)
  dayo_enable_warnings(dayo_viewport_navigation_tests)
  if(DAYO_ENABLE_IMGUI)
    add_executable(dayo_viewport_interaction_tests tests/viewport_interaction_tests.cpp)
    target_include_directories(dayo_viewport_interaction_tests PRIVATE src)
    target_link_libraries(dayo_viewport_interaction_tests PRIVATE dayo_imgui)
    dayo_enable_warnings(dayo_viewport_interaction_tests)
    add_test(NAME viewport_interaction COMMAND dayo_viewport_interaction_tests)
    add_executable(dayo_keyframe_editor_tests tests/keyframe_editor_tests.cpp src/ui/keyframe_editor.cpp)
    target_link_libraries(dayo_keyframe_editor_tests PRIVATE dayo_core dayo_imgui dayo_i18n)
    dayo_enable_warnings(dayo_keyframe_editor_tests)
    add_test(NAME keyframe_editor COMMAND dayo_keyframe_editor_tests)
  endif()
  add_executable(
    dayo_interpolation_commit_tests
    tests/interpolation_commit_tests.cpp
    src/editor/editor_session.cpp
    src/editor/editor_operation.cpp
    src/editor/motion_key_id.cpp
    src/editor/selection.cpp
    src/editor/interpolation_window.cpp
    src/editor/material_window.cpp
  )
  target_link_libraries(dayo_interpolation_commit_tests PRIVATE dayo_core)
  dayo_enable_warnings(dayo_interpolation_commit_tests)
  add_test(NAME interpolation_commit COMMAND dayo_interpolation_commit_tests)

  get_target_property(DAYO_APPLICATION_TEST_SOURCES mikumikudesu SOURCES)
  list(REMOVE_ITEM DAYO_APPLICATION_TEST_SOURCES src/app/main.cpp)
  add_executable(dayo_application_cache_tests tests/application_cache_tests.cpp ${DAYO_APPLICATION_TEST_SOURCES})
  target_link_libraries(dayo_application_cache_tests PRIVATE dayo_cli dayo_core dayo_platform dayo_graphics)
  target_compile_definitions(
    dayo_application_cache_tests
    PRIVATE DAYO_HAS_OIDN=${DAYO_HAS_OIDN} DAYO_HAS_MEDIA=${DAYO_HAS_MEDIA} DAYO_VERSION="${PROJECT_VERSION}"
  )
  if(DAYO_HAS_MEDIA)
    target_link_libraries(dayo_application_cache_tests PRIVATE PkgConfig::FFMPEG)
  endif()
  dayo_enable_warnings(dayo_application_cache_tests)
  add_test(NAME application_native_cache COMMAND dayo_application_cache_tests)

  add_executable(dayo_output_tests tests/output_tests.cpp)
  target_link_libraries(dayo_output_tests PRIVATE dayo_core)
  add_executable(dayo_video_export_job_tests tests/video_export_job_tests.cpp src/app/video_export_job.cpp)
  target_link_libraries(dayo_video_export_job_tests PRIVATE dayo_core)
  dayo_enable_warnings(dayo_video_export_job_tests)
  add_executable(dayo_upload_ring_tests tests/upload_ring_tests.cpp)
  target_link_libraries(dayo_upload_ring_tests PRIVATE dayo_core)
  add_executable(dayo_preview_tests tests/preview_render_tests.cpp)
  target_include_directories(dayo_preview_tests PRIVATE src)
  target_link_libraries(dayo_preview_tests PRIVATE dayo_platform dayo_graphics)
  dayo_enable_warnings(dayo_preview_tests)
  dayo_enable_warnings(dayo_cli_tests)
  dayo_enable_warnings(dayo_core_tests)
  dayo_enable_warnings(dayo_output_tests)

  add_executable(dayo_graph_device_tests tests/graph_device_tests.cpp)
  target_include_directories(dayo_graph_device_tests PRIVATE src)
  target_link_libraries(dayo_graph_device_tests PRIVATE dayo_graphics)
  dayo_enable_warnings(dayo_graph_device_tests)

  add_executable(dayo_upstream_compat_tests tests/upstream_compat_tests.cpp)
  target_include_directories(dayo_upstream_compat_tests PRIVATE src)
  target_link_libraries(dayo_upstream_compat_tests PRIVATE dayo_fx dayo_graphics)
  target_compile_definitions(dayo_upstream_compat_tests PRIVATE DAYO_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  add_executable(dayo_fx_executor_tests tests/fx_executor_tests.cpp)
  target_include_directories(dayo_fx_executor_tests PRIVATE src)
  target_link_libraries(dayo_fx_executor_tests PRIVATE dayo_test_assets dayo_fx dayo_graphics)
  dayo_enable_warnings(dayo_upstream_compat_tests)
  dayo_enable_warnings(dayo_fx_executor_tests)

  add_executable(dayo_fx_linker_tests tests/fx_linker_tests.cpp)
  target_link_libraries(dayo_fx_linker_tests PRIVATE dayo_core)
  dayo_enable_warnings(dayo_fx_linker_tests -Wno-missing-field-initializers)

  add_executable(dayo_fx_semantic_tests tests/fx_semantic_tests.cpp)
  target_link_libraries(dayo_fx_semantic_tests PRIVATE dayo_core)
  dayo_enable_warnings(dayo_fx_semantic_tests)

  add_executable(dayo_subayai_bdpt_tests tests/subayai_bdpt_tests.cpp)
  target_include_directories(dayo_subayai_bdpt_tests PRIVATE src)
  target_link_libraries(dayo_subayai_bdpt_tests PRIVATE dayo_core dayo_graphics)
  target_compile_definitions(dayo_subayai_bdpt_tests PRIVATE DAYO_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  dayo_enable_warnings(dayo_subayai_bdpt_tests)

  add_executable(dayo_native_renderer_tests tests/native_renderer_tests.cpp)
  target_include_directories(dayo_native_renderer_tests PRIVATE src)
  target_link_libraries(dayo_native_renderer_tests PRIVATE dayo_graphics)
  dayo_enable_warnings(dayo_native_renderer_tests)

  add_test(NAME core COMMAND dayo_core_tests)
  add_test(NAME interpolation_bezier COMMAND dayo_interpolation_bezier_tests)
  add_test(NAME viewport_navigation COMMAND dayo_viewport_navigation_tests)
  add_test(NAME output COMMAND dayo_output_tests)
  add_test(NAME video_export_job COMMAND dayo_video_export_job_tests)
  set_tests_properties(video_export_job PROPERTIES TIMEOUT 20)
  add_test(NAME cli COMMAND dayo_cli_tests)
  add_test(NAME cli_help COMMAND mikumikudesu --help)
  add_test(NAME cli_version COMMAND mikumikudesu --version)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_test(
      NAME renderer_api
      COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/tests/renderer_api_tests.py" $<TARGET_FILE:mikumikudesu>
    )
    set_tests_properties(renderer_api PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)
  endif()
  add_test(NAME fx_linker COMMAND dayo_fx_linker_tests)
  add_test(NAME fx_semantic COMMAND dayo_fx_semantic_tests)
  add_test(NAME fx_executor COMMAND dayo_fx_executor_tests)
  add_test(NAME upload_ring COMMAND dayo_upload_ring_tests)
  add_test(NAME graph_device COMMAND dayo_graph_device_tests)
  set_tests_properties(graph_device PROPERTIES TIMEOUT 20)
  add_test(NAME subayai_bdpt COMMAND dayo_subayai_bdpt_tests)
  add_test(NAME native_renderer COMMAND dayo_native_renderer_tests)
  add_test(NAME upstream_compat COMMAND dayo_upstream_compat_tests)
  set_tests_properties(upstream_compat PROPERTIES LABELS "upstream" TIMEOUT 180)
  add_test(NAME vulkan_probe COMMAND mikumikudesu --probe --hidden)
  add_test(NAME preview_render COMMAND dayo_preview_tests)
  set_tests_properties(vulkan_probe PROPERTIES TIMEOUT 60)
  add_test(NAME preview_render_high COMMAND dayo_preview_tests --high)
  add_test(NAME preview_render_async COMMAND dayo_preview_tests --async-compute)
  add_test(NAME preview_dof_edge_1080p COMMAND dayo_preview_tests --high)
  set_tests_properties(
    preview_dof_edge_1080p
    PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE ENVIRONMENT "VK_LAYER_VALIDATE_SYNC=1;DAYO_TEST_DOF_EDGE=1"
  )
  set_tests_properties(
    preview_render
    preview_render_high
    preview_render_async
    PROPERTIES TIMEOUT 40 RUN_SERIAL TRUE ENVIRONMENT "VK_LAYER_VALIDATE_SYNC=1"
  )
  if(DAYO_HAS_MEDIA)
    add_executable(dayo_media_decode_tests tests/media_decode_tests.cpp)
    target_link_libraries(dayo_media_decode_tests PRIVATE dayo_core)
    target_link_options(dayo_media_decode_tests PRIVATE -Wl,--wrap=av_seek_frame -Wl,--wrap=avcodec_send_packet)
    dayo_enable_warnings(dayo_media_decode_tests)
    add_test(
      NAME media_decode
      COMMAND
        "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/media_decode_tests.py"
        "$<TARGET_FILE:dayo_media_decode_tests>"
    )
    set_tests_properties(media_decode PROPERTIES TIMEOUT 60)
    add_test(
      NAME audio_export_cli
      COMMAND bash "${CMAKE_SOURCE_DIR}/tests/audio_export_cli.sh" "$<TARGET_FILE:mikumikudesu>"
    )
    set_tests_properties(audio_export_cli PROPERTIES TIMEOUT 20)
    add_test(
      NAME video_export_cli
      COMMAND bash "${CMAKE_SOURCE_DIR}/tests/video_export_cli.sh" "$<TARGET_FILE:mikumikudesu>"
    )
    set_tests_properties(video_export_cli PROPERTIES TIMEOUT 60)
  endif()
endif()

if(DAYO_ENABLE_SANITIZERS)
  if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    message(FATAL_ERROR "DAYO_ENABLE_SANITIZERS requires GCC or Clang")
  endif()
  set(DAYO_SANITIZER_COMPILE_OPTIONS -fsanitize=address,undefined -fno-omit-frame-pointer)
  set(DAYO_SANITIZER_LINK_OPTIONS -fsanitize=address,undefined)
  set(
    DAYO_SANITIZER_EXECUTABLES
    mikumikudesu
    dayo_application_cache_tests
    dayo_model_load_bench
    dayo_cli_tests
    dayo_core_tests
    dayo_image_block_tests
    dayo_interpolation_commit_tests
    dayo_keyframe_editor_tests
    dayo_i18n_tests
    dayo_output_tests
    dayo_video_export_job_tests
    dayo_media_decode_tests
    dayo_fx_executor_tests
    dayo_upload_ring_tests
    dayo_preview_effects_tests
    dayo_preview_tests
    dayo_graph_device_tests
    dayo_upstream_compat_tests
    dayo_fx_linker_tests
    dayo_fx_semantic_tests
    dayo_subayai_bdpt_tests
    dayo_native_renderer_tests
  )
  foreach(
    target
    IN
    ITEMS dayo_i18n dayo_core dayo_fx dayo_platform dayo_graphics dayo_test_assets mmd_core mmd_animation mmd_physics
  )
    if(TARGET ${target})
      get_target_property(DAYO_SANITIZER_IMPORTED ${target} IMPORTED)
      if(NOT DAYO_SANITIZER_IMPORTED)
        target_compile_options(${target} PRIVATE ${DAYO_SANITIZER_COMPILE_OPTIONS})
        target_link_options(${target} INTERFACE ${DAYO_SANITIZER_LINK_OPTIONS})
      endif()
    endif()
  endforeach()
  foreach(target IN LISTS DAYO_SANITIZER_EXECUTABLES)
    if(TARGET ${target})
      target_compile_options(${target} PRIVATE ${DAYO_SANITIZER_COMPILE_OPTIONS})
      target_link_options(${target} PRIVATE ${DAYO_SANITIZER_LINK_OPTIONS})
    endif()
  endforeach()
endif()

message(STATUS "MikuMikuDayo upstream baseline: ${DAYO_UPSTREAM_VERSION}")
message(STATUS "mikumikudesu backend: ${DAYO_BACKEND}")
message(STATUS "Dear ImGui: ${DAYO_ENABLE_IMGUI}")
message(STATUS "OIDN detected: ${DAYO_HAS_OIDN} (CPU always preferred; HIP is runtime-optional)")
message(STATUS "FFmpeg detected: ${DAYO_HAS_MEDIA}")
message(STATUS "libmmd physics API: enabled; runtime physics: ${DAYO_ENABLE_PHYSICS}")
message(STATUS "cereal detected: ${cereal_FOUND}")
message(STATUS "DirectXTex detected: ${directxtex_FOUND}")
message(STATUS "Jsonnet effects: ${DAYO_HAS_JSONNET}")

option(DAYO_BUILD_API_GATEWAY "Build the standalone Oat++ renderer gateway" OFF)
if(DAYO_BUILD_API_GATEWAY)
  add_subdirectory(src/gateway)
endif()
