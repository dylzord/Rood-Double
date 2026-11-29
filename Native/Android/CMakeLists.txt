cmake_minimum_required(VERSION 3.24)
project(RoodDouble LANGUAGES C CXX ASM)

set(CMAKE_C_STANDARD 17)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_VULKAN ON CACHE BOOL "" FORCE)
set(SDL_GPU OFF CACHE BOOL "" FORCE)
add_subdirectory("${ROOD_SDL}" sdl EXCLUDE_FROM_ALL)

set(SFIZZ_JACK OFF CACHE BOOL "" FORCE)
set(SFIZZ_RENDER OFF CACHE BOOL "" FORCE)
set(SFIZZ_DEVTOOLS OFF CACHE BOOL "" FORCE)
set(SFIZZ_TESTS OFF CACHE BOOL "" FORCE)
set(SFIZZ_SHARED OFF CACHE BOOL "" FORCE)
set(SFIZZ_USE_SNDFILE OFF CACHE BOOL "" FORCE)
set(SFIZZ_USE_SYSTEM_ABSEIL OFF CACHE BOOL "" FORCE)
set(CMAKE_CXX_STANDARD 17)
add_subdirectory("${ROOD_SFIZZ}" sfizz EXCLUDE_FROM_ALL)
set(CMAKE_CXX_STANDARD 23)
# Clang 21 rejects a redundant `template` on non-template queue methods in
# the bundled version of atomic_queue.
target_compile_options(sfizz_internal PRIVATE -Wno-missing-template-arg-list-after-template-kw
    "-fmacro-prefix-map=${ROOD_SFIZZ}=sfizz")
target_compile_options(sfizz_static PRIVATE "-fmacro-prefix-map=${ROOD_SFIZZ}=sfizz")

# Keep a redundant completion in sfizz's sample loader from escaping its worker
# thread. Generate the patched header in the build tree so the dependency cache
# remains reusable and clean builds use the same recovery.
set(sfizz_thread_pool "${ROOD_SFIZZ}/external/threadpool/ThreadPool.h")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${sfizz_thread_pool}")
file(READ "${sfizz_thread_pool}" sfizz_thread_pool_header)
set(sfizz_task_call "                    task();")
string(FIND "${sfizz_thread_pool_header}" "${sfizz_task_call}" sfizz_task_offset)
if(sfizz_task_offset EQUAL -1 OR NOT sfizz_thread_pool_header MATCHES "#include <future>")
  message(FATAL_ERROR "sfizz ThreadPool.h changed. Update the audio worker recovery.")
endif()
string(REPLACE "#include <future>" "#include <future>\n#include <android/log.h>"
    sfizz_thread_pool_header "${sfizz_thread_pool_header}")
string(REPLACE "${sfizz_task_call}" [=[
                    try {
                        task();
                    } catch (const std::future_error& error) {
                        if (error.code() != std::make_error_code(std::future_errc::promise_already_satisfied))
                            throw;
                        __android_log_write(ANDROID_LOG_WARN, "RoodDouble",
                            "sfizz audio task completion was already recorded");
                    }]=] sfizz_thread_pool_header "${sfizz_thread_pool_header}")
set(sfizz_recovery_dir "${CMAKE_CURRENT_BINARY_DIR}/sfizz-recovery")
file(CONFIGURE OUTPUT "${sfizz_recovery_dir}/ThreadPool.h"
    CONTENT "${sfizz_thread_pool_header}" @ONLY)
target_include_directories(sfizz_internal BEFORE PRIVATE "${sfizz_recovery_dir}")

set(ENABLE_WEBM_PARSER OFF CACHE BOOL "" FORCE)
set(ENABLE_WEBMINFO OFF CACHE BOOL "" FORCE)
set(ENABLE_WEBMTS OFF CACHE BOOL "" FORCE)
set(ENABLE_SAMPLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ENABLE_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory("${ROOD_WEBM}" webm EXCLUDE_FROM_ALL)

include("${ROOD_NATIVE}/sources.cmake")
if(NOT ROOD_PYTHON)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  set(ROOD_PYTHON "${Python3_EXECUTABLE}")
endif()
find_program(ROOD_GLSLC glslc HINTS "${CMAKE_ANDROID_NDK}/shader-tools/windows-x86_64"
    "${CMAKE_ANDROID_NDK}/shader-tools/linux-x86_64"
    "${CMAKE_ANDROID_NDK}/shader-tools/darwin-x86_64" REQUIRED)
set(shader_dir "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(shader_script "${CMAKE_CURRENT_SOURCE_DIR}/../../tools/render/compile_shaders.py")
set(shader_source "${CMAKE_CURRENT_SOURCE_DIR}/../Engine/shaders")
add_custom_command(
    OUTPUT "${shader_dir}/vk_shaders.h" "${shader_dir}/vk_shaders_digest.h"
    COMMAND "${ROOD_PYTHON}" "${shader_script}" --android --compiler "${ROOD_GLSLC}"
            --output "${shader_dir}"
    DEPENDS "${shader_script}" "${shader_source}/raster.comp"
            "${shader_source}/display.comp" "${shader_source}/vram.comp"
            "${shader_source}/vram_display.comp"
    VERBATIM)
add_library(rood SHARED ${ROOD_SOURCES}
    "${shader_dir}/vk_shaders.h" "${shader_dir}/vk_shaders_digest.h"
    cpp/AndroidMain.cpp cpp/GameFiber.cpp cpp/Fiber.S cpp/HdUi.cpp cpp/Platform.cpp
    cpp/StatusPanel.c cpp/GearSwap.c cpp/ComboHelper.cpp cpp/DiscImport.cpp)
target_include_directories(rood PRIVATE cpp "${shader_dir}"
    "${ROOD_JSON}/single_include"
    "${ROOD_SFIZZ}/external/st_audiofile/thirdparty/dr_libs" "${ROOD_DAV1D}/include"
    "${ROOD_DAV1D_CONFIG}/include" "${ROOD_WEBM}")
foreach(part Engine Content Game)
  target_include_directories(rood PRIVATE
    "${ROOD_NATIVE}/${part}" "${ROOD_NATIVE}/${part}/include" "${ROOD_NATIVE}/${part}/src")
endforeach()
target_compile_definitions(rood PRIVATE ROOD_ANDROID)
target_compile_options(rood PRIVATE -fms-extensions -fno-strict-aliasing "$<$<COMPILE_LANGUAGE:CXX>:-fsigned-char>"
    "$<$<COMPILE_LANGUAGE:C>:-funsigned-char;-Wno-error=int-conversion;-Wno-error=incompatible-pointer-types;-Wno-error=incompatible-function-pointer-types;-Wno-error=implicit-function-declaration;-Wno-error=implicit-int;-Wno-error=return-type>")
target_link_options(rood PRIVATE -Wl,--no-undefined)
target_link_libraries(rood PRIVATE SDL3::SDL3-static sfizz_static webm
    "${ROOD_DAV1D_CONFIG}/src/libdav1d.a" android log)
