# Network engines built from the source code of other projects. Each one becomes a shared library
# that only shows a small C interface, and runs in a thread of the application. The node of Hyphanet
# is the exception: it is a Java program, which the application runs in its own process.
#
#   mse-ed2k   aMule (GPL-2.0-or-later) with wxBase and Crypto++
#   mse-tor    Tor (BSD-3-Clause)
#   mse-i2p    i2pd (BSD-3-Clause)
#   mse-llm    llama.cpp (MIT)
#   hyphanet   fred (GPL-2.0-or-later), already compiled by its project
#
# The versions and the SHA-256 of the archives are fixed. For a build without network, put the
# archives in a directory and set MSE_ARCHIVES to it.
include(ExternalProject)
include(ProcessorCount)

set(MSE_ARCHIVES "" CACHE PATH "Directory with the archives of the engines, instead of a download")
ProcessorCount(MSE_CPUS)
if(MSE_CPUS EQUAL 0)
  set(MSE_CPUS 2)
endif()
set(MSE_ENGINE_JOBS ${MSE_CPUS} CACHE STRING "Parallel compilations of the engines")

set(MSE_ENGINES_ROOT ${CMAKE_CURRENT_BINARY_DIR}/work)
set(MSE_ENGINE_CFLAGS "-O2 -fPIC -fstack-protector-strong")
set(MSE_ENGINES "")

# mse_engine(<name> <file> <url> <sha256> ...): external project with a verified archive.
function(mse_engine name file url hash)
  if(MSE_ARCHIVES AND EXISTS "${MSE_ARCHIVES}/${file}")
    set(url "${MSE_ARCHIVES}/${file}")
  endif()
  ExternalProject_Add(${name}
    PREFIX ${MSE_ENGINES_ROOT}/${name}
    URL ${url}
    URL_HASH SHA256=${hash}
    DOWNLOAD_NAME ${file}
    LOG_DOWNLOAD ON LOG_PATCH ON LOG_CONFIGURE ON LOG_BUILD ON LOG_INSTALL ON LOG_OUTPUT_ON_FAILURE ON
    ${ARGN})
endfunction()

