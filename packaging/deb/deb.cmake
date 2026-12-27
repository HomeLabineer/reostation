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
include(CPack)
