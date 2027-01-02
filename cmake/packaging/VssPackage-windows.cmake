# SPDX-License-Identifier: GPL-3.0-or-later
#
# CPack settings for the Windows installer: one NSIS program, "Virtual Serial
# Studio". VssPackage.cmake includes this file for a Windows build and ends with
# include(CPack). The installer holds the `runtime` install component (the
# programs, the Qt libraries beside the GUI and the licence texts) and, when the
# release workflow has put it there, the virtual COM port driver and its helper
# service in bin\driver.
#
#   cpack --config build/<preset>/CPackConfig.cmake -G NSIS
#
# makensis must be on PATH or in its usual place (CMake looks in the registry
# and in Program Files). The release workflow installs the version pinned in
# .github/toolchain-versions.json.
#
# What the installer does:
#
#   - installs for all users, into %ProgramFiles%\Virtual Serial Studio, and so
#     asks for administrator rights once, when the installer starts
#   - puts "Virtual Serial Studio" (vss_gui.exe) in the Start menu, with an
#     uninstall shortcut
#   - registers an uninstaller and an Apps & features entry
#   - removes an earlier version first, so an upgrade replaces the files and
#     leaves nothing behind. The new installer starts the old uninstaller with
#     /VSSUPGRADE=1 (nsis-template.cmake); only that switch makes an uninstall keep
#     the driver, the helper service and the PATH entry for the new installer to
#     set up again. Any other uninstall removes them. If the person cancels the
#     upgrade, the installer takes them away itself (driver.nsh)
#   - offers, on a page with the box not ticked, to add the folder of vss_cli.exe to
#     the system PATH (bin\edit-path.ps1, which has no limit on the length of the
#     PATH). A silent install (/S) adds nothing unless /ADDTOPATH=1 is given
#   - offers, on a page with the boxes ticked, the plugins that come with Studio
#     (plugins.nsh). /BOARDS=0 leaves the Boards plugin out. The next version
#     remembers the selection
#   - offers, on a page with the box ticked, to set up the user-mode virtual COM
#     port driver and the helper service from bin\driver (driver.nsh). /DRIVER=0
#     skips it in a silent install. If Windows does not trust the signature on the
#     driver files the driver is skipped and the installer says why; it adds no
#     certificate and does not touch test signing. The uninstaller removes them
#   - closes vss_gui.exe and vss_cli.exe when they run from the install folder,
#     before an upgrade replaces them and before an uninstall deletes them
#     (bin\stop-studio.ps1). A real uninstall also removes each user's start at
#     sign-in entry and notes in each running setup that the ports were stopped
#
# The user-mode driver is the one that ships. The kernel-mode driver needs a
# Microsoft signature to load without test signing, and nothing signs it yet; the
# user-mode driver needs a catalog signed by a publisher the machine trusts and
# no kernel signature. Studio's own "Set up Virtual Serial Studio" is built for it.
#
# There is no per-user mode. CPack's NSIS template has no choice between the two,
# the Start menu entry and the PATH would differ between them, and the driver is
# per machine. The zip is the way to run Studio without administrator rights.
#
# The release workflow signs the programs first and then packages that signed tree
# (stage, with the driver package in bin\driver) instead of installing from the
# build tree. Both variables are needed: CPACK_INSTALLED_DIRECTORIES names the
# tree, and an empty CPACK_INSTALL_CMAKE_PROJECTS stops CPack running the install
# rules on top of it, which would put unsigned copies of the programs back.
#
#   cpack ... -D "CPACK_INSTALLED_DIRECTORIES=<absolute path of stage>;/"
#             -D "CPACK_INSTALL_CMAKE_PROJECTS="
#
# When it signs, it runs that twice, because the uninstaller is made by the first run and
# has to be signed before the second one packs it (windows/nsis-signing.cmake).

if(NOT WIN32)
  return()
endif()

set(CPACK_GENERATOR NSIS)

set(CPACK_PACKAGE_NAME "Virtual Serial Studio")
set(CPACK_PACKAGE_CONTACT "Virtual Serial Studio contributors")

