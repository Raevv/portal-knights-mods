pk_mod(pk_compass OUTPUT PK_Compass IMGUI compass_imconfig.h
  SOURCES src/main.cpp src/menu.cpp src/game.cpp src/compass.cpp src/images.cpp src/config.cpp
  LIBS d3d11 dxgi d3dcompiler)
pk_test(compass_test SOURCES test/compass_test.cpp LIBS d3d11 dxgi)
