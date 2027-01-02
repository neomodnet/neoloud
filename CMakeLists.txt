cmake_minimum_required(VERSION 3.21)

project(SoLoud
    VERSION 1.4.1
    DESCRIPTION "SoLoud audio library"
    LANGUAGES C CXX)

# enforce C++23 as minimum standard
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(BUILD_SHARED_LIBS "Build using shared libraries" OFF)
option(SOLOUD_TESTS "Build test executables" OFF)
option(SOLOUD_EXAMPLES "Build the C++ examples" OFF)
option(SOLOUD_ASAN "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(SOLOUD_TSAN "Enable ThreadSanitizer and UndefinedBehaviorSanitizer" OFF)
option(SOLOUD_NOCXX "Provide the soloud_nocxx library, for C programs which do without the C++ runtime" ON)
option(SOLOUD_WITH_SSE2 "Enable SSE2 SIMD optimizations" ON)
option(SOLOUD_WITH_AVX2 "Enable AVX2 SIMD optimizations" ON)
option(SOLOUD_WITH_NEON "Enable NEON SIMD optimizations (64-bit ARM only)" ON)
option(SOLOUD_WITH_ASIO "Build the ASIO backend (Windows only, needs the Steinberg ASIO SDK headers)" OFF)

# optional dependencies: AUTO uses them if they are found, ON fails if they aren't
set(SOLOUD_WITH_SDL3 AUTO CACHE STRING "Use the SDL3 library as an audio playback backend (AUTO, ON or OFF)")
set(SOLOUD_WITH_LIBMPG123 AUTO CACHE STRING "Use the libmpg123 library for mp3 decoding (AUTO, ON or OFF)")
set(SOLOUD_WITH_FFMPEG AUTO CACHE STRING "Build with the FFmpeg headers and try to use it at runtime (AUTO, ON or OFF)")
set_property(CACHE SOLOUD_WITH_SDL3 SOLOUD_WITH_LIBMPG123 SOLOUD_WITH_FFMPEG PROPERTY STRINGS AUTO ON OFF)

# check for conflicting sanitizer options
if(SOLOUD_ASAN AND SOLOUD_TSAN)
    message(FATAL_ERROR "SOLOUD_ASAN and SOLOUD_TSAN cannot be enabled simultaneously")
endif()

if(SOLOUD_WITH_ASIO AND NOT WIN32)
    message(WARNING "SOLOUD_WITH_ASIO is only supported on Windows, disabling it")
    set(SOLOUD_WITH_ASIO OFF)
endif()

# set default build type if none specified
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Choose the type of build." FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS "Debug" "Release" "MinSizeRel" "RelWithDebInfo")
endif()

include(CheckCXXCompilerFlag)
include(CheckCXXSourceCompiles)

# turns an enabled (AUTO or ON) dependency option into ON or OFF, depending on whether the dependency was found
function(soloud_resolve_dependency OPTION_NAME FOUND MISSING_MESSAGE)
    if(FOUND)
        set(${OPTION_NAME} ON PARENT_SCOPE)
    elseif("${${OPTION_NAME}}" STREQUAL "AUTO")
        message(STATUS "${MISSING_MESSAGE}, building without it")
        set(${OPTION_NAME} OFF PARENT_SCOPE)
    else()
        message(FATAL_ERROR "${MISSING_MESSAGE}, but ${OPTION_NAME} is ${${OPTION_NAME}}. Install it, or set ${OPTION_NAME} to AUTO or OFF.")
    endif()
endfunction()

# find optional dependencies (the installed package looks for the same ones, see cmake/SoLoudConfig.cmake.in)
set(SOLOUD_SDL3_MIN_VERSION 3.2.0)
set(SOLOUD_MPG123_MIN_VERSION 1.30.0)
find_package(PkgConfig QUIET)

# check for sdl3 (native cmake package first, pkg-config as fallback)
if(SOLOUD_WITH_SDL3)
    find_package(SDL3 ${SOLOUD_SDL3_MIN_VERSION} CONFIG QUIET)
    if(TARGET SDL3::SDL3)
        set(SOLOUD_SDL3_TARGET SDL3::SDL3)
        message(STATUS "Found SDL3 ${SDL3_VERSION} (cmake)")
    elseif(PkgConfig_FOUND)
        pkg_check_modules(SDL3 QUIET IMPORTED_TARGET sdl3>=${SOLOUD_SDL3_MIN_VERSION})
        if(TARGET PkgConfig::SDL3)
            set(SOLOUD_SDL3_TARGET PkgConfig::SDL3)
            message(STATUS "Found SDL3 ${SDL3_VERSION} (pkg-config)")
        endif()
    endif()
    soloud_resolve_dependency(SOLOUD_WITH_SDL3 "${SOLOUD_SDL3_TARGET}" "SDL3 not found")
endif()

# check for libmpg123
if(SOLOUD_WITH_LIBMPG123)
    find_package(MPG123 ${SOLOUD_MPG123_MIN_VERSION} CONFIG QUIET)
    if(TARGET MPG123::libmpg123)
        set(SOLOUD_MPG123_TARGET MPG123::libmpg123)
        message(STATUS "Found libmpg123 ${MPG123_VERSION} (cmake)")
    elseif(PkgConfig_FOUND)
        pkg_check_modules(MPG123 QUIET IMPORTED_TARGET libmpg123>=${SOLOUD_MPG123_MIN_VERSION})
        if(TARGET PkgConfig::MPG123)
            set(SOLOUD_MPG123_TARGET PkgConfig::MPG123)
            message(STATUS "Found libmpg123 ${MPG123_VERSION} (pkg-config)")
        endif()
    endif()
    soloud_resolve_dependency(SOLOUD_WITH_LIBMPG123 "${SOLOUD_MPG123_TARGET}" "libmpg123 not found")
endif()

# check for compatible ffmpeg headers, and for a way to load the libraries at runtime
function(soloud_check_ffmpeg)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
    list(APPEND CMAKE_REQUIRED_INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/src/audiosource/wav)
    list(APPEND CMAKE_REQUIRED_DEFINITIONS -DWITH_FFMPEG)
    if(SOLOUD_WITH_SDL3)
        list(APPEND CMAKE_REQUIRED_DEFINITIONS -DWITH_SDL3)
    endif()
    # the headers may only be visible through the include directories of the other dependencies (e.g. with homebrew)
    foreach(DEPENDENCY_TARGET ${SOLOUD_SDL3_TARGET} ${SOLOUD_MPG123_TARGET})
        # try_compile doesn't know aliases, which is what SDL3::SDL3 can be
        get_target_property(DEPENDENCY_ALIASED_TARGET ${DEPENDENCY_TARGET} ALIASED_TARGET)
        if(DEPENDENCY_ALIASED_TARGET)
            set(DEPENDENCY_TARGET ${DEPENDENCY_ALIASED_TARGET})
        endif()
        get_target_property(DEPENDENCY_IMPORTED ${DEPENDENCY_TARGET} IMPORTED)
        if(DEPENDENCY_IMPORTED) # try_compile rejects targets which are part of the same build
            list(APPEND CMAKE_REQUIRED_LIBRARIES ${DEPENDENCY_TARGET})
        endif()
    endforeach()
    unset(SOLOUD_FFMPEG_USABLE CACHE) # check again each time, the headers could have been installed since
    check_cxx_source_compiles("
        #if !defined(WITH_SDL3) && !defined(_WIN32) && !defined(__linux__)
        #error no way to load FFmpeg
        #endif
        #include <soloud_ffmpeg_load.h>
        int main() { return 0; }
    " SOLOUD_FFMPEG_USABLE)
endfunction()

if(SOLOUD_WITH_FFMPEG)
    soloud_check_ffmpeg()
    soloud_resolve_dependency(SOLOUD_WITH_FFMPEG "${SOLOUD_FFMPEG_USABLE}" "Compatible FFmpeg headers (or SDL3, which loads FFmpeg outside of Windows and Linux) not found")
endif()

# collect source files
file(GLOB_RECURSE SOLOUD_CORE_SOURCES "src/core/*.cpp")
file(GLOB_RECURSE SOLOUD_INTRIN_SOURCES "src/intrin/*.cpp")
file(GLOB_RECURSE SOLOUD_AUDIOSOURCE_SOURCES "src/audiosource/*.cpp" "src/audiosource/*.c")
file(GLOB_RECURSE SOLOUD_FILTER_SOURCES "src/filter/*.cpp")

# SIMD-specific source files that need special compiler flags
set(SOLOUD_SSE_SOURCES
    src/intrin/sse/soloud_mixing_sse.cpp
    src/intrin/sse/soloud_misc_sse.cpp
    src/intrin/sse/soloud_loudness_sse.cpp
)
set(SOLOUD_AVX_SOURCES
    src/intrin/avx/soloud_mixing_avx.cpp
)

# backend sources (always include these)
set(SOLOUD_BACKEND_SOURCES
    src/backend/miniaudio/soloud_miniaudio.cpp
    src/backend/miniaudio/soloud_miniaudio_impl.cpp # miniaudio itself
    src/backend/nosound/soloud_nosound.cpp
    src/backend/null/soloud_null.cpp
    src/backend/sdl3/soloud_sdl3.cpp # compiles to nothing if SDL3 is unavailable
    src/backend/asio/soloud_asio.cpp # compiles to nothing if SOLOUD_WITH_ASIO is off
)

# vendored sources
file(GLOB SOLOUD_VENDORED_SOURCES "vendored/*.c" "vendored/*.cpp")

# asio sdk (headers only: the driver is a plain com object, so none of the sdk's sources are needed)
if(SOLOUD_WITH_ASIO)
    if(POLICY CMP0135)
        cmake_policy(SET CMP0135 NEW)
    endif()
    include(FetchContent)
    FetchContent_Declare(
        asio_sdk
        URL "https://download.steinberg.net/sdk_downloads/ASIO-SDK_2.3.4_2025-10-15.zip"
        URL_HASH SHA256=d5ebf0c20dd2c5f43771fd0c1418f4b361bf52434ee670097cfa6b3a335e2eca
    )
    # set FETCHCONTENT_SOURCE_DIR_ASIO_SDK to an unpacked sdk to build without network access
    FetchContent_MakeAvailable(asio_sdk)
endif()

# combine all sources
set(SOLOUD_SOURCES
    ${SOLOUD_CORE_SOURCES}
    ${SOLOUD_INTRIN_SOURCES}
    ${SOLOUD_AUDIOSOURCE_SOURCES}
    ${SOLOUD_FILTER_SOURCES}
    ${SOLOUD_BACKEND_SOURCES}
    ${SOLOUD_VENDORED_SOURCES}
    src/c_api/soloud_c.cpp # the c api, which the c# bindings import from the shared library
)

# a universal macos binary is compiled once for each of several architectures, but checked for what the compiler supports only once
list(LENGTH CMAKE_OSX_ARCHITECTURES SOLOUD_OSX_ARCHITECTURE_COUNT)
if(APPLE AND SOLOUD_OSX_ARCHITECTURE_COUNT GREATER 1)
    set(SOLOUD_UNIVERSAL TRUE)
    # xcode runs the compiler separately for each architecture, and -msse2 and -mavx2 are errors for arm
    set(SOLOUD_X86_ONLY "-Xarch_x86_64 ")
endif()

# Collect SIMD definitions to apply later
set(SOLOUD_SIMD_DEFINITIONS "")

# Check for SSE2 support
if(SOLOUD_WITH_SSE2)
    # x86_64 always has SSE2, and some compilers warn about (or reject) the flag there
    check_cxx_source_compiles("
        #if !defined(__SSE2__) && !defined(_M_X64)
        #error SSE2 is not enabled by default
        #endif
        int main() { return 0; }
    " COMPILER_DEFAULTS_TO_SSE2)

    if(COMPILER_DEFAULTS_TO_SSE2)
        set(COMPILER_SUPPORTS_SSE2 TRUE)
    else()
        if(MSVC)
            set(SOLOUD_SSE2_FLAGS "/arch:SSE2")
        elseif(EMSCRIPTEN)
            # emscripten requires -msimd128 alongside -msse2 for WebAssembly SIMD
            set(SOLOUD_SSE2_FLAGS "-msse2 -msimd128")
        else()
            set(SOLOUD_SSE2_FLAGS "${SOLOUD_X86_ONLY}-msse2")
        endif()
        check_cxx_compiler_flag("${SOLOUD_SSE2_FLAGS}" COMPILER_SUPPORTS_SSE2)
    endif()

    if(COMPILER_SUPPORTS_SSE2)
        if(NOT COMPILER_DEFAULTS_TO_SSE2)
            set_source_files_properties(${SOLOUD_SSE_SOURCES} PROPERTIES COMPILE_FLAGS "${SOLOUD_SSE2_FLAGS}")
        endif()
        list(APPEND SOLOUD_INTRIN_SOURCES ${SOLOUD_SSE_SOURCES})
        list(APPEND SOLOUD_SIMD_DEFINITIONS SOLOUD_SUPPORT_SSE2)
    endif()
endif()

# Check for AVX2 support (not available on Emscripten/WebAssembly)
if(SOLOUD_WITH_AVX2 AND NOT EMSCRIPTEN)
    if(MSVC)
        check_cxx_compiler_flag("/arch:AVX2" COMPILER_SUPPORTS_AVX2)
    else()
        check_cxx_compiler_flag("${SOLOUD_X86_ONLY}-mavx2" COMPILER_SUPPORTS_AVX2)
    endif()

    if(COMPILER_SUPPORTS_AVX2)
        if(MSVC)
            set_source_files_properties(${SOLOUD_AVX_SOURCES} PROPERTIES COMPILE_FLAGS "/arch:AVX2")
        else()
            set_source_files_properties(${SOLOUD_AVX_SOURCES} PROPERTIES COMPILE_FLAGS "${SOLOUD_X86_ONLY}-mavx2")
        endif()
        list(APPEND SOLOUD_INTRIN_SOURCES ${SOLOUD_AVX_SOURCES})
        list(APPEND SOLOUD_SIMD_DEFINITIONS SOLOUD_SUPPORT_AVX2)
    endif()
endif()

# Check for NEON support (always there on 64-bit ARM, without any flags)
if(SOLOUD_WITH_NEON)
    if(SOLOUD_UNIVERSAL AND CMAKE_OSX_ARCHITECTURES MATCHES "arm64")
        set(COMPILER_SUPPORTS_NEON TRUE)
    else()
        check_cxx_source_compiles("
            #if !defined(__aarch64__) && !defined(_M_ARM64)
            #error not 64-bit ARM
            #endif
            #include <arm_neon.h>
            int main() { return 0; }
        " COMPILER_SUPPORTS_NEON)
    endif()

    if(COMPILER_SUPPORTS_NEON)
        list(APPEND SOLOUD_SIMD_DEFINITIONS SOLOUD_SUPPORT_NEON)
    endif()
endif()

if(NOT SOLOUD_SIMD_DEFINITIONS)
    list(APPEND SOLOUD_SIMD_DEFINITIONS SOLOUD_DISABLE_SIMD)
endif()

# the header-only stretch library runs up to 10x slower unoptimised, so its translation unit stays optimised in debug builds
if(MSVC)
    set_source_files_properties(src/core/soloud_timestretch.cpp PROPERTIES COMPILE_OPTIONS "/bigobj")
elseif(CMAKE_GENERATOR STREQUAL "Xcode")
    # xcode can't limit the options of a single file to a configuration, so this is what release builds use anyway
    set_source_files_properties(src/core/soloud_timestretch.cpp PROPERTIES COMPILE_OPTIONS "-O3")
else()
    set_source_files_properties(src/core/soloud_timestretch.cpp PROPERTIES COMPILE_OPTIONS "$<$<CONFIG:Debug>:-O2>")
endif()

# create the library target
if(BUILD_SHARED_LIBS)
    add_library(soloud SHARED ${SOLOUD_SOURCES})
    # nothing is marked for export, so without this msvc makes a dll that can't be linked to
    set_target_properties(soloud PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
    # mingw adds a "lib" to the name of the dll, which msvc doesn't and .net doesn't look for (the import library keeps it)
    if(WIN32)
        set_target_properties(soloud PROPERTIES PREFIX "")
    endif()
else()
    add_library(soloud STATIC ${SOLOUD_SOURCES})
endif()

# include directories
target_include_directories(soloud
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/src/intrin
        ${CMAKE_CURRENT_SOURCE_DIR}/src/core
        ${CMAKE_CURRENT_SOURCE_DIR}/vendored
)

# compile definitions
target_compile_definitions(soloud
    PUBLIC
        $<$<CONFIG:Debug>:_DEBUG>
    PRIVATE
        $<$<BOOL:${SOLOUD_WITH_SDL3}>:WITH_SDL3>
        $<$<BOOL:${SOLOUD_WITH_LIBMPG123}>:WITH_LIBMPG123>
        $<$<BOOL:${SOLOUD_WITH_FFMPEG}>:WITH_FFMPEG>
        $<$<BOOL:${SOLOUD_WITH_ASIO}>:WITH_ASIO>
        $<$<CONFIG:Debug>:ENABLE_ASSERTS>
)

if(SOLOUD_UNIVERSAL)
    # each architecture only gets its own
    foreach(ARCHITECTURE IN LISTS CMAKE_OSX_ARCHITECTURES)
        set(ARCHITECTURE_DEFINITIONS ${SOLOUD_SIMD_DEFINITIONS})
        if(ARCHITECTURE MATCHES "^arm64")
            list(FILTER ARCHITECTURE_DEFINITIONS EXCLUDE REGEX "SSE2|AVX2")
        else()
            list(FILTER ARCHITECTURE_DEFINITIONS EXCLUDE REGEX "NEON")
        endif()
        foreach(DEFINITION IN LISTS ARCHITECTURE_DEFINITIONS)
            target_compile_options(soloud PRIVATE "SHELL:-Xarch_${ARCHITECTURE} -D${DEFINITION}")
        endforeach()
    endforeach()
    # xcode's separate compilation of each architecture warns about the options meant for the others
    target_compile_options(soloud PRIVATE -Wno-unused-command-line-argument)
elseif(SOLOUD_SIMD_DEFINITIONS)
    target_compile_definitions(soloud PRIVATE ${SOLOUD_SIMD_DEFINITIONS})
endif()

check_cxx_compiler_flag("-Wexit-time-destructors -Wglobal-constructors -Wpessimizing-move -Wrange-loop-construct" HAVE_EXTRA_WARNINGS)

if(HAVE_EXTRA_WARNINGS)
    target_compile_options(soloud PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:-Wexit-time-destructors -Wglobal-constructors -Wpessimizing-move -Wrange-loop-construct>
    )
endif()

# msvc specific settings
if(MSVC)
    target_compile_definitions(soloud PRIVATE
        _CRT_SECURE_NO_WARNINGS
        _HAS_EXCEPTIONS=0
        WINDOWS_VERSION
    )
    # remove default cmake exceptions setting
    string(REGEX REPLACE "/EH[^ ]*" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
    target_compile_options(soloud PRIVATE "/EHs-c-")
else()
    if(WIN32)
        target_compile_definitions(soloud PRIVATE
            WINDOWS_VERSION
        )
    endif()
    # disable exceptions for gcc/clang, and
    # floating-point exception tracking (gcc enables it by default and prevents some auto-vectorization)
    target_compile_options(soloud PRIVATE -fno-exceptions -fno-trapping-math)

    # threading
    find_package(Threads REQUIRED)
    target_link_libraries(soloud PRIVATE Threads::Threads)
endif()

# sanitizers
if(SOLOUD_ASAN)
    if(MSVC)
        target_compile_options(soloud PRIVATE /fsanitize=address)
        target_link_options(soloud PRIVATE /fsanitize=address)
    else()
        target_compile_options(soloud PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(soloud PRIVATE -fsanitize=address,undefined)
    endif()
elseif(SOLOUD_TSAN)
    if(MSVC)
        message(WARNING "ThreadSanitizer is not supported on MSVC")
    else()
        target_compile_options(soloud PRIVATE -fsanitize=thread,undefined)
        target_link_options(soloud PRIVATE -fsanitize=thread,undefined)
    endif()
endif()

# link libraries
if(SOLOUD_WITH_SDL3)
    target_link_libraries(soloud PRIVATE ${SOLOUD_SDL3_TARGET})
endif()

if(SOLOUD_WITH_LIBMPG123)
    target_link_libraries(soloud PRIVATE ${SOLOUD_MPG123_TARGET})
endif()

# platform specific libraries (don't actually link to them, just add the includes)
if(WIN32)
    if(SOLOUD_WITH_ASIO)
        target_include_directories(soloud PRIVATE ${asio_sdk_SOURCE_DIR}/common)
        # registry enumeration, com instantiation of the driver, desktop window handle for the driver's control panel
        target_link_libraries(soloud PRIVATE advapi32 ole32 user32)
    endif()
elseif(APPLE)
    # macos core audio for miniaudio
    find_library(AUDIOTOOLBOX_FRAMEWORK AudioToolbox)
    if(AUDIOTOOLBOX_FRAMEWORK)
        target_include_directories(soloud PRIVATE ${AUDIOTOOLBOX_FRAMEWORK_INCLUDE_DIRS})
    endif()
elseif(UNIX)
    # -ldl (for miniaudio to find required libraries at runtime)
    target_link_libraries(soloud PRIVATE ${CMAKE_DL_LIBS})

    # alsa/pulse for miniaudio
    if(PkgConfig_FOUND)
        pkg_check_modules(ALSA QUIET alsa)
        if(ALSA_FOUND)
            target_include_directories(soloud PRIVATE ${ALSA_INCLUDE_DIRS})
        endif()
        pkg_check_modules(PULSEAUDIO QUIET libpulse)
        if(PULSEAUDIO_FOUND)
            target_include_directories(soloud PRIVATE ${PULSEAUDIO_INCLUDE_DIRS})
        endif()
    endif()
endif()

# what c programs link to instead of soloud, to do without the c++ runtime library
if(SOLOUD_NOCXX AND NOT (BUILD_SHARED_LIBS OR MSVC OR EMSCRIPTEN))
    add_library(soloud_nocxx_runtime STATIC src/nocxx/soloud_nocxx.c)
    set_target_properties(soloud_nocxx_runtime PROPERTIES OUTPUT_NAME soloud_nocxx C_VISIBILITY_PRESET hidden)

    # refers to the files instead of the targets, because cmake links whatever uses a c++ target to the c++ runtime.
    # the runtime has to come after soloud, whose undefined symbols it resolves, and only c++ links to libm by default
    get_target_property(SOLOUD_DEPENDENCIES soloud LINK_LIBRARIES)
    add_library(soloud_nocxx INTERFACE)
    add_dependencies(soloud_nocxx soloud soloud_nocxx_runtime)
    target_include_directories(soloud_nocxx INTERFACE $<TARGET_PROPERTY:soloud,INTERFACE_INCLUDE_DIRECTORIES>)
    target_link_libraries(soloud_nocxx INTERFACE
        $<TARGET_FILE:$<TARGET_NAME:soloud>>
        $<TARGET_FILE:$<TARGET_NAME:soloud_nocxx_runtime>>
        ${SOLOUD_DEPENDENCIES}
        m
    )
elseif(SOLOUD_NOCXX)
    # nothing to add: a shared library brings the c++ runtime along, and msvc and emscripten link to it by themselves
    add_library(soloud_nocxx INTERFACE)
    target_link_libraries(soloud_nocxx INTERFACE soloud)
endif()

# regenerates the c api and its c# bindings from the c++ headers (only when asked to: the generated files are checked in)
add_executable(soloud_codegen EXCLUDE_FROM_ALL src/tools/codegen/main.cpp)
find_program(CLANG_FORMAT clang-format)
if(CLANG_FORMAT)
    set(SOLOUD_CODEGEN_FORMAT COMMAND ${CLANG_FORMAT} -i include/soloud_c.h src/c_api/soloud_c.cpp)
endif()
add_custom_target(generate_c_api
    COMMAND soloud_codegen .
    ${SOLOUD_CODEGEN_FORMAT}
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    VERBATIM
)

# c++ examples (see examples/csharp/Examples.csproj for the c# ones)
if(SOLOUD_EXAMPLES)
    file(GLOB EXAMPLE_SOURCES "examples/cpp/*.cpp")
    foreach(EXAMPLE_SOURCE ${EXAMPLE_SOURCES})
        get_filename_component(EXAMPLE_NAME ${EXAMPLE_SOURCE} NAME_WE)
        add_executable(example_${EXAMPLE_NAME} ${EXAMPLE_SOURCE})
        target_link_libraries(example_${EXAMPLE_NAME} PRIVATE soloud)
    endforeach()
endif()

# test executables
if(SOLOUD_TESTS)
    file(GLOB TEST_DIRS "src/tests/*")
    foreach(TEST_DIR ${TEST_DIRS})
        if(IS_DIRECTORY ${TEST_DIR})
            get_filename_component(TEST_NAME ${TEST_DIR} NAME)
            file(GLOB_RECURSE TEST_SOURCES "${TEST_DIR}/*.cpp" "${TEST_DIR}/*.c")

            if(TEST_SOURCES)
                add_executable(${TEST_NAME} ${TEST_SOURCES})
                target_link_libraries(${TEST_NAME} PRIVATE soloud)
                target_include_directories(${TEST_NAME} PRIVATE
                    ${CMAKE_CURRENT_SOURCE_DIR}/include
                    ${CMAKE_CURRENT_SOURCE_DIR}/src
                    ${CMAKE_CURRENT_SOURCE_DIR}/src/core
                    ${CMAKE_CURRENT_SOURCE_DIR}/src/intrin
                    ${CMAKE_CURRENT_SOURCE_DIR}/vendored
                )

                # apply same compiler settings as main library
                if(MSVC)
                    target_compile_definitions(${TEST_NAME} PRIVATE
                        _CRT_SECURE_NO_WARNINGS
                        _HAS_EXCEPTIONS=0
                        WINDOWS_VERSION
                    )
                    target_link_options(${TEST_NAME} PRIVATE /subsystem:console)
                    string(REGEX REPLACE "/EH[^ ]*" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
                    target_compile_options(${TEST_NAME} PRIVATE "/EHs-c-")
                elseif(EMSCRIPTEN)
                    set_target_properties(${TEST_NAME} PROPERTIES SUFFIX ".html")
                    target_link_options(${TEST_NAME} PRIVATE --emrun -sSTACK_SIZE=1048576 -sINITIAL_MEMORY=1073741824)
                else()
                    if(WIN32)
                        target_compile_definitions(${TEST_NAME} PRIVATE
                            WINDOWS_VERSION
                        )
                        target_link_options(${TEST_NAME} PRIVATE -Wl,--subsystem,console)
                        target_link_options(${TEST_NAME} PRIVATE -static-libgcc -static-libstdc++)
                    endif()
                    target_compile_options(${TEST_NAME} PRIVATE -fno-exceptions -fno-trapping-math)
                endif()


                # apply sanitizers if enabled
                if(SOLOUD_ASAN)
                    if(MSVC)
                        target_compile_options(${TEST_NAME} PRIVATE /fsanitize=address)
                        target_link_options(${TEST_NAME} PRIVATE /fsanitize=address)
                    else()
                        target_compile_options(${TEST_NAME} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
                        target_link_options(${TEST_NAME} PRIVATE -fsanitize=address,undefined)
                    endif()
                elseif(SOLOUD_TSAN)
                    if(MSVC)
                        message(WARNING "ThreadSanitizer is not supported on MSVC")
                    else()
                        target_compile_options(${TEST_NAME} PRIVATE -fsanitize=thread,undefined)
                        target_link_options(${TEST_NAME} PRIVATE -fsanitize=thread,undefined)
                    endif()
                endif()
            endif()
        endif()
    endforeach()
endif()

# installation
include(GNUInstallDirs)

# .pc generation
set(SOLOUD_PC_NAME "SoLoud")
set(SOLOUD_PC_LIBS "-lsoloud")
set(SOLOUD_PC_REQUIRES "")
set(SOLOUD_PC_REQUIRES_PRIVATE "")
set(SOLOUD_PC_LIBS_PRIVATE ${CMAKE_THREAD_LIBS_INIT})

# add optional dependencies to requires
if(SOLOUD_WITH_SDL3)
    set(SOLOUD_PC_REQUIRES_PRIVATE "${SOLOUD_PC_REQUIRES_PRIVATE} sdl3")
endif()

if(SOLOUD_WITH_LIBMPG123)
    set(SOLOUD_PC_REQUIRES_PRIVATE "${SOLOUD_PC_REQUIRES_PRIVATE} libmpg123")
endif()

# only add libraries that are actually linked
if(UNIX AND NOT APPLE)
    # only -ldl is actually linked on unix systems
    set(SOLOUD_PC_LIBS_PRIVATE "${SOLOUD_PC_LIBS_PRIVATE} -ldl")
endif()

# trim leading spaces
string(STRIP "${SOLOUD_PC_REQUIRES}" SOLOUD_PC_REQUIRES)
string(STRIP "${SOLOUD_PC_REQUIRES_PRIVATE}" SOLOUD_PC_REQUIRES_PRIVATE)
string(STRIP "${SOLOUD_PC_LIBS_PRIVATE}" SOLOUD_PC_LIBS_PRIVATE)

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/soloud.pc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/soloud.pc"
    @ONLY
)

install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/soloud.pc"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig
)

if(TARGET soloud_nocxx_runtime)
    # not a package which requires soloud, because pkg-config would put that after soloud_nocxx
    set(SOLOUD_PC_NAME "SoLoud (without the C++ runtime)")
    set(SOLOUD_PC_LIBS "-lsoloud -lsoloud_nocxx")
    set(SOLOUD_PC_LIBS_PRIVATE "${SOLOUD_PC_LIBS_PRIVATE} -lm")
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/soloud.pc.in"
        "${CMAKE_CURRENT_BINARY_DIR}/soloud-nocxx.pc"
        @ONLY
    )
    install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/soloud-nocxx.pc"
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig
    )
    install(TARGETS soloud_nocxx_runtime
        EXPORT SoLoudTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    )
endif()

if(SOLOUD_NOCXX)
    install(TARGETS soloud_nocxx EXPORT SoLoudTargets)
endif()

install(TARGETS soloud
    EXPORT SoLoudTargets
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

install(DIRECTORY include/
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    FILES_MATCHING PATTERN "*.h"
)

# export configuration
install(EXPORT SoLoudTargets
    FILE SoLoudTargets.cmake
    NAMESPACE SoLoud::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/SoLoud
)

# create config file
include(CMakePackageConfigHelpers)

configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/SoLoudConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/SoLoudConfig.cmake"
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/SoLoud
)

write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/SoLoudConfigVersion.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)

install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/SoLoudConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/SoLoudConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/SoLoud
)

# display configuration summary
message(STATUS "SoLoud configuration:")
message(STATUS "  Build type: ${CMAKE_BUILD_TYPE}")
message(STATUS "  Build shared: ${BUILD_SHARED_LIBS}")
message(STATUS "  Build tests: ${SOLOUD_TESTS}")
message(STATUS "  Build examples: ${SOLOUD_EXAMPLES}")
message(STATUS "  AddressSanitizer: ${SOLOUD_ASAN}")
message(STATUS "  ThreadSanitizer: ${SOLOUD_TSAN}")
message(STATUS "  soloud_nocxx library: ${SOLOUD_NOCXX}")
message(STATUS "  SDL3 support: ${SOLOUD_WITH_SDL3}")
message(STATUS "  libmpg123 support: ${SOLOUD_WITH_LIBMPG123}")
message(STATUS "  ffmpeg support: ${SOLOUD_WITH_FFMPEG}")
message(STATUS "  ASIO support: ${SOLOUD_WITH_ASIO}")
message(STATUS "  SSE2 SIMD: ${COMPILER_SUPPORTS_SSE2}")
message(STATUS "  AVX2 SIMD: ${COMPILER_SUPPORTS_AVX2}")
message(STATUS "  NEON SIMD: ${COMPILER_SUPPORTS_NEON}")
