# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.22)
project(reostation VERSION 0.48.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(REOSTATION_DEB "Make a .deb package; see packaging/deb/build.sh" OFF)
option(REOSTATION_SANITIZE "Build with AddressSanitizer and UBSan" OFF)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets Network OpenGLWidgets Test)
find_package(OpenSSL REQUIRED COMPONENTS Crypto)
find_package(PkgConfig REQUIRED)
if(WIN32) # MSYS2's mpv.pc names a folder that only its own shell knows
  find_path(MPV_INCLUDE mpv/client.h REQUIRED)
  find_library(MPV_LIBRARY mpv REQUIRED)
  add_library(PkgConfig::MPV INTERFACE IMPORTED)
  target_include_directories(PkgConfig::MPV INTERFACE ${MPV_INCLUDE})
  target_link_libraries(PkgConfig::MPV INTERFACE ${MPV_LIBRARY})
else()
  pkg_check_modules(MPV REQUIRED IMPORTED_TARGET mpv)
endif()
pkg_check_modules(AV REQUIRED IMPORTED_TARGET libavformat libavcodec libavutil libswscale libswresample)
# What each system does its own way: passwords, the microphone, starting at sign-in, keeping the screen on, notifications.
if(WIN32)
  set(OWN_CORE src/core/Secrets_win.cpp)
  set(OWN_CORE_LIBS advapi32)
  set(OWN_UI_LIBS winmm)
  set(OWN_TEST_UI src/ui/Autostart_win.cpp src/ui/Microphone_win.cpp)
else()
  find_package(Qt6 6.5 REQUIRED COMPONENTS DBus)
  pkg_check_modules(PULSE REQUIRED IMPORTED_TARGET libpulse-simple libpulse)
  pkg_check_modules(SECRET REQUIRED IMPORTED_TARGET libsecret-1)
  set(OWN_CORE src/core/Secrets.cpp)
  set(OWN_CORE_LIBS PkgConfig::SECRET)
  set(OWN_UI_LIBS Qt6::DBus PkgConfig::PULSE)
  set(OWN_TEST_UI src/ui/Autostart.cpp src/ui/Microphone.cpp)
endif()

