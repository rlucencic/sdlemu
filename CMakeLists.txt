# sdlemu: the shared runtime for the sdl* emulators (Linux and macOS, SDL 3). Not built on its own: a machine project includes it
#
#   add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../sdlemu sdlemu)
#   add_executable(sdlzx ...)
#   sdlemu_add_cores(sdlzx z80 upd765 diskspace)
#   target_link_libraries(sdlzx PRIVATE sdlemu)
#
# The CPU cores and shared chips are esp32emu's (../esp32emu/components),
# compiled into each machine with its own defines (CONFIG_Z80_CONTENTION,
# ...): one copy of each core for the boards and the Pi.
cmake_minimum_required(VERSION 3.20)
project(sdlemu C)

set(ESP32EMU_DIR "${CMAKE_CURRENT_LIST_DIR}/../esp32emu" CACHE PATH
    "esp32emu checkout: the CPU cores and shared chips")
if(NOT EXISTS "${ESP32EMU_DIR}/components/emudbg/emudbg.c")
    message(FATAL_ERROR "No esp32emu at ${ESP32EMU_DIR}: clone github.com/rlucencic/esp32emu beside sdlemu "
                        "(or -DESP32EMU_DIR=...)")
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL3 REQUIRED IMPORTED_TARGET sdl3>=3.2)
# The setup screen's text: SDL3_ttf (libsdl3-ttf-dev) if it's there, else SDL's 8 x 8 font
pkg_check_modules(SDL3_TTF IMPORTED_TARGET sdl3-ttf)
find_package(PNG REQUIRED)
find_package(Threads REQUIRED)

# The web page: the boards' own (esp32emu's web/index.html), built in
set(WEB_PAGE "${ESP32EMU_DIR}/components/emu/web/index.html")
add_custom_command(
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/web_page.c"
    COMMAND ${CMAKE_COMMAND} -DIN=${WEB_PAGE} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/web_page.c
            -DNAME=sdlemu_index_html -P ${CMAKE_CURRENT_LIST_DIR}/cmake/embed.cmake
    DEPENDS "${WEB_PAGE}" "${CMAKE_CURRENT_LIST_DIR}/cmake/embed.cmake"
    COMMENT "The web page from esp32emu")

# The debugger's protocol and its server (esp32emu's emudbg): every machine's
# cores call into it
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
    "${CMAKE_CURRENT_BINARY_DIR}/web_page.c"
    ${ESP32EMU_DIR}/components/emudbg/emudbg.c
    ${ESP32EMU_DIR}/components/emudbg/emudbg_posix.c)
target_include_directories(sdlemu
    PUBLIC include ${ESP32EMU_DIR}/components/emudbg/include
    PRIVATE src)
target_link_libraries(sdlemu PUBLIC PkgConfig::SDL3 PNG::PNG Threads::Threads m)
if(SDL3_TTF_FOUND)
    target_link_libraries(sdlemu PRIVATE PkgConfig::SDL3_TTF)
    target_compile_definitions(sdlemu PRIVATE SDLEMU_TTF=1)
else()
    message(STATUS "No SDL3_ttf (libsdl3-ttf-dev): the setup screen in SDL's 8 x 8 font")
endif()
target_compile_options(sdlemu PRIVATE -Wall -Wextra -Wno-unused-parameter)
# The Mac's menu bar (menu_mac.m: Cocoa); elsewhere menu.c draws one
if(APPLE)
    enable_language(OBJC)
    target_sources(sdlemu PRIVATE src/menu_mac.m)
    set_source_files_properties(src/menu_mac.m PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(sdlemu PUBLIC "-framework Cocoa")
endif()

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
            set_source_files_properties(${sources} TARGET_DIRECTORY ${target} PROPERTIES COMPILE_OPTIONS "-w")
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
