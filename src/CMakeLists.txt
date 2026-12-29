# Domain, network and persistence. No dependency on the graphical interface.
file(GLOB MSE_CORE_SOURCES CONFIGURE_DEPENDS core/*.cpp core/*.h)
add_library(mse_core STATIC ${MSE_CORE_SOURCES} ${CMAKE_SOURCE_DIR}/data/catalog.qrc)
target_include_directories(mse_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(mse_core PUBLIC Qt6::Core mse_options
  PRIVATE CURL::libcurl ZLIB::ZLIB ${MSE_SQLITE} PkgConfig::LIBSECRET PkgConfig::LIBTORRENT)
if(MSE_WITH_ED2K)
  target_compile_definitions(mse_core PUBLIC MSE_WITH_ED2K)
  target_link_libraries(mse_core PRIVATE mse_ed2k)
endif()
if(MSE_WITH_TOR)
  target_compile_definitions(mse_core PRIVATE MSE_WITH_TOR)
  target_link_libraries(mse_core PRIVATE mse_tor)
endif()

if(MSE_WITH_I2P)
  target_compile_definitions(mse_core PRIVATE MSE_WITH_I2P)
  target_link_libraries(mse_core PRIVATE mse_i2p)
endif()
if(MSE_WITH_HYPHANET)
  target_compile_definitions(mse_core PRIVATE MSE_WITH_HYPHANET MSE_HYPHANET_FOLDER="${MSE_RPATH}/hyphanet")
  add_dependencies(mse_core mse_hyphanet)
endif()
if(MSE_WITH_LLM)
  target_compile_definitions(mse_core PRIVATE MSE_WITH_LLM)
  target_link_libraries(mse_core PRIVATE mse_llm)
endif()

# Files of electronic books: the only part of the command line program that needs Qt Gui.
add_library(mse_books STATIC books/BookFiles.cpp books/BookFiles.h)
target_link_libraries(mse_books PUBLIC mse_core Qt6::Gui)
if(TARGET Qt6::PdfWidgets)
  target_compile_definitions(mse_books PUBLIC MSE_WITH_PDF)
  target_link_libraries(mse_books PUBLIC Qt6::Pdf)
else()
  message(STATUS "Qt PDF was not found: the PDF files will open in the viewer of the desktop")
endif()

add_executable(meta-search-engine-cli cli/main.cpp)
target_link_libraries(meta-search-engine-cli PRIVATE mse_books)

# Graphical interface. The translations and the icons are compiled into it.
file(GLOB MSE_TRANSLATIONS CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/translations/*.ts)
set(MSE_QM_ENTRIES "")
foreach(translation ${MSE_TRANSLATIONS})
  get_filename_component(name ${translation} NAME_WE)
  string(APPEND MSE_QM_ENTRIES
    "    <file alias=\"${name}.qm\">${CMAKE_CURRENT_BINARY_DIR}/${name}.qm</file>\n")
endforeach()
file(CONFIGURE OUTPUT translations.qrc CONTENT
  "<RCC>\n  <qresource prefix=\"/i18n\">\n@MSE_QM_ENTRIES@  </qresource>\n</RCC>\n" @ONLY)
qt_add_translation(MSE_QM_FILES ${MSE_TRANSLATIONS} OPTIONS -silent)

file(GLOB_RECURSE MSE_GUI_SOURCES CONFIGURE_DEPENDS gui/*.cpp gui/*.h)
add_library(mse_gui STATIC ${MSE_GUI_SOURCES} ${MSE_QM_FILES}
  ${CMAKE_CURRENT_BINARY_DIR}/translations.qrc ${CMAKE_SOURCE_DIR}/data/resources.qrc)
target_link_libraries(mse_gui PUBLIC mse_books Qt6::Widgets Qt6::Svg Qt6::Network $<TARGET_NAME_IF_EXISTS:Qt6::PdfWidgets>)

add_executable(meta-search-engine app/main.cpp)
target_link_libraries(meta-search-engine PRIVATE mse_gui)

install(TARGETS meta-search-engine meta-search-engine-cli DESTINATION ${CMAKE_INSTALL_BINDIR})
