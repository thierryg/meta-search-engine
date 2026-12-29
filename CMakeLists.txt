cmake_minimum_required(VERSION 3.22)

include(cmake/SelectCompiler.cmake)

project(meta-search-engine
  VERSION 2.1.0
  DESCRIPTION "Federated search over web, ebook, archive, torrent, eD2k and onion sources"
  LANGUAGES C CXX)

option(MSE_WITH_ED2K "Integrate the eD2k and Kad engine of aMule; the program is then under the GPL" ON)
option(MSE_WITH_TOR "Integrate Tor" ON)
option(MSE_WITH_I2P "Integrate the I2P router i2pd" ON)
option(MSE_WITH_HYPHANET "Install the node of Hyphanet (fred), which needs Java" ON)
option(MSE_WITH_LLM "Integrate llama.cpp, which runs the local language models" ON)
option(MSE_BUILD_TESTS "Build the unit, GUI and script tests" ON)
option(MSE_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(MSE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(MSE_COVERAGE "Instrument the code for gcov/lcov" OFF)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

include(GNUInstallDirs)
include(CheckCXXSourceCompiles)

set(CMAKE_REQUIRED_FLAGS "${CMAKE_CXX23_STANDARD_COMPILE_OPTION}")
check_cxx_source_compiles("
  #include <expected>
  int main() { std::expected<int, int> v = 0; return *v; }" MSE_HAS_EXPECTED)
unset(CMAKE_REQUIRED_FLAGS)
if(NOT MSE_HAS_EXPECTED)
  message(FATAL_ERROR
    "The C++ compiler does not provide std::expected. Use GCC 12 or later "
    "(for example: cmake -DCMAKE_CXX_COMPILER=g++-12).")
endif()

find_package(Qt6 6.2 REQUIRED COMPONENTS Core Gui Widgets Network Svg LinguistTools)
# Reads the PDF files inside the program. Without it, they open in the viewer of the desktop.
find_package(Qt6 QUIET OPTIONAL_COMPONENTS Pdf PdfWidgets)
find_package(CURL 7.76 REQUIRED)
find_package(ZLIB REQUIRED)
find_package(SQLite3 REQUIRED)
set(MSE_SQLITE SQLite::SQLite3)
if(TARGET SQLite3::SQLite3) # Name used since CMake 4.3.
  set(MSE_SQLITE SQLite3::SQLite3)
endif()
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBSECRET REQUIRED IMPORTED_TARGET libsecret-1)
pkg_check_modules(LIBTORRENT REQUIRED IMPORTED_TARGET libtorrent-rasterbar>=2.0)
find_package(Threads REQUIRED)

# Folder of the libraries that only this program uses.
set(MSE_PRIVATE_LIBDIR ${CMAKE_INSTALL_LIBDIR}/meta-search-engine)
file(RELATIVE_PATH MSE_RPATH /${CMAKE_INSTALL_BINDIR} /${MSE_PRIVATE_LIBDIR})
set(CMAKE_INSTALL_RPATH $ORIGIN/${MSE_RPATH})

add_library(mse_options INTERFACE)
target_compile_options(mse_options INTERFACE
  -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wnon-virtual-dtor -Woverloaded-virtual
  $<$<BOOL:${MSE_WARNINGS_AS_ERRORS}>:-Werror>
  $<$<BOOL:${MSE_SANITIZERS}>:-fsanitize=address,undefined -fno-omit-frame-pointer>
  $<$<BOOL:${MSE_COVERAGE}>:--coverage -O0>
  -fstack-protector-strong)
target_compile_definitions(mse_options INTERFACE
  MSE_VERSION="${PROJECT_VERSION}" QT_NO_CAST_TO_ASCII
  $<$<AND:$<CONFIG:Release>,$<NOT:$<BOOL:${MSE_SANITIZERS}>>>:_FORTIFY_SOURCE=2>)
target_link_options(mse_options INTERFACE
  -Wl,-z,relro,-z,now
  $<$<BOOL:${MSE_SANITIZERS}>:-fsanitize=address,undefined>
  $<$<BOOL:${MSE_COVERAGE}>:--coverage>)

if(MSE_WITH_ED2K OR MSE_WITH_TOR OR MSE_WITH_I2P OR MSE_WITH_HYPHANET OR MSE_WITH_LLM)
  add_subdirectory(engines)
endif()
add_subdirectory(src)

if(MSE_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

install(FILES data/meta-search-engine.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/io.github.thierryg.meta-search-engine.metainfo.xml
  DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
install(FILES data/icons/meta-search-engine.svg
  DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE README.md DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/meta-search-engine)
