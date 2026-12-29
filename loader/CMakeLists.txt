add_library(dinput8 SHARED src/dinput8main.cpp src/loader_core.cpp src/mod_manager.cpp src/logger.cpp
  src/proxy/dinput8_proxy.cpp src/proxy/dinput8.def
  src/menu/menu.cpp src/menu/catalog.cpp src/menu/tab.cpp src/menu/keys.cpp ${GAME}/signature.cpp ${GAME}/hooks.cpp ${MINHOOK_SOURCES})
set_target_properties(dinput8 PROPERTIES PREFIX "" RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
target_include_directories(dinput8 PRIVATE src ${SHARED}/sdk ${GAME} ${SHARED}/minhook/include)

pk_test(menu_test SOURCES test/menu_test.cpp)
pk_test(mod_settings_test SOURCES test/mod_settings_test.cpp)
# Plugins for menu_test: the lists of settings of two real mods, without the mods themselves.
foreach(plugin graphics movement stash bad unusual)
  add_library(test_${plugin} SHARED test/test_plugin.cpp)
  set_target_properties(test_${plugin} PROPERTIES PREFIX "" RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/test-bin)
  target_include_directories(test_${plugin} PRIVATE ${SHARED}/sdk)
endforeach()
target_sources(test_graphics PRIVATE ${CMAKE_SOURCE_DIR}/mods/pk-graphics/src/menu.cpp)
target_sources(test_stash PRIVATE ${CMAKE_SOURCE_DIR}/mods/pk-stash/src/menu.cpp)
target_sources(test_movement PRIVATE ${CMAKE_SOURCE_DIR}/mods/better-movement/src/menu.cpp)
target_compile_definitions(test_bad PRIVATE BAD_SETTINGS)
target_compile_definitions(test_unusual PRIVATE UNUSUAL_SETTINGS)
