cmake_minimum_required(VERSION 3.22)
project(porchlight VERSION 0.5.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(PORCHLIGHT_SANITIZE "Build with AddressSanitizer and UBSan" OFF)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets Network OpenGLWidgets Test)
find_package(OpenSSL REQUIRED COMPONENTS Crypto)
find_package(PkgConfig REQUIRED)
pkg_check_modules(MPV REQUIRED IMPORTED_TARGET mpv)
pkg_check_modules(AV REQUIRED IMPORTED_TARGET libavformat libavcodec libavutil libswscale libswresample)
pkg_check_modules(SECRET REQUIRED IMPORTED_TARGET libsecret-1)

add_compile_options(-Wall -Wextra -Wpedantic)
if(PORCHLIGHT_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

add_library(porchlight_core STATIC
  src/core/BcCodec.cpp src/core/BcSession.cpp src/core/MediaParser.cpp
  src/core/Remuxer.cpp src/core/NvrHttp.cpp src/core/Secrets.cpp
  src/core/ByteQueue.cpp src/core/Recordings.cpp src/core/Boxes.cpp
  src/core/Edit.cpp src/core/Movie.cpp src/core/DeviceSettings.cpp)
target_include_directories(porchlight_core PUBLIC src/core)
target_link_libraries(porchlight_core PUBLIC Qt6::Core Qt6::Network
  PRIVATE OpenSSL::Crypto PkgConfig::AV PkgConfig::SECRET)

add_executable(porchlight-cli tools/cli.cpp)
target_link_libraries(porchlight-cli PRIVATE porchlight_core)

file(GLOB UI_SOURCES CONFIGURE_DEPENDS src/ui/*.cpp src/ui/*.h)
if(UI_SOURCES)
  add_executable(porchlight ${UI_SOURCES})
  target_link_libraries(porchlight PRIVATE porchlight_core Qt6::Widgets Qt6::OpenGLWidgets Qt6::Test PkgConfig::MPV)
  target_compile_definitions(porchlight PRIVATE PORCHLIGHT_VERSION="${PROJECT_VERSION}")
  install(TARGETS porchlight RUNTIME DESTINATION bin)
  install(FILES packaging/io.github.homelabineer.Porchlight.desktop DESTINATION share/applications)
  install(FILES packaging/io.github.homelabineer.Porchlight.svg DESTINATION share/icons/hicolor/scalable/apps)
  # The app carries its icon too, so it shows even where the desktop hasn't noticed the installed one.
  set(ICONS)
  foreach(size 32 48 64 128 256)
    list(APPEND ICONS packaging/icon-${size}.png)
    install(FILES packaging/icon-${size}.png DESTINATION share/icons/hicolor/${size}x${size}/apps
            RENAME io.github.homelabineer.Porchlight.png)
  endforeach()
  qt_add_resources(porchlight icons PREFIX / FILES ${ICONS} packaging/arrow-light.png packaging/arrow-dark.png packaging/check.png THIRD_PARTY.md)
endif()

enable_testing()
add_executable(test_core tests/test_core.cpp)
target_link_libraries(test_core PRIVATE porchlight_core Qt6::Test PkgConfig::AV)
add_test(NAME core COMMAND test_core)

add_executable(test_ui tests/test_ui.cpp src/ui/Layouts.cpp src/ui/PinLock.cpp src/ui/PinLock.h src/ui/LayoutEditor.cpp src/ui/LayoutEditor.h src/ui/Timeline.cpp src/ui/Timeline.h src/ui/SaveDialog.cpp src/ui/SaveDialog.h
  src/ui/CutLanes.cpp src/ui/CutLanes.h src/ui/Theme.cpp src/ui/Theme.h)
target_include_directories(test_ui PRIVATE src/ui)
target_link_libraries(test_ui PRIVATE porchlight_core Qt6::Widgets Qt6::Test)
add_test(NAME ui COMMAND test_ui)
set_tests_properties(ui PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
