pk_mod(pk_relief OUTPUT PK_Relief IMGUI relief_imconfig.h
  SOURCES src/main.cpp src/menu.cpp src/effect.cpp src/maker.cpp src/sculpt.cpp src/blocks.cpp src/patcher.cpp src/relief.rc
  LIBS d3d11 dxgi d3dcompiler windowscodecs cabinet ole32 user32)
file(GLOB CARRIED CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/shaders/* ${CMAKE_CURRENT_SOURCE_DIR}/src/data/*)
set_source_files_properties(src/relief.rc PROPERTIES OBJECT_DEPENDS "${CARRIED}")
pk_test(relief_test SOURCES test/relief_test.cpp src/blocks.cpp src/sculpt.cpp src/patcher.cpp LIBS d3dcompiler windowscodecs cabinet ole32)
target_compile_definitions(relief_test PRIVATE RELIEF_SRC=L"${CMAKE_CURRENT_SOURCE_DIR}/src/")