if(CMAKE_SYSTEM_PROCESSOR MATCHES "ARM64|aarch64")
  set(_vss_package_arch arm64)
else()
  set(_vss_package_arch x86_64)
endif()
set(CPACK_PACKAGE_FILE_NAME
  "virtual-serial-studio-${PROJECT_VERSION}-windows-${_vss_package_arch}")
unset(_vss_package_arch)

# No version in the folder or in the registry key: an upgrade has to find the
# earlier version's uninstaller and install into the same place.
set(CPACK_PACKAGE_INSTALL_DIRECTORY "Virtual Serial Studio")
set(CPACK_PACKAGE_INSTALL_REGISTRY_KEY "VirtualSerialStudio")

# The licence page shows the GPL text.
set(CPACK_RESOURCE_FILE_LICENSE "${PROJECT_SOURCE_DIR}/LICENSE")

# The Start menu entry. CPack looks for bin/vss_gui.exe.
set(CPACK_PACKAGE_EXECUTABLES "vss_gui" "Virtual Serial Studio")

set(CPACK_NSIS_PACKAGE_NAME "Virtual Serial Studio")
set(CPACK_NSIS_DISPLAY_NAME "Virtual Serial Studio")
set(CPACK_NSIS_INSTALL_ROOT "$PROGRAMFILES64")
set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
# CPack's template starts that uninstaller with /S _?=<folder>, which is also how an
# unattended uninstall is started, so the uninstaller cannot tell the two apart. The
# template CPack uses is a copy with one line changed (see nsis-template.cmake).
include("${CMAKE_CURRENT_LIST_DIR}/windows/nsis-template.cmake")
vss_write_nsis_template("${CMAKE_CURRENT_BINARY_DIR}/nsis-template")
set(CPACK_MODULE_PATH "${VSS_NSIS_TEMPLATE_DIR}")
# Read when cpack runs: the release passes -D options that put a signed uninstaller and
# signed copies of the NSIS helper DLLs in the installer.
set(CPACK_PROJECT_CONFIG_FILE "${CMAKE_CURRENT_LIST_DIR}/windows/nsis-signing.cmake")
# CPack's own PATH code is off: it keeps the PATH in an NSIS string of at most 1024
# characters, shows "PATH too long installer unable to modify PATH!" for a longer one
# and can cut a long PATH short when it takes the folder out. driver.nsh has its own
# page and bin\edit-path.ps1, which edits the registry value whatever its length.
set(CPACK_NSIS_MODIFY_PATH OFF)
set(CPACK_NSIS_INSTALLED_ICON_NAME "bin\\\\vss_gui.exe")
set(CPACK_NSIS_URL_INFO_ABOUT "${PROJECT_HOMEPAGE_URL}")
set(CPACK_NSIS_HELP_LINK "${PROJECT_HOMEPAGE_URL}")
set(CPACK_NSIS_CONTACT "${CPACK_PACKAGE_CONTACT}")

# The icon of the installer and the uninstaller, from the application icon. The
# path is one line here so that it can be repointed; without the file the
# installer has the default NSIS icon.
set(VSS_WINDOWS_ICON "${PROJECT_SOURCE_DIR}/apps/vss_gui/assets/icon/vss_gui.ico"
  CACHE FILEPATH "The .ico for the Windows installer and uninstaller")
if(EXISTS "${VSS_WINDOWS_ICON}")
  set(CPACK_NSIS_MUI_ICON "${VSS_WINDOWS_ICON}")
  set(CPACK_NSIS_MUI_UNIICON "${VSS_WINDOWS_ICON}")
endif()

