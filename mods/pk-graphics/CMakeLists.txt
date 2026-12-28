pk_mod(pk_graphics OUTPUT pk-graphics
  SOURCES src/main.cpp src/menu.cpp src/renderer.cpp src/shaders.cpp src/config.cpp src/capture.cpp src/shaders.rc
  LIBS d3d11 dxgi d3dcompiler windowscodecs ole32 user32)
file(GLOB HLSL CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/shaders/*.hlsl*)
set_source_files_properties(src/shaders.rc PROPERTIES OBJECT_DEPENDS "${HLSL}")
# A small DirectX 11 program that draws like the game does, to test without it.
pk_test(graphics_test SOURCES test/graphics_test.cpp LIBS d3d11 dxgi d3dcompiler user32)
