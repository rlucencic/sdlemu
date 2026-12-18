# sdlemu: the shared runtime for the sdl* emulators (Linux, macOS and Windows; SDL 3.4). Not built on its own: a machine project includes it
#
#   add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../sdlemu sdlemu)
#   add_executable(sdlzx ...)
#   sdlemu_add_cores(sdlzx z80 upd765 diskspace)
#   target_link_libraries(sdlzx PRIVATE sdlemu)
#
# The CPU cores and shared chips are esp32emu's (../esp32emu/components),
# compiled into each machine with its own defines (CONFIG_Z80_CONTENTION,
# ...): one copy of each core for the boards and the Pi.
cmake_minimum_required(VERSION 3.21)
project(sdlemu C)

set(ESP32EMU_DIR "${CMAKE_CURRENT_LIST_DIR}/../esp32emu" CACHE PATH
    "esp32emu checkout: the CPU cores and shared chips")
if(NOT EXISTS "${ESP32EMU_DIR}/components/emudbg/emudbg.c")
    message(FATAL_ERROR "No esp32emu at ${ESP32EMU_DIR}: clone github.com/rlucencic/esp32emu beside sdlemu "
                        "(or -DESP32EMU_DIR=...)")
endif()

# SDL 3.4 or newer: its CMake package (Windows: SDL's VC development
# package or vcpkg, CMAKE_PREFIX_PATH pointing there), else pkg-config's
find_package(SDL3 3.4 CONFIG QUIET)
if(SDL3_FOUND)
    set(SDLEMU_SDL SDL3::SDL3)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SDL3 REQUIRED IMPORTED_TARGET sdl3>=3.4)
    set(SDLEMU_SDL PkgConfig::SDL3)
endif()
# The setup screen's text: SDL3_ttf if it's there, else SDL's 8 x 8 font
find_package(SDL3_ttf CONFIG QUIET)
if(SDL3_ttf_FOUND)
    set(SDLEMU_TTF SDL3_ttf::SDL3_ttf)
else()
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(SDL3_TTF IMPORTED_TARGET sdl3-ttf)
    endif()
    if(SDL3_TTF_FOUND)
        set(SDLEMU_TTF PkgConfig::SDL3_TTF)
    endif()
endif()

# The web page: the boards' own (esp32emu's web/index.html), built in
set(WEB_PAGE "${ESP32EMU_DIR}/components/emu/web/index.html")
add_custom_command(
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/web_page.c"
    COMMAND ${CMAKE_COMMAND} -DIN=${WEB_PAGE} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/web_page.c
            -DNAME=sdlemu_index_html -P ${CMAKE_CURRENT_LIST_DIR}/cmake/embed.cmake
    DEPENDS "${WEB_PAGE}" "${CMAKE_CURRENT_LIST_DIR}/cmake/embed.cmake"
    COMMENT "The web page from esp32emu")

# The debugger's protocol (esp32emu's emudbg; its host side here, on SDL):
# every machine's cores call into it
add_library(sdlemu STATIC
    src/emu.c
    src/menu.c
    src/ui.c
    src/web.c
    src/console.c
    src/disks.c
    src/settings.c
    src/json.c
    src/png.c
    src/thread.c
    src/net.c
    src/host.c
    src/emudbg_sdl.c
    "${CMAKE_CURRENT_BINARY_DIR}/web_page.c"
    ${ESP32EMU_DIR}/components/emudbg/emudbg.c)
target_include_directories(sdlemu
    PUBLIC include ${ESP32EMU_DIR}/components/emudbg/include
    PRIVATE src)
target_link_libraries(sdlemu PUBLIC ${SDLEMU_SDL})
if(SDLEMU_TTF)
    target_link_libraries(sdlemu PRIVATE ${SDLEMU_TTF})
    target_compile_definitions(sdlemu PRIVATE SDLEMU_TTF=1)
else()
    message(STATUS "No SDL3_ttf: the setup screen in SDL's 8 x 8 font")
endif()
if(NOT WIN32)
    target_link_libraries(sdlemu PUBLIC m)
