cmake_minimum_required(VERSION 3.16)
project(guardian_pc LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

add_library(guardian_core STATIC
    src/ui/layout.cpp
    src/guardian/value.cpp
    src/guardian/process.cpp
    src/guardian/scanner.cpp
    src/guardian/freezer.cpp
    src/guardian/session.cpp
)
target_include_directories(guardian_core PUBLIC src)
target_compile_options(guardian_core PRIVATE -Wall -Wextra)
if(NOT WIN32)
    find_package(Threads REQUIRED)
    target_link_libraries(guardian_core PUBLIC Threads::Threads)
endif()

if(WIN32)
    # One normal Windows program: a window with buttons, no console at all.
    add_executable(GuardianPC WIN32 src/win/overlay_win32.cpp)
    target_link_libraries(GuardianPC PRIVATE guardian_core user32 gdi32 ole32)

    # "Пипетка": read the number under the cursor through MSAA, when the
    # toolchain ships the header at all (MinGW does, and the build then links it).
    include(CheckIncludeFileCXX)
    check_include_file_cxx("oleacc.h" GUARDIAN_HAVE_OLEACC)
    if(GUARDIAN_HAVE_OLEACC)
        target_compile_definitions(GuardianPC PRIVATE GUARDIAN_HAVE_OLEACC=1)
        target_link_libraries(GuardianPC PRIVATE oleacc oleaut32)
    endif()

    target_compile_options(GuardianPC PRIVATE -Wall -Wextra)
else()
    add_executable(guardian_cli src/cli/main_cli.cpp)
    target_link_libraries(guardian_cli PRIVATE guardian_core)
    target_compile_options(guardian_cli PRIVATE -Wall -Wextra)

    enable_testing()

    add_executable(guardian_target tests/target_proc.cpp)
    target_compile_options(guardian_target PRIVATE -Wall -Wextra)

    add_executable(guardian_tests tests/test_guardian.cpp)
    target_link_libraries(guardian_tests PRIVATE guardian_core)
    target_compile_options(guardian_tests PRIVATE -Wall -Wextra)

    add_test(NAME guardian_all COMMAND guardian_tests $<TARGET_FILE:guardian_target>)
endif()

# A MinGW build must not need libstdc++/libgcc/winpthread DLLs next to the exe:
# the user just copies GuardianPC.exe and runs it.
if(MINGW)
    target_link_options(GuardianPC PRIVATE -static -static-libgcc -static-libstdc++)
endif()