if(MSE_WITH_ED2K)
  find_program(MSE_PATCH patch REQUIRED)
  set(wx ${MSE_ENGINES_ROOT}/wxbase/install)
  mse_engine(wxbase wxWidgets-3.2.12.tar.bz2
    https://github.com/wxWidgets/wxWidgets/releases/download/v3.2.12/wxWidgets-3.2.12.tar.bz2
    a62719bb5e1dcc41c1a6fc1eecd499c7ee8521f70402c7b1bb3342a1e16344e0
    INSTALL_DIR ${wx}
    CMAKE_ARGS -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR> -DCMAKE_INSTALL_LIBDIR=lib
      -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER} -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}
      -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DCMAKE_CXX_VISIBILITY_PRESET=hidden
      -DwxBUILD_SHARED=OFF -DwxUSE_GUI=OFF -DwxUSE_REGEX=builtin -DwxUSE_EXPAT=builtin
      -DwxUSE_LIBLZMA=OFF -DwxUSE_SECRETSTORE=OFF -DwxUSE_WEBREQUEST=ON -DwxUSE_WEBREQUEST_CURL=ON
    BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --parallel ${MSE_ENGINE_JOBS}
    BUILD_BYPRODUCTS ${wx}/bin/wx-config)

  set(library ${MSE_ENGINES_ROOT}/amule/build/src/libmse-ed2k.so)
  mse_engine(amule amule-3.2.0.tar.gz
    https://github.com/amule-org/amule/archive/refs/tags/3.2.0.tar.gz
    0be8014d7db4c28240167820855095041dd9826a360a6174b4a0bc4b040ce7a1
    DEPENDS wxbase
    BINARY_DIR ${MSE_ENGINES_ROOT}/amule/build
    PATCH_COMMAND ${MSE_PATCH} -p1 -N -i ${CMAKE_CURRENT_SOURCE_DIR}/ed2k/amule-3.2.0-embedded.patch
    CMAKE_ARGS -DCMAKE_BUILD_TYPE=Release -DCMAKE_POSITION_INDEPENDENT_CODE=ON
      -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER} -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}
      -DwxWidgets_CONFIG_EXECUTABLE=${wx}/bin/wx-config -DCMAKE_PREFIX_PATH=${wx}
      -DBUILD_MONOLITHIC=OFF -DBUILD_DAEMON=ON -DBUILD_ED2K=OFF -DBUILD_REMOTEGUI=OFF
      -DBUILD_TESTING=OFF -DENABLE_BFD=OFF -DENABLE_IP2COUNTRY=OFF -DENABLE_NLS=OFF
      -DENABLE_UPNP=OFF -DENABLE_MEDIA_PROBE=OFF -DENABLE_VERSION_CHECK=OFF -DENABLE_UTP=OFF
      -DENABLE_QUIC=OFF -DENABLE_NAT_TRAVERSAL=OFF -DENABLE_IPV6=OFF
      -DMSE_BRIDGE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/ed2k
    BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --parallel ${MSE_ENGINE_JOBS} --target mse-ed2k
    INSTALL_COMMAND ${CMAKE_COMMAND} -E true
    BUILD_BYPRODUCTS ${library})
  # A change of the bridge compiles it again.
  ExternalProject_Add_StepDependencies(amule build ${CMAKE_CURRENT_SOURCE_DIR}/ed2k/bridge.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/ed2k/mse_ed2k.h ${CMAKE_CURRENT_SOURCE_DIR}/ed2k/exports.map)
  add_library(mse_ed2k SHARED IMPORTED GLOBAL)
  set_target_properties(mse_ed2k PROPERTIES IMPORTED_LOCATION ${library}
    INTERFACE_INCLUDE_DIRECTORIES ${CMAKE_CURRENT_SOURCE_DIR}/ed2k)
  add_dependencies(mse_ed2k amule)
  install(FILES ${library} DESTINATION ${MSE_PRIVATE_LIBDIR}
    PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
endif()

if(MSE_WITH_TOR)
  find_package(OpenSSL REQUIRED)
  pkg_check_modules(LIBEVENT REQUIRED IMPORTED_TARGET libevent)
  find_program(MSE_MAKE NAMES gmake make REQUIRED)
  set(archive ${MSE_ENGINES_ROOT}/tor/src/tor/libtor.a)
  mse_engine(tor tor-0.4.9.18.tar.gz
    https://dist.torproject.org/tor-0.4.9.18.tar.gz
    d40321e3b9fadd8783e2c9d1606586592f2c65184b1c6e81d1fbe3fd586cdc59
    BUILD_IN_SOURCE ON
    CONFIGURE_COMMAND ${CMAKE_COMMAND} -E env CC=${CMAKE_C_COMPILER} CFLAGS=${MSE_ENGINE_CFLAGS}
      ac_cv_search_cap_init=no ac_cv_lib_cap_cap_init=no tor_cv_cflags__fPIE=no # A library needs -fPIC only.
      ./configure --disable-asciidoc --disable-manpage --disable-html-manual
      --disable-tool-name-check --disable-module-relay --disable-module-dirauth --disable-lzma
      --disable-zstd --disable-systemd --disable-seccomp --disable-unittests
    BUILD_COMMAND ${MSE_MAKE} -j${MSE_ENGINE_JOBS} libtor.a
    INSTALL_COMMAND ${CMAKE_COMMAND} -E true
    BUILD_BYPRODUCTS ${archive})
  add_library(mse_tor SHARED tor/mse_tor.c tor/mse_tor.h)
  add_dependencies(mse_tor tor)
  set_target_properties(mse_tor PROPERTIES OUTPUT_NAME mse-tor AUTOMOC OFF C_VISIBILITY_PRESET hidden C_STANDARD 11)
  target_include_directories(mse_tor PUBLIC tor PRIVATE ${MSE_ENGINES_ROOT}/tor/src/tor/src/feature/api)
  target_link_libraries(mse_tor PRIVATE ${archive} PkgConfig::LIBEVENT OpenSSL::SSL OpenSSL::Crypto
    ZLIB::ZLIB Threads::Threads m)
  target_link_options(mse_tor PRIVATE -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/tor/exports.map
    -Wl,-Bsymbolic -Wl,-z,nodelete -Wl,-z,relro,-z,now)
  # Countries of the addresses, for the choice of the relays.
  set(geoip ${MSE_ENGINES_ROOT}/tor/src/tor/src/config/geoip ${MSE_ENGINES_ROOT}/tor/src/tor/src/config/geoip6)
  add_custom_command(TARGET mse_tor POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:mse_tor>/tor-data
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${geoip} $<TARGET_FILE_DIR:mse_tor>/tor-data)
  install(FILES ${geoip} DESTINATION ${MSE_PRIVATE_LIBDIR}/tor-data)
  install(TARGETS mse_tor LIBRARY DESTINATION ${MSE_PRIVATE_LIBDIR})
endif()

if(MSE_WITH_I2P)
  find_package(OpenSSL REQUIRED)
  find_package(Boost REQUIRED COMPONENTS filesystem program_options)
  set(i2pd ${MSE_ENGINES_ROOT}/i2pd/build)
  set(source ${MSE_ENGINES_ROOT}/i2pd/src/i2pd)
  set(archives ${i2pd}/libi2pdclient.a ${i2pd}/libi2pd.a ${i2pd}/libi2pdlang.a)
  mse_engine(i2pd i2pd-3.0.0.tar.gz
    https://github.com/PurpleI2P/i2pd/archive/refs/tags/3.0.0.tar.gz
    3bebc9567658944d388c382fbec61b7bc583dfa9982028b42b96eeb354f79bd3
    SOURCE_SUBDIR build
    BINARY_DIR ${i2pd}
    CMAKE_ARGS -DCMAKE_BUILD_TYPE=Release -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DBUILD_SHARED_LIBS=OFF
      -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER} -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}
      -DWITH_BINARY=OFF -DWITH_LIBRARY=ON -DWITH_TORRENTS=OFF -DWITH_UPNP=OFF
    BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --parallel ${MSE_ENGINE_JOBS}
    INSTALL_COMMAND ${CMAKE_COMMAND} -E true
    BUILD_BYPRODUCTS ${archives})
  add_library(mse_i2p SHARED i2p/mse_i2p.cpp i2p/mse_i2p.h)
  add_dependencies(mse_i2p i2pd)
  set_target_properties(mse_i2p PROPERTIES OUTPUT_NAME mse-i2p AUTOMOC OFF CXX_VISIBILITY_PRESET hidden)
  target_compile_definitions(mse_i2p PRIVATE NO_TORRENTS)
  target_include_directories(mse_i2p PUBLIC i2p)
  target_include_directories(mse_i2p SYSTEM PRIVATE ${source}/libi2pd ${source}/libi2pd_client ${source}/i18n)
  target_link_libraries(mse_i2p PRIVATE ${archives} Boost::filesystem Boost::program_options
    OpenSSL::SSL OpenSSL::Crypto ZLIB::ZLIB Threads::Threads)
  target_link_options(mse_i2p PRIVATE -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/i2p/exports.map
    -Wl,-Bsymbolic -Wl,-z,nodelete -Wl,-z,relro,-z,now)
  install(TARGETS mse_i2p LIBRARY DESTINATION ${MSE_PRIVATE_LIBDIR})
  # Keys of the computers that give the first addresses of the network.
  add_custom_command(TARGET mse_i2p POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_directory
    ${source}/contrib/certificates $<TARGET_FILE_DIR:mse_i2p>/i2p-certificates)
  install(DIRECTORY ${source}/contrib/certificates/ DESTINATION ${MSE_PRIVATE_LIBDIR}/i2p-certificates)
