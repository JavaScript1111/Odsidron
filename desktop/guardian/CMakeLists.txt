cmake_minimum_required(VERSION 3.16)
project(guardian_pc LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

add_library(guardian_core STATIC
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

add_executable(guardian_cli src/cli/main_cli.cpp)
target_link_libraries(guardian_cli PRIVATE guardian_core)
if(WIN32)
    # A console window next to the overlay is handy while testing, but the
    # overlay itself is the main entry point.
    target_compile_options(guardian_cli PRIVATE -Wall -Wextra)
else()
    target_compile_options(guardian_cli PRIVATE -Wall -Wextra)
endif()

if(WIN32)
    add_executable(GuardianPC WIN32 src/win/overlay_win32.cpp)
    target_link_libraries(GuardianPC PRIVATE guardian_core user32 gdi32)
    target_compile_options(GuardianPC PRIVATE -Wall -Wextra)
endif()

# A MinGW build must not need libstdc++/libgcc/winpthread DLLs next to the exe:
# the user just copies GuardianPC.exe and runs it.
if(MINGW)
    foreach(target guardian_cli GuardianPC)
        if(TARGET ${target})
            target_link_options(${target} PRIVATE -static -static-libgcc -static-libstdc++)
        endif()
    endforeach()
endif()

enable_testing()

add_executable(guardian_target tests/target_proc.cpp)
target_compile_options(guardian_target PRIVATE -Wall -Wextra)

add_executable(guardian_tests tests/test_guardian.cpp)
target_link_libraries(guardian_tests PRIVATE guardian_core)
target_compile_options(guardian_tests PRIVATE -Wall -Wextra)

add_test(NAME guardian_all COMMAND guardian_tests $<TARGET_FILE:guardian_target>)