endif()
# The Mac's menu bar (menu_mac.m: Cocoa); elsewhere menu.c draws one
if(APPLE)
    enable_language(OBJC)
    target_sources(sdlemu PRIVATE src/menu_mac.m)
    set_source_files_properties(src/menu_mac.m PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(sdlemu PUBLIC "-framework Cocoa")
endif()

# Windows (Visual Studio's C compiler, or clang-cl): MSVC's C17 with GNU C
# and POSIX names given by compat/msvc (sdlemu_msvc.h forced into every
# file; <unistd.h>, <dirent.h>, <getopt.h> and the like there), sockets,
# an 8 MB stack as Linux's, the manifest (UTF-8 file names)
if(MSVC)
    target_sources(sdlemu PRIVATE compat/msvc/posix.c)
    target_include_directories(sdlemu PUBLIC compat/msvc)
    target_compile_definitions(sdlemu PUBLIC _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS
                               _USE_MATH_DEFINES)
    target_compile_options(sdlemu PUBLIC
        "$<$<COMPILE_LANGUAGE:C>:/std:c17>"
        /utf-8
        "/FI${CMAKE_CURRENT_LIST_DIR}/compat/msvc/sdlemu_msvc.h")
    if(CMAKE_C_COMPILER_ID STREQUAL "MSVC")
        # cl.exe: <stdatomic.h>, the standard preprocessor (__VA_ARGS__ as
        # GCC's), and quiet about what GCC and Clang take as it is
        target_compile_options(sdlemu PUBLIC /experimental:c11atomics /Zc:preprocessor /W3
            /wd4244 /wd4267 /wd4018 /wd4146 /wd4305 /wd4200 /wd4201 /wd4100 /wd4090 /wd4047 /wd4024
            /wd4057 /wd4245 /wd4389 /wd4702 /wd4127 /wd4310 /wd4334 /wd4996
            /wd4068 /wd4333)        # (the cores' #pragma GCC; a uint8_t's >> 8 after promotion)
    else()
        # clang-cl
        target_compile_options(sdlemu PUBLIC -Wno-unused-parameter -Wno-sign-compare
            -Wno-microsoft-anon-tag -Wno-deprecated-declarations)
    endif()
    target_link_libraries(sdlemu PUBLIC ws2_32 iphlpapi)
    target_link_options(sdlemu INTERFACE /STACK:8388608)
    target_sources(sdlemu INTERFACE "${CMAKE_CURRENT_LIST_DIR}/compat/msvc/sdlemu.manifest")
    set(SDLEMU_NO_WARNINGS /w CACHE INTERNAL "")
    set(SDLEMU_FORCE_INCLUDE /FI CACHE INTERNAL "")
    set(SDLEMU_STRICT_FP /fp:strict CACHE INTERNAL "")
else()
    target_compile_options(sdlemu PRIVATE -Wall -Wextra -Wno-unused-parameter)
    set(SDLEMU_NO_WARNINGS -w CACHE INTERNAL "")
    set(SDLEMU_FORCE_INCLUDE -include CACHE INTERNAL "")
    set(SDLEMU_STRICT_FP -frounding-math CACHE INTERNAL "")
endif()

# sdlemu_warnings(<target> [option ...]): GCC's and Clang's warnings for a
# machine (-Wall -Wextra -Wno-unused-parameter and the options given);
# MSVC's are sdlemu's above
function(sdlemu_warnings target)
    if(NOT MSVC)
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wno-unused-parameter ${ARGN})
    endif()
endfunction()

# sdlemu_zlib(<target>): zlib for a machine (the Amiga's RP9 packages, the
# Electron's UEF tapes): the system's (find_package), else zlib 1.3.2's
# sources fetched and built in (Windows without vcpkg's)
function(sdlemu_zlib target)
    find_package(ZLIB QUIET)
    if(ZLIB_FOUND)
        target_link_libraries(${target} PRIVATE ZLIB::ZLIB)
        return()
    endif()
    if(NOT TARGET sdlemu_zlib)
        include(FetchContent)
        FetchContent_Declare(sdlemu_zlib_src
            URL https://github.com/madler/zlib/releases/download/v1.3.2/zlib-1.3.2.tar.gz
            URL_HASH SHA256=bb329a0a2cd0274d05519d61c667c062e06990d72e125ee2dfa8de64f0119d16
            SOURCE_SUBDIR no-cmake)     # (its sources only: none of its own targets)
        FetchContent_MakeAvailable(sdlemu_zlib_src)
        set(z "${sdlemu_zlib_src_SOURCE_DIR}")
        add_library(sdlemu_zlib STATIC
            ${z}/adler32.c ${z}/compress.c ${z}/crc32.c ${z}/deflate.c ${z}/gzclose.c ${z}/gzlib.c
            ${z}/gzread.c ${z}/gzwrite.c ${z}/infback.c ${z}/inffast.c ${z}/inflate.c ${z}/inftrees.c
            ${z}/trees.c ${z}/uncompr.c ${z}/zutil.c)
        target_include_directories(sdlemu_zlib PUBLIC "${z}")
        if(MSVC)
            target_compile_definitions(sdlemu_zlib PRIVATE _CRT_SECURE_NO_DEPRECATE _CRT_NONSTDC_NO_DEPRECATE)
            target_compile_options(sdlemu_zlib PRIVATE /w)
        endif()
        message(STATUS "zlib: 1.3.2 built in (no system zlib)")
    endif()
    target_link_libraries(${target} PRIVATE sdlemu_zlib)