endif()

if(MSE_WITH_HYPHANET)
  # The Debian package of the project contains the node, its libraries and the addresses of the first
  # nodes. Java runs the same files on every processor. CMake opens it without dpkg.
  set(node ${CMAKE_CURRENT_BINARY_DIR}/hyphanet)
  set(java usr/share/java)
  mse_engine(mse_hyphanet freenet_0.7.5+1507-1_amd64.deb
    https://github.com/hyphanet/fred/releases/download/build01507/freenet_0.7.5%2B1507-1_amd64.deb
    0dda10df155be6eac88a6124c060e9a21ab9a85b346d034e382a6f65c75bb4d4
    DOWNLOAD_NO_EXTRACT ON
    CONFIGURE_COMMAND ${CMAKE_COMMAND} -E tar xf <DOWNLOADED_FILE> data.tar.zst
    COMMAND ${CMAKE_COMMAND} -E tar xf data.tar.zst
    BUILD_COMMAND ${CMAKE_COMMAND} -E make_directory ${node}
    COMMAND ${CMAKE_COMMAND} -E copy_if_different usr/share/freenet/seednodes.fref ${node}/seednodes.fref
    COMMAND ${CMAKE_COMMAND} -E copy_if_different usr/share/doc/freenet/copyright ${node}/copyright
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${java}/freenet-0.7.5+1507.jar ${node}/freenet.jar
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${java}/freenet-ext-29-0.7.5+1507.jar ${node}/freenet-ext.jar
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${java}/bcprov-jdk15on-1.59-0.7.5+1507.jar ${node}/bcprov.jar
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${java}/jna-4.5.2-0.7.5+1507.jar ${node}/jna.jar
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${java}/jna-platform-4.5.2-0.7.5+1507.jar ${node}/jna-platform.jar
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${java}/pebble-3.1.5-0.7.5+1507.jar ${node}/pebble.jar
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${java}/slf4j-api-1.7.25-0.7.5+1507.jar ${node}/slf4j-api.jar
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${java}/unbescape-1.1.6.RELEASE-0.7.5+1507.jar ${node}/unbescape.jar
    INSTALL_COMMAND ${CMAKE_COMMAND} -E true)
  install(DIRECTORY ${node}/ DESTINATION ${MSE_PRIVATE_LIBDIR}/hyphanet)
