# GoogleTest and GoogleMock: installed package, distribution sources, then download.
find_package(GTest QUIET)
if(NOT TARGET GTest::gmock)
  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  if(EXISTS /usr/src/googletest/CMakeLists.txt)
    add_subdirectory(/usr/src/googletest ${CMAKE_BINARY_DIR}/googletest EXCLUDE_FROM_ALL)
  else()
    include(FetchContent)
    FetchContent_Declare(googletest
      URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.tar.gz
      URL_HASH SHA256=8ad598c73ad796e0d8280b082cebd82a630d73e73cd3c70057938a6501bba5d7)
    FetchContent_MakeAvailable(googletest)
  endif()
  set(MSE_GMOCK gmock)
else()
  set(MSE_GMOCK GTest::gmock)
endif()

find_package(Qt6 REQUIRED COMPONENTS Test)

# The temporary files stay in memory: the database is written synchronously.
if(IS_DIRECTORY /dev/shm)
  set(MSE_TEST_TMP "TMPDIR=/dev/shm")
endif()

# The sanitizers slow the program several times.
set(MSE_TEST_TIMEOUT 60)
if(MSE_SANITIZERS)
  set(MSE_TEST_TIMEOUT 400)
endif()

# Each suite is cut in parts that run at the same time (sharding of GoogleTest).
function(mse_add_test name)
  cmake_parse_arguments(ARG "" "SHARDS" "SOURCES;LIBRARIES" ${ARGN})
  add_executable(${name} ${ARG_SOURCES})
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_compile_definitions(${name} PRIVATE MSE_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
  target_link_libraries(${name} PRIVATE ${ARG_LIBRARIES} Qt6::Test ZLIB::ZLIB ${MSE_GMOCK})
  math(EXPR last "${ARG_SHARDS} - 1")
  foreach(shard RANGE ${last})
    add_test(NAME ${name}.${shard} COMMAND ${name} --gtest_brief=1)
    set_tests_properties(${name}.${shard} PROPERTIES TIMEOUT ${MSE_TEST_TIMEOUT}
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen;${MSE_TEST_TMP};GTEST_TOTAL_SHARDS=${ARG_SHARDS};GTEST_SHARD_INDEX=${shard}")
  endforeach()
endfunction()

foreach(suite domain network providers storage services downloads accounts agents assistant searches hidden startup)
  mse_add_test(test_${suite} SHARDS 2 SOURCES unit/test_${suite}.cpp unit/main.cpp LIBRARIES mse_core)
endforeach()
target_link_libraries(test_downloads PRIVATE PkgConfig::LIBTORRENT)
if(MSE_WITH_HYPHANET)
  target_compile_definitions(test_hidden PRIVATE MSE_WITH_HYPHANET)
endif()
mse_add_test(test_books SHARDS 2 SOURCES unit/test_books.cpp LIBRARIES mse_books)
mse_add_test(test_gui SHARDS 4 SOURCES gui/test_gui.cpp gui/main.cpp LIBRARIES mse_gui)

# Images of the documentation: "make screenshots".
add_executable(screenshots EXCLUDE_FROM_ALL gui/screenshots.cpp)
target_include_directories(screenshots PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(screenshots PRIVATE mse_gui Qt6::Test ${MSE_GMOCK})

if(MSE_WITH_ED2K)
  add_executable(ed2k_peer engines/ed2k_peer.cpp)
  target_link_libraries(ed2k_peer PRIVATE mse_core)
  add_test(NAME ed2k_transfer COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/engines/test_ed2k.sh $<TARGET_FILE:ed2k_peer>)
  set_tests_properties(ed2k_transfer PROPERTIES TIMEOUT 90 SKIP_RETURN_CODE 77)
endif()

add_test(NAME cli COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_cli.sh $<TARGET_FILE:meta-search-engine-cli>)
add_test(NAME scripts COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_scripts.sh ${PROJECT_SOURCE_DIR})
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
  add_test(NAME translations COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/translations.py check)
  add_test(NAME tools COMMAND ${Python3_EXECUTABLE} -m unittest discover -s ${CMAKE_CURRENT_SOURCE_DIR}/tools)
endif()
