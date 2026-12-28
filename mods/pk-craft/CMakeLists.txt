pk_mod(pk_craft OUTPUT PK_Craft
  SOURCES src/main.cpp src/menu.cpp src/recipes.cpp src/missing.cpp src/transfer.cpp src/fetch.cpp src/menu_counts.cpp src/settings.cpp
    ${GAME}/chests.cpp ${GAME}/inventory.cpp ${GAME}/signature.cpp ${GAME}/hooks.cpp)
pk_test(chests_test SOURCES test/chests_test.cpp)
pk_test(transfer_test SOURCES test/transfer_test.cpp)
pk_test(together_test SOURCES test/together_test.cpp)
pk_test(default_config_test SOURCES test/default_config_test.cpp)
