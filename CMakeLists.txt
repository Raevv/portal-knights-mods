cmake_minimum_required(VERSION 3.20)
project(PortalKnightsMods C CXX RC)

if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Build with Visual Studio (or its Build Tools) for x64.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static runtime: players do not need to install anything else.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/utf-8> $<$<COMPILE_LANGUAGE:C,CXX>:/W3> $<$<COMPILE_LANGUAGE:C,CXX>:/MP>)
add_compile_definitions(NOMINMAX)
# /Brepro: no timestamps. /PDBALTPATH: no folder of the build machine in the DLLs.
add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:/Brepro>)
# /d1trimfile: __FILE__ (used by Dear ImGui) starts from the repository folder.
file(TO_NATIVE_PATH "${CMAKE_SOURCE_DIR}/" TRIM_ROOT)
add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:/d1trimfile:${TRIM_ROOT}>")
add_link_options(/Brepro /PDBALTPATH:%_PDB%)

set(SHARED ${CMAKE_CURRENT_SOURCE_DIR}/shared)
set(GAME ${SHARED}/game)
set(SDK_SOURCES ${SHARED}/sdk/logger.cpp)
set(MINHOOK_SOURCES ${SHARED}/minhook/src/buffer.c ${SHARED}/minhook/src/hook.c ${SHARED}/minhook/src/trampoline.c
    ${SHARED}/minhook/src/hde/hde64.c)
set(IMGUI_SOURCES ${SHARED}/imgui/imgui.cpp ${SHARED}/imgui/imgui_demo.cpp ${SHARED}/imgui/imgui_draw.cpp
    ${SHARED}/imgui/imgui_tables.cpp ${SHARED}/imgui/imgui_widgets.cpp ${SHARED}/imgui/backends/imgui_impl_dx11.cpp)

# pk_mod(target OUTPUT dll-name [IMGUI config.h] SOURCES ... [LIBS ...])
function(pk_mod target)
  cmake_parse_arguments(M "" "OUTPUT;IMGUI" "SOURCES;LIBS" ${ARGN})
  add_library(${target} SHARED ${M_SOURCES} ${SDK_SOURCES} ${MINHOOK_SOURCES})
  set_target_properties(${target} PROPERTIES PREFIX "" OUTPUT_NAME ${M_OUTPUT}
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
  target_include_directories(${target} PRIVATE src ${SHARED}/sdk ${SHARED}/game ${SHARED}/minhook/include)
  if(M_IMGUI)
    target_sources(${target} PRIVATE ${IMGUI_SOURCES})
    target_include_directories(${target} PRIVATE ${SHARED}/imgui ${SHARED}/imgui/backends)
    target_compile_definitions(${target} PRIVATE IMGUI_USER_CONFIG="${M_IMGUI}")
  endif()
  target_link_libraries(${target} PRIVATE ${M_LIBS})
endfunction()

# pk_test(target SOURCES ... [LIBS ...]): a program that checks a mod without the game.
function(pk_test target)
  cmake_parse_arguments(T "" "" "SOURCES;LIBS" ${ARGN})
  add_executable(${target} ${T_SOURCES})
  set_target_properties(${target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/test-bin)
  target_include_directories(${target} PRIVATE src ${SHARED}/game ${SHARED}/test ${CMAKE_SOURCE_DIR}/mods/pk-sort/test
    ${CMAKE_SOURCE_DIR}/mods/pk-craft/test)
  target_compile_options(${target} PRIVATE "/FI${SHARED}/test/silent.h")
  target_link_libraries(${target} PRIVATE ${T_LIBS})
endfunction()

add_subdirectory(loader)
add_subdirectory(mods/pk-compass)
add_subdirectory(mods/pk-graphics)
add_subdirectory(mods/pk-stash)
add_subdirectory(mods/pk-craft)
add_subdirectory(mods/pk-sort)
add_subdirectory(mods/better-movement)
add_subdirectory(mods/pk-relief)
add_subdirectory(mods/pk-quick-slots)
add_subdirectory(examples/empty-plugin)
