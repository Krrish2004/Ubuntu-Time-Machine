cmake_minimum_required(VERSION 3.16)
project(ubuntu-time-machine VERSION 2.1.0 LANGUAGES CXX)

set(CMAKE_INSTALL_PREFIX /usr CACHE PATH "Installation prefix")
include(CTest)
add_subdirectory(src/core)

# The folder with the assembled Electron app, see build-package.sh. Without it, only
# the command line and the background service are installed.
set(UTM_GUI_DIR "" CACHE PATH "Assembled graphical app to include")

set(integration ${CMAKE_CURRENT_SOURCE_DIR}/src/system_integration)
install(PROGRAMS ${integration}/ubuntu-time-machine DESTINATION bin)
install(PROGRAMS ${integration}/ubuntu-time-machine DESTINATION share/ubuntu-time-machine RENAME launcher)
install(FILES ${integration}/ubuntu-time-machine.service DESTINATION lib/systemd/user)
install(FILES README.md DESTINATION share/doc/ubuntu-time-machine)
install(FILES LICENSE DESTINATION share/doc/ubuntu-time-machine RENAME copyright)
foreach(size 64 128 256 512)
  install(FILES src/gui/assets/icons/utm-${size}x${size}.png
          DESTINATION share/icons/hicolor/${size}x${size}/apps RENAME ubuntu-time-machine.png)
endforeach()
if(UTM_GUI_DIR)
  install(FILES ${integration}/ubuntu-time-machine.desktop DESTINATION share/applications)
  install(DIRECTORY ${UTM_GUI_DIR}/ DESTINATION /opt/ubuntu-time-machine USE_SOURCE_PERMISSIONS)
endif()

set(CPACK_GENERATOR DEB)
set(CPACK_PACKAGE_CONTACT "Ubuntu Time Machine Team <support@ubuntutimemachine.org>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Automatic, versioned backups with an easy way back")
set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
set(CPACK_STRIP_FILES ON)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SECTION utils)
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS_PRIVATE_DIRS ${UTM_GUI_DIR})
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "libnotify-bin")
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION ON)
set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA ${integration}/postinst ${integration}/prerm)
include(CPack)
