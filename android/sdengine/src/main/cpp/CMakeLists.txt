cmake_minimum_required(VERSION 3.22.1)
project(obsidian_sd LANGUAGES C CXX)

# ---------------------------------------------------------------------------
# On-device image generation: stable-diffusion.cpp -> libobsidian_sd.so
#
# Lives in its own Gradle module because stable-diffusion.cpp vendors its own
# copy of ggml, and llama.cpp (the app module) already owns a target called
# "ggml"; one CMake project cannot hold two targets with the same name.
#
# Both sources are pinned: the tag below is the last one before upstream
# rewrote its C API (sd_ctx_params_t / new_sd_ctx / generate_image), and ggml
# is the exact submodule commit that tag points at.
# ---------------------------------------------------------------------------
set(SD_TAG "master-684-138da14")
set(GGML_SHA "0ce7ad348a3151e1da9f65d962044546bcaad421")

# Everything is linked into one shared library.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

set(OBS_DEPS "${CMAKE_BINARY_DIR}/_deps")

function(obsidian_fetch name url)
    if(NOT EXISTS "${OBS_DEPS}/${name}.tar.gz")
        message(STATUS "obsidian_sd: downloading ${name}")
        file(DOWNLOAD "${url}" "${OBS_DEPS}/${name}.tar.gz" STATUS dl_status TLS_VERIFY ON)
        list(GET dl_status 0 dl_code)
        list(GET dl_status 1 dl_message)
        if(NOT dl_code EQUAL 0)
            file(REMOVE "${OBS_DEPS}/${name}.tar.gz")
            message(FATAL_ERROR "obsidian_sd: cannot download ${url}: ${dl_message}")
        endif()
    endif()
endfunction()

# Extracts <name>.tar.gz into ${out_dir} and strips the single GitHub top folder.
function(obsidian_unpack name out_dir)
    if(EXISTS "${out_dir}/CMakeLists.txt")
        return()
    endif()
    set(stage "${OBS_DEPS}/stage_${name}")
    file(REMOVE_RECURSE "${stage}")
    file(MAKE_DIRECTORY "${stage}")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E tar xzf "${OBS_DEPS}/${name}.tar.gz"
        WORKING_DIRECTORY "${stage}"
        RESULT_VARIABLE unpack_result
    )
    if(NOT unpack_result EQUAL 0)
        message(FATAL_ERROR "obsidian_sd: cannot unpack ${name}.tar.gz")
    endif()
    file(GLOB unpacked LIST_DIRECTORIES true "${stage}/*")
    list(LENGTH unpacked unpacked_count)
    if(NOT unpacked_count EQUAL 1)
        message(FATAL_ERROR "obsidian_sd: unexpected layout for ${name}.tar.gz")
    endif()
    list(GET unpacked 0 top)
    file(RENAME "${top}" "${out_dir}")
    file(REMOVE_RECURSE "${stage}")
endfunction()

# --- stable-diffusion.cpp ---------------------------------------------------
set(SD_DIR "${OBS_DEPS}/stable-diffusion.cpp")
obsidian_fetch(sdcpp "https://codeload.github.com/leejet/stable-diffusion.cpp/tar.gz/refs/tags/${SD_TAG}")
obsidian_unpack(sdcpp "${SD_DIR}")

# --- ggml (upstream keeps it as a submodule; a tarball does not) ------------
if(NOT EXISTS "${SD_DIR}/ggml/CMakeLists.txt")
    obsidian_fetch(ggml "https://codeload.github.com/leejet/ggml/tar.gz/${GGML_SHA}")
    obsidian_unpack(ggml "${OBS_DEPS}/ggml")
    file(REMOVE_RECURSE "${SD_DIR}/ggml")
    file(RENAME "${OBS_DEPS}/ggml" "${SD_DIR}/ggml")
endif()

# --- build options ----------------------------------------------------------
set(SD_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SD_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(SD_BUILD_SHARED_GGML_LIB OFF CACHE BOOL "" FORCE)
set(SD_USE_SYSTEM_GGML OFF CACHE BOOL "" FORCE)

# CPU only: no CUDA on phones, and Vulkan/OpenCL would only bloat the APK.
set(SD_CUDA OFF CACHE BOOL "" FORCE)
set(SD_HIPBLAS OFF CACHE BOOL "" FORCE)
set(SD_METAL OFF CACHE BOOL "" FORCE)
set(SD_VULKAN OFF CACHE BOOL "" FORCE)
set(SD_OPENCL OFF CACHE BOOL "" FORCE)
set(SD_SYCL OFF CACHE BOOL "" FORCE)
set(SD_MUSA OFF CACHE BOOL "" FORCE)

# No image/video containers: raw pixels are handed straight to Java.
set(SD_WEBP OFF CACHE BOOL "" FORCE)
set(SD_WEBM OFF CACHE BOOL "" FORCE)

set(GGML_OPENMP OFF CACHE BOOL "" FORCE)
set(GGML_NATIVE OFF CACHE BOOL "" FORCE)
set(GGML_LLAMAFILE OFF CACHE BOOL "" FORCE)
set(GGML_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GGML_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GGML_BUILD_SERVER OFF CACHE BOOL "" FORCE)
set(GGML_CCACHE OFF CACHE BOOL "" FORCE)

add_subdirectory("${SD_DIR}" "${CMAKE_BINARY_DIR}/stable-diffusion.cpp")

# vocab.cpp #includes ~230 MB of generated tokenizer tables in a single
# translation unit; -O3 needs many gigabytes to compile it and buys nothing.
set_property(SOURCE "${SD_DIR}/src/tokenizers/vocab/vocab.cpp"
    DIRECTORY "${SD_DIR}" APPEND PROPERTY COMPILE_OPTIONS "-O1")

add_library(obsidian_sd SHARED sd_android.cpp)
target_include_directories(obsidian_sd PRIVATE "${SD_DIR}/include")
target_compile_features(obsidian_sd PRIVATE cxx_std_17)
target_link_libraries(obsidian_sd PRIVATE stable-diffusion android log)