endif()

if(MSE_WITH_LLM)
  set(llama ${MSE_ENGINES_ROOT}/llama/build)
  set(archives ${llama}/src/libllama.a ${llama}/vendor/hash/libvendor-hash.a ${llama}/vendor/wuffs/libvendor-wuffs.a
    ${llama}/ggml/src/libggml.a ${llama}/ggml/src/libggml-cpu.a ${llama}/ggml/src/libggml-base.a)
  # The library uses the instructions of this processor, unless the package is for other computers.
  option(MSE_LLM_NATIVE "Optimize the local language models for the processor of this computer" ON)
  mse_engine(llama llama.cpp-1.2.0.tar.gz
    https://github.com/ggml-org/llama.cpp/archive/refs/tags/v1.2.0.tar.gz
    37b7738ab4410424bc0534720c39b9cfd0157f2ee99f971b2428f512c386f895
    BINARY_DIR ${llama}
    CMAKE_ARGS -DCMAKE_BUILD_TYPE=Release -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DBUILD_SHARED_LIBS=OFF
      -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER} -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}
      -DLLAMA_BUILD_COMMON=OFF -DLLAMA_BUILD_TESTS=OFF -DLLAMA_BUILD_TOOLS=OFF -DLLAMA_BUILD_EXAMPLES=OFF
      -DLLAMA_BUILD_SERVER=OFF -DLLAMA_BUILD_APP=OFF -DLLAMA_OPENSSL=OFF
      -DGGML_OPENMP=OFF -DGGML_CCACHE=OFF -DGGML_NATIVE=${MSE_LLM_NATIVE}
    BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --parallel ${MSE_ENGINE_JOBS}
    INSTALL_COMMAND ${CMAKE_COMMAND} -E true
    BUILD_BYPRODUCTS ${archives})
  add_library(mse_llm SHARED llm/mse_llm.cpp llm/mse_llm.h)
  add_dependencies(mse_llm llama)
  set_target_properties(mse_llm PROPERTIES OUTPUT_NAME mse-llm AUTOMOC OFF CXX_VISIBILITY_PRESET hidden)
  target_include_directories(mse_llm PUBLIC llm)
  target_include_directories(mse_llm SYSTEM PRIVATE ${MSE_ENGINES_ROOT}/llama/src/llama/include ${MSE_ENGINES_ROOT}/llama/src/llama/ggml/include)
  target_link_libraries(mse_llm PRIVATE ${archives} Threads::Threads ${CMAKE_DL_LIBS})
  target_link_options(mse_llm PRIVATE -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/llm/exports.map
    -Wl,-Bsymbolic -Wl,-z,nodelete -Wl,-z,relro,-z,now)
  install(TARGETS mse_llm LIBRARY DESTINATION ${MSE_PRIVATE_LIBDIR})
endif()
