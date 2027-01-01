cmake_minimum_required(VERSION 3.22)
project(drogue VERSION 0.5.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets Network Multimedia)
option(DROGUE_TESTS "Build the tests" OFF)

include(FetchContent)
FetchContent_Declare(phantom
    URL https://github.com/randrew/phantomstyle/archive/309c97a955f6cdfb1987d1dd04c34d667e4bfce1.tar.gz
    URL_HASH SHA256=e38f92c1324c33fd4497a788b4ccf1c22c332000ecbdbcf8a75564e04007463e
    PATCH_COMMAND ${CMAKE_COMMAND} -P ${CMAKE_SOURCE_DIR}/packaging/phantom.cmake
    SOURCE_SUBDIR none)
FetchContent_MakeAvailable(phantom)
set(phantom ${phantom_SOURCE_DIR}/src/phantom)

qt_add_library(core STATIC
    src/model.cpp src/model.h
    src/prefs.cpp src/prefs.h
    src/proto.cpp src/proto.h
    src/client.cpp src/client.h
    src/accounts.cpp src/accounts.h
    src/markup.cpp src/markup.h
    src/theme.cpp src/theme.h
    src/media.cpp src/media.h
    src/emoji.cpp src/emoji.h
    src/sidebar.cpp src/sidebar.h
    src/viewer.cpp src/viewer.h
    src/glide.cpp src/glide.h
    src/chat.cpp src/chat.h
    src/channel.cpp src/channel.h
    src/pages.cpp src/pages.h
    src/dialogs.cpp src/dialogs.h
    src/desk.cpp src/desk.h
    src/picker.cpp src/picker.h
    src/server.cpp src/server.h
    src/window.cpp src/window.h
    ${phantom}/phantomstyle.cpp ${phantom}/phantomstyle.h
    ${phantom}/phantomcolor.cpp ${phantom}/phantomcolor.h)
target_include_directories(core PUBLIC src PRIVATE ${phantom})
target_link_libraries(core PUBLIC Qt6::Widgets Qt6::Network Qt6::Multimedia)
target_compile_definitions(core PUBLIC DROGUE_VERSION="${PROJECT_VERSION}" QT_NO_CAST_TO_ASCII)

set(assets assets/icons.json assets/emoji.json assets/emoji.png assets/icon.png)
qt_add_executable(drogue WIN32 src/main.cpp)
target_link_libraries(drogue PRIVATE core)
qt_add_resources(drogue assets PREFIX / BASE assets FILES ${assets})

file(READ session/session.js session_text)
file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/session/session_js.h
    CONTENT "#pragma once\ninline constexpr char sessionScript[] = R\"JS(@session_text@)JS\";\n" @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS session/session.js)

if(WIN32)
    FetchContent_Declare(webview
        URL https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/1.0.4443.33
        URL_HASH SHA256=a570cb0767db31c525040c4f889aa32cedbd71ff92d5fc2e0e98b85f9530d44b
        DOWNLOAD_NAME webview.zip
        SOURCE_SUBDIR none)
    FetchContent_MakeAvailable(webview)
    add_executable(drogue-login WIN32 session/windows.cpp session/host.h assets/icon.rc)
    target_include_directories(drogue-login PRIVATE ${webview_SOURCE_DIR}/build/native/include)
    target_link_libraries(drogue-login PRIVATE ${webview_SOURCE_DIR}/build/native/x64/WebView2LoaderStatic.lib version shlwapi)
    target_compile_definitions(drogue-login PRIVATE UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
    target_sources(drogue PRIVATE assets/icon.rc)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
    include(InstallRequiredSystemLibraries)
    install(TARGETS drogue drogue-login RUNTIME DESTINATION .)
    install(FILES README.md LICENSE CREDITS.md DESTINATION .)
    qt_generate_deploy_script(TARGET drogue OUTPUT_SCRIPT deploy CONTENT "
set(QT_DEPLOY_BIN_DIR .)
qt_deploy_runtime_dependencies(EXECUTABLE drogue.exe
    DEPLOY_TOOL_OPTIONS --no-translations --no-system-d3d-compiler --no-system-dxc-compiler --no-opengl-sw --no-compiler-runtime)
")
    install(SCRIPT ${deploy})
    set(CPACK_GENERATOR ZIP)
    set(CPACK_PACKAGE_FILE_NAME Drogue-${PROJECT_VERSION}-windows-x64)
else()
    find_package(PkgConfig REQUIRED)
    find_package(Threads REQUIRED)
    pkg_check_modules(webkit REQUIRED IMPORTED_TARGET webkit2gtk-4.1)
    add_executable(drogue-login session/linux.cpp session/host.h)
    target_link_libraries(drogue-login PRIVATE PkgConfig::webkit Threads::Threads)
    include(GNUInstallDirs)
    install(TARGETS drogue drogue-login RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES packaging/drogue.desktop DESTINATION share/applications)
    install(FILES assets/icon.png DESTINATION share/icons/hicolor/256x256/apps RENAME drogue.png)
    install(FILES LICENSE DESTINATION share/doc/drogue RENAME copyright)
    install(FILES CREDITS.md DESTINATION share/doc/drogue)
    set(CPACK_GENERATOR DEB)
    set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
    set(CPACK_STRIP_FILES ON)
    set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
    set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Drogue contributors <noreply@drogue.invalid>")
    set(CPACK_DEBIAN_PACKAGE_SECTION net)
    set(CPACK_DEBIAN_PACKAGE_CONFLICTS pullcord)
    set(CPACK_DEBIAN_PACKAGE_REPLACES pullcord)
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    set(CPACK_DEBIAN_PACKAGE_DEPENDS qt6-image-formats-plugins)
    set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "qt6-wayland")
    set(CPACK_DEBIAN_PACKAGE_SUGGESTS fonts-noto-cjk)
endif()
target_include_directories(drogue-login PRIVATE ${CMAKE_BINARY_DIR}/session)
set_target_properties(drogue-login PROPERTIES AUTOMOC OFF AUTORCC OFF)

if(DROGUE_TESTS)
    enable_testing()
    find_package(Qt6 REQUIRED COMPONENTS Test)
    qt_add_executable(drogue-tests tests/tests.cpp)
    qt_add_resources(drogue-tests assets PREFIX / BASE assets FILES ${assets})
    target_include_directories(drogue-tests PRIVATE session ${CMAKE_BINARY_DIR}/session)
    target_link_libraries(drogue-tests PRIVATE core Qt6::Test)
    add_test(NAME drogue COMMAND drogue-tests)
endif()

set(CPACK_PACKAGE_VENDOR Drogue)
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Discord client in the style of Ripcord")
set(CPACK_PACKAGE_CONTACT "Drogue contributors <noreply@drogue.invalid>")
set(CPACK_VERBATIM_VARIABLES ON)
set(CPACK_INSTALL_DEFAULT_DIRECTORY_PERMISSIONS
    OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
include(CPack)
