# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# The .deb package: packaging/deb/build.sh turns this on and runs CPack in a container.
# CPack rather than a debian/ folder: the files and the version are known here already, and nothing goes to a distribution's own archive.
file(READ /etc/os-release OS)
string(REGEX MATCH "(^|\n)ID=\"?([a-z]+)" _ "${OS}")
set(DISTRO ${CMAKE_MATCH_2})
string(REGEX MATCH "\nVERSION_ID=\"?([0-9.]+)" _ "${OS}")
set(DISTRO ${DISTRO}${CMAKE_MATCH_1})

set(CPACK_GENERATOR DEB)
set(CPACK_PACKAGE_NAME reostation)
# The release is part of it, so that moving to a newer one brings its own package.
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION}+${DISTRO})
set(CPACK_PACKAGE_CONTACT "HomeLabineer <homelabineer@users.noreply.github.com>")
set(CPACK_PACKAGE_HOMEPAGE_URL https://github.com/HomeLabineer/reostation)
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "native app for Reolink cameras and recorders")
set(CPACK_DEBIAN_PACKAGE_DESCRIPTION
"Shows Reolink cameras live and plays what the recorder has saved. It finds
events by picture, saves clips, cuts several cameras into one video, answers
the doorbell, sends alerts, and changes the settings of cameras and recorders.
.
ReoStation is not affiliated with Reolink.")
set(CPACK_DEBIAN_PACKAGE_SECTION video)
set(CPACK_DEBIAN_PACKAGE_PRIORITY optional)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
# Loaded while running, so not found by looking at the program: Wayland, the pictures of the help, a place for the password,
# and what lets the graphics chip decode video (a fresh Ubuntu has none for Intel). Without
# "| va-driver": Mesa counts as one on Ubuntu, but it has nothing for Intel.
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "qt6-wayland, qt6-image-formats-plugins, gnome-keyring | org.freedesktop.secrets | kwalletmanager, va-driver-all")
set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
set(CPACK_STRIP_FILES ON)

set(CPACK_INSTALL_DEFAULT_DIRECTORY_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
string(TIMESTAMP NOW "%a, %d %b %Y %H:%M:%S +0000" UTC)
file(WRITE ${CMAKE_BINARY_DIR}/changelog
"reostation (${CPACK_PACKAGE_VERSION}) unstable; urgency=medium

  * See https://github.com/HomeLabineer/reostation/blob/main/CHANGELOG.md

 -- ${CPACK_PACKAGE_CONTACT}  ${NOW}
")
execute_process(COMMAND gzip -9nf ${CMAKE_BINARY_DIR}/changelog)
install(FILES ${CMAKE_BINARY_DIR}/changelog.gz packaging/deb/copyright THIRD_PARTY.md DESTINATION share/doc/reostation)

# Our own apt source, so that new versions come with the system's updates. Both files are conffiles: what someone changes
# or deletes stays that way, and only a purge removes them. That is also why the key isn't in /usr/share/keyrings:
# there it would go when ReoStation is removed, and apt would complain about the source that stays.
# Without the public key there is no source, and the package is one to download by hand.
set(REOSTATION_ARCHIVE_KEY ${CMAKE_SOURCE_DIR}/packaging/updates/reostation.asc CACHE FILEPATH "Public key of the update source")
set(REOSTATION_ARCHIVE_URL https://homelabineer.github.io/reostation CACHE STRING "Where the update source is")
if(EXISTS ${REOSTATION_ARCHIVE_KEY})
  string(REGEX MATCH "\nVERSION_CODENAME=\"?([a-z]+)" _ "${OS}")
  set(SUITE ${CMAKE_MATCH_1})
  if(NOT SUITE)
    message(FATAL_ERROR "This release has no code name, which the update source needs")
  endif()
  execute_process(COMMAND dpkg --print-architecture OUTPUT_VARIABLE ARCHITECTURE OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
  configure_file(packaging/deb/reostation.sources.in reostation.sources @ONLY)
  install(FILES ${CMAKE_BINARY_DIR}/reostation.sources DESTINATION /etc/apt/sources.list.d)
  install(FILES ${REOSTATION_ARCHIVE_KEY} DESTINATION /etc/apt/keyrings RENAME reostation.asc)
  file(WRITE ${CMAKE_BINARY_DIR}/conffiles "/etc/apt/keyrings/reostation.asc\n/etc/apt/sources.list.d/reostation.sources\n")
  set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA ${CMAKE_BINARY_DIR}/conffiles)
endif()
include(CPack)
