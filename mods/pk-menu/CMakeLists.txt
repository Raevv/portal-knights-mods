pk_mod(pk_menu OUTPUT PK_Menu
  SOURCES src/main.cpp src/catalog.cpp src/tab.cpp ${GAME}/signature.cpp ${GAME}/hooks.cpp)
pk_test(menu_test SOURCES test/menu_test.cpp)
