pk_mod(pk_sort OUTPUT PK_Sort IMGUI sort_imconfig.h
  SOURCES src/main.cpp src/menu.cpp src/watcher.cpp src/sort_plan.cpp src/settings.cpp src/execution.cpp src/button.cpp
    ${GAME}/inventory.cpp ${GAME}/signature.cpp ${GAME}/image.cpp
  LIBS d3d11 dxgi d3dcompiler windowscodecs ole32)
pk_test(inventory_test SOURCES test/inventory_test.cpp)
pk_test(execution_test SOURCES test/execution_test.cpp)
pk_test(button_test SOURCES test/button_test.cpp LIBS d3d11 dxgi)
target_compile_definitions(button_test PRIVATE BUTTON_IMAGE="config/pk_sort_button.png")
pk_test(sort_plan_test SOURCES test/sort_plan_test.cpp src/sort_plan.cpp)