add_compile_options(-Wall -Wextra -Wpedantic)
if(REOSTATION_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

add_library(reostation_core STATIC
  src/core/BcCodec.cpp src/core/BcSession.cpp src/core/MediaParser.cpp
  src/core/Remuxer.cpp src/core/NvrHttp.cpp ${OWN_CORE}
  src/core/ByteQueue.cpp src/core/LiveLine.cpp src/core/Recordings.cpp src/core/Boxes.cpp
  src/core/Edit.cpp src/core/Movie.cpp src/core/DeviceSettings.cpp src/core/Talk.cpp src/core/Ptz.cpp src/core/EventPictures.cpp src/core/Alerts.cpp src/core/Follow.cpp src/core/Care.cpp src/core/Devices.cpp src/core/Report.cpp src/core/Health.cpp src/core/Deter.cpp src/core/Find.cpp src/core/Updates.cpp)
target_include_directories(reostation_core PUBLIC src/core)
# Packagers: dnf, apt, file for something people download by hand, or anything else for another package manager.
# deb is our own package, which looks whether its update source is on.
# Flatpak is noticed by itself.
set(REOSTATION_CHANNEL "source" CACHE STRING "How this build is installed, so the update check can say how to update it")
set_source_files_properties(src/core/Updates.cpp PROPERTIES COMPILE_DEFINITIONS "REOSTATION_CHANNEL=\"${REOSTATION_CHANNEL}\"")
target_link_libraries(reostation_core PUBLIC Qt6::Core Qt6::Network
  PRIVATE OpenSSL::Crypto PkgConfig::AV ${OWN_CORE_LIBS})

add_executable(reostation-cli tools/cli.cpp)
target_link_libraries(reostation-cli PRIVATE reostation_core)

# Plays the made-up footage of tools/demo-set as if it were a recorder. For demos and tests; not installed.
add_executable(pretend-recorder tools/pretend-recorder/main.cpp tools/pretend-recorder/Footage.cpp tools/pretend-recorder/Footage.h
  tools/pretend-recorder/Stamp.cpp tools/pretend-recorder/Stamp.h)
target_link_libraries(pretend-recorder PRIVATE reostation_core Qt6::Gui PkgConfig::AV)

file(GLOB UI_SOURCES CONFIGURE_DEPENDS src/ui/*.cpp src/ui/*.h)
if(WIN32)
  list(FILTER UI_SOURCES EXCLUDE REGEX "/(Autostart|Microphone)\\.cpp$")
else()
  list(FILTER UI_SOURCES EXCLUDE REGEX "_win\\.cpp$")
endif()
if(UI_SOURCES)
  add_executable(reostation ${UI_SOURCES})
  set_target_properties(reostation PROPERTIES WIN32_EXECUTABLE ON) # no black window behind it
  if(WIN32)
    enable_language(RC)
    configure_file(packaging/windows/reostation.rc.in reostation.rc @ONLY)
    target_sources(reostation PRIVATE ${CMAKE_BINARY_DIR}/reostation.rc) # its icon and name
  endif()
  target_link_libraries(reostation PRIVATE reostation_core Qt6::Widgets Qt6::OpenGLWidgets Qt6::Test PkgConfig::MPV ${OWN_UI_LIBS})
  target_compile_definitions(reostation PRIVATE REOSTATION_VERSION="${PROJECT_VERSION}")
  install(TARGETS reostation RUNTIME DESTINATION bin)
  if(REOSTATION_DEB) # has its own place for the license
    include(packaging/deb/deb.cmake)
  else()
    install(FILES LICENSE THIRD_PARTY.md DESTINATION share/licenses/reostation)
  endif()
  install(FILES packaging/io.github.homelabineer.ReoStation.metainfo.xml DESTINATION share/metainfo)
  install(FILES packaging/io.github.homelabineer.ReoStation.desktop DESTINATION share/applications)
  install(FILES packaging/io.github.homelabineer.ReoStation.svg DESTINATION share/icons/hicolor/scalable/apps)
  # The app carries its icon too, so it shows even where the desktop hasn't noticed the installed one.
  set(ICONS)
  foreach(size 32 48 64 128 256)
    list(APPEND ICONS packaging/icon-${size}.png)
    install(FILES packaging/icon-${size}.png DESTINATION share/icons/hicolor/${size}x${size}/apps
            RENAME io.github.homelabineer.ReoStation.png)
  endforeach()
  file(GLOB HELP CONFIGURE_DEPENDS RELATIVE ${CMAKE_SOURCE_DIR} docs/help/*.md docs/images/*.webp)
  qt_add_resources(reostation help PREFIX / FILES ${HELP})
  qt_add_resources(reostation icons PREFIX / FILES ${ICONS} packaging/arrow-light.png packaging/arrow-dark.png packaging/check.png THIRD_PARTY.md LICENSE)
endif()

enable_testing()
add_executable(test_core tests/test_core.cpp)
target_compile_definitions(test_core PRIVATE SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(test_core PRIVATE reostation_core Qt6::Test PkgConfig::AV)
add_test(NAME core COMMAND test_core)

add_executable(test_ui tests/test_ui.cpp src/ui/Layouts.cpp src/ui/PinLock.cpp src/ui/PinLock.h src/ui/LayoutEditor.cpp src/ui/LayoutEditor.h src/ui/Timeline.cpp src/ui/Timeline.h src/ui/SaveDialog.cpp src/ui/SaveDialog.h
  src/ui/CutLanes.cpp src/ui/CutLanes.h src/ui/Theme.cpp src/ui/Theme.h src/ui/EventList.cpp src/ui/EventList.h src/ui/EventStore.cpp src/ui/EventStore.h src/ui/EventWork.cpp src/ui/EventWork.h src/ui/AlertList.cpp src/ui/AlertList.h src/ui/RecentAlerts.cpp src/ui/RecentAlerts.h src/ui/Sidebar.cpp src/ui/Sidebar.h src/ui/CameraPick.cpp src/ui/CameraPick.h src/ui/AlertSettings.cpp src/ui/AlertSettings.h src/ui/GroupingSettings.cpp src/ui/GroupingSettings.h src/ui/OnlyOne.cpp src/ui/OnlyOne.h src/ui/ZoneEditor.cpp src/ui/ZoneEditor.h src/ui/WeekEditor.cpp src/ui/WeekEditor.h ${OWN_TEST_UI} src/ui/Autostart.h src/ui/Help.cpp src/ui/Help.h src/ui/Groups.cpp src/ui/Groups.h src/ui/Settings.cpp src/ui/Settings.h src/ui/SettingsPage.cpp src/ui/SettingsPage.h src/ui/CopySettings.cpp src/ui/CopySettings.h src/ui/PastPictures.cpp src/ui/PastPictures.h src/ui/TimelinePreview.cpp src/ui/TimelinePreview.h src/ui/Filmstrip.cpp src/ui/Filmstrip.h src/ui/CarePanel.cpp src/ui/CarePanel.h src/ui/DayCalendar.cpp src/ui/DayCalendar.h
  src/ui/LongJob.cpp src/ui/LongJob.h src/ui/DoorWatch.cpp src/ui/DoorWatch.h src/ui/RecorderPage.cpp src/ui/RecorderPage.h src/ui/Talker.cpp src/ui/Talker.h src/ui/RecordingFeed.cpp src/ui/RecordingFeed.h)
target_compile_definitions(test_ui PRIVATE SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_include_directories(test_ui PRIVATE src/ui)
target_link_libraries(test_ui PRIVATE reostation_core Qt6::Widgets Qt6::Test ${OWN_UI_LIBS})
add_test(NAME ui COMMAND test_ui)
set_tests_properties(ui PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
