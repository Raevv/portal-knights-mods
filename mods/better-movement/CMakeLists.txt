pk_mod(better_movement OUTPUT Better_Movement
  SOURCES src/main.cpp src/menu.cpp src/movement.cpp src/settings.cpp ${GAME}/signature.cpp ${GAME}/hooks.cpp)
pk_test(movement_test SOURCES test/movement_test.cpp)
