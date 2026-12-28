# Built to make sure the example stays valid. It is not part of the releases.
pk_mod(pk_empty OUTPUT PK_Empty SOURCES main.cpp)
set_target_properties(pk_empty PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/examples)
