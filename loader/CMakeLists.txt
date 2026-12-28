add_library(dinput8 SHARED src/dinput8main.cpp src/loader_core.cpp src/mod_manager.cpp src/logger.cpp
  src/proxy/dinput8_proxy.cpp src/proxy/dinput8.def)
set_target_properties(dinput8 PROPERTIES PREFIX "" RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
target_include_directories(dinput8 PRIVATE src ${SHARED}/sdk)