endfunction()

# Windows: the machine's program in the build folder can run, SDL's DLLs
# beside it (SDL's own package: SDL3.dll, SDL3_ttf.dll)
function(sdlemu_runtime_dlls target)
    if(WIN32)
        set(dlls "$<TARGET_RUNTIME_DLLS:${target}>")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "$<IF:$<BOOL:${dlls}>,${CMAKE_COMMAND};-E;copy_if_different;${dlls};$<TARGET_FILE_DIR:${target}>,${CMAKE_COMMAND};-E;true>"
            COMMAND_EXPAND_LISTS)
    endif()
endfunction()

# Optimised with debug information unless asked otherwise (gdb on the Pi,
# or gdb-multiarch through gdbserver)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "" FORCE)
endif()

# sdlemu_embed(<target> <file> <name>): the file built in as const unsigned char
# <name>[] (a 0 after it) with <name>.h declaring it and <NAME>_SIZE, e.g. a
# machine's web page script (the boards' EMBED_FILES):
#   .web_script = (const char *)name, .web_script_end = (const char *)name + NAME_SIZE
set(SDLEMU_EMBED "${CMAKE_CURRENT_LIST_DIR}/cmake/embed.cmake" CACHE INTERNAL "")
function(sdlemu_embed target file name)
    set(dir "${CMAKE_CURRENT_BINARY_DIR}/embedded")
    add_custom_command(
        OUTPUT "${dir}/${name}.c" "${dir}/${name}.h"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${dir}"
        COMMAND ${CMAKE_COMMAND} -DIN=${file} -DOUT=${dir}/${name}.c -DHEADER=${dir}/${name}.h
                -DNAME=${name} -P ${SDLEMU_EMBED}
        DEPENDS "${file}" "${SDLEMU_EMBED}"
        COMMENT "Built in: ${file}")
    target_sources(${target} PRIVATE "${dir}/${name}.c" "${dir}/${name}.h")
    target_include_directories(${target} PRIVATE "${dir}")
endfunction()

# sdlemu_add_cores(<target> <core> ...): esp32emu's components into the
# machine's target (its own defines apply: a core's header may depend on
# them). Cores: z80 m6502 m6809 w65816 musashi arm2 x86 upd765 diskspace
# emu8950
function(sdlemu_add_cores target)
    foreach(core ${ARGN})
        set(dir "${ESP32EMU_DIR}/components/${core}")
        if(NOT EXISTS "${dir}")
            message(FATAL_ERROR "esp32emu has no component ${core}")
        endif()
        if(core STREQUAL "musashi")
            # Musashi's own layout (its CMakeLists.txt): upstream code, its
            # warnings kept out of the log; the CPU type by the machine's
            # defines (M68K_68020, M68K_68030, M68K_RUNTIME, ...: m68kconf.h)
            set(sources "${dir}/musashi/m68kcpu.c" "${dir}/musashi/m68kdasm.c"
                        "${dir}/musashi/softfloat/softfloat.c" "${dir}/generated/m68kops.c")
            set_source_files_properties(${sources} TARGET_DIRECTORY ${target} PROPERTIES COMPILE_OPTIONS "${SDLEMU_NO_WARNINGS}")
            list(APPEND sources "${dir}/m68k_dbg.c")
            target_include_directories(${target} PRIVATE "${dir}" "${dir}/musashi" "${dir}/generated")
        else()
            file(GLOB sources CONFIGURE_DEPENDS "${dir}/*.c")
            # the board's own files
            list(FILTER sources EXCLUDE REGEX "_freertos\\.c$|_alloc\\.c$")
            target_include_directories(${target} PRIVATE "${dir}/include")
        endif()
        target_sources(${target} PRIVATE ${sources})
    endforeach()
endfunction()