# The driver and the helper service: a page to choose them, the set-up after the
# files are copied, and their removal before the uninstaller deletes the files.
# Before any file is copied or deleted, a Studio that runs from the folder is closed.
# CPack copies these values into CPackConfig.cmake without escaping them, so they
# use NSIS's single quotes and doubled backslashes. !include wants a Windows path.
file(TO_NATIVE_PATH "${CMAKE_CURRENT_LIST_DIR}/windows/driver.nsh" _vss_driver_nsh)
string(REPLACE "\\" "\\\\" _vss_driver_nsh "${_vss_driver_nsh}")
# The version of the driver package in this installer, for the page that says what is installed:
# the DriverVer line of the user-mode driver's .inf ("11/18/2026,1.5.1.0"), and the script that reads
# the driver store (setup-driver.ps1, which the page runs with -Query). Empty when they are not found.
set(_vss_bundled_driver_ver "")
set(_vss_driver_inf "${PROJECT_SOURCE_DIR}/drivers/windows/vsscom_um/vsscom_um.inf")
if(EXISTS "${_vss_driver_inf}")
  file(STRINGS "${_vss_driver_inf}" _vss_driver_ver_line REGEX "^[ \t]*DriverVer[ \t]*=")
  if(_vss_driver_ver_line MATCHES "=[ \t]*([0-9/]+,[0-9.]+)")
    set(_vss_bundled_driver_ver "${CMAKE_MATCH_1}")
  endif()
endif()
set(_vss_query_script "")
if(EXISTS "${PROJECT_SOURCE_DIR}/drivers/windows/setup-driver.ps1")
  file(TO_NATIVE_PATH "${PROJECT_SOURCE_DIR}/drivers/windows/setup-driver.ps1" _vss_query_script)
  string(REPLACE "\\" "\\\\" _vss_query_script "${_vss_query_script}")
endif()
set(CPACK_NSIS_DEFINES
  "!define VSS_REGISTRY_KEY '${CPACK_PACKAGE_INSTALL_REGISTRY_KEY}'
!define MUI_CUSTOMFUNCTION_ABORT VssOnUserAbort
!define VSS_BUNDLED_DRIVER_VER '${_vss_bundled_driver_ver}'
!define VSS_DRIVER_QUERY_SCRIPT '${_vss_query_script}'
!include '${_vss_driver_nsh}'")
unset(_vss_driver_nsh)
unset(_vss_bundled_driver_ver)
unset(_vss_driver_inf)
unset(_vss_driver_ver_line)
unset(_vss_query_script)
# The page for the plugins is there only when the package contains plugins.
set(_vss_plugins_page "")
if(VSS_STUDIO_PLUGINS_DIR)
  file(TO_NATIVE_PATH "${CMAKE_CURRENT_LIST_DIR}/windows/plugins.nsh" _vss_plugins_nsh)
  string(REPLACE "\\" "\\\\" _vss_plugins_nsh "${_vss_plugins_nsh}")
  string(APPEND CPACK_NSIS_DEFINES "
!include '${_vss_plugins_nsh}'")
  unset(_vss_plugins_nsh)
  set(_vss_plugins_page "Page custom VssPluginsPageCreate VssPluginsPageLeave
  ")
  set(_vss_plugins_install "  Call VssInstallPlugins\n")
  set(_vss_plugins_uninstall "\n  Call un.VssForgetPlugins")
endif()
set(CPACK_NSIS_PAGE_COMPONENTS
  "${_vss_plugins_page}Page custom VssDriverPageCreate VssDriverPageLeave
  Page custom VssPathPageCreate VssPathPageLeave")
set(CPACK_NSIS_EXTRA_PREINSTALL_COMMANDS
  "  Call VssStopStudio")
set(CPACK_NSIS_EXTRA_INSTALL_COMMANDS
  "${_vss_plugins_install}  Call VssInstallStopStudio
  Call VssInstallDriver
  Call VssInstallPath
  Call VssUpgradeDone")
set(CPACK_NSIS_EXTRA_UNINSTALL_COMMANDS
  "  Call un.VssReadUpgrade
  Call un.VssStopStudio
  Call un.VssStashUndo
  Call un.VssForgetUsers
  Call un.VssRemovePath
  Call un.VssRemoveDriver
  Delete '$INSTDIR\\\\driver-setup.log'${_vss_plugins_uninstall}")
unset(_vss_plugins_page)
unset(_vss_plugins_install)
unset(_vss_plugins_uninstall)
