pk_mod(pk_stash OUTPUT PK_Stash IMGUI stash_imconfig.h
  SOURCES src/main.cpp src/menu.cpp src/transfer.cpp src/stash.cpp src/settings.cpp src/button.cpp
    ${GAME}/chests.cpp ${GAME}/inventory.cpp ${GAME}/image.cpp ${GAME}/signature.cpp ${GAME}/hooks.cpp
  LIBS d3d11 dxgi d3dcompiler windowscodecs ole32)
pk_test(stash_test SOURCES test/stash_test.cpp LIBS d3d11 dxgi)
