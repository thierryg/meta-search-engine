# Added at the end of src/CMakeLists.txt of aMule: builds its daemon as a library.
# Only the functions of mse_ed2k.h are visible, so aMule, wxWidgets and Crypto++ cannot conflict
# with the libraries of the application.
add_library(mse-ed2k SHARED ${CORE_SOURCES} ${COMMON_SOURCES} amuled.cpp ${MSE_BRIDGE_DIR}/bridge.cpp)
get_target_property(MSE_DEFINITIONS amuled COMPILE_DEFINITIONS)
get_target_property(MSE_LIBRARIES amuled LINK_LIBRARIES)
target_compile_definitions(mse-ed2k PRIVATE ${MSE_DEFINITIONS} MSE_EMBEDDED)
target_include_directories(mse-ed2k PRIVATE ${SRC_DIR} ${CMAKE_BINARY_DIR} ${MSE_BRIDGE_DIR})
target_link_libraries(mse-ed2k PRIVATE ${MSE_LIBRARIES})
set_target_properties(mse-ed2k PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
  PUBLIC_HEADER ${MSE_BRIDGE_DIR}/mse_ed2k.h)
target_link_options(mse-ed2k PRIVATE -Wl,--version-script=${MSE_BRIDGE_DIR}/exports.map -Wl,-Bsymbolic
  -Wl,-z,nodelete -Wl,-z,relro,-z,now)
