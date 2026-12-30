pk_mod(pk_quick_slots OUTPUT PK_QuickSlots IMGUI quick_slots_imconfig.h
  SOURCES src/main.cpp src/menu.cpp src/game_ui.cpp src/overlay.cpp src/slots.cpp src/items.cpp src/settings.cpp src/quick_slots.rc
    ${GAME}/chests.cpp ${GAME}/inventory.cpp ${GAME}/image.cpp ${GAME}/signature.cpp ${GAME}/hooks.cpp
  LIBS d3d11 dxgi d3dcompiler windowscodecs ole32 user32)
target_compile_definitions(pk_quick_slots PRIVATE PK_ITEM_USE)
set_source_files_properties(src/quick_slots.rc PROPERTIES OBJECT_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/slot.png)
pk_test(quick_slots_test SOURCES test/quick_slots_test.cpp src/items.cpp LIBS d3d11 dxgi)
