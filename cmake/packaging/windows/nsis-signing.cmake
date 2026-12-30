# SPDX-License-Identifier: GPL-3.0-or-later
#
# Lets the release sign the parts of the Windows installer that NSIS makes itself.
#
# CPack reads this file when it runs (CPACK_PROJECT_CONFIG_FILE), so the release workflow
# chooses with -D on the cpack command line. Without a -D nothing changes.
#
#   VSS_NSIS_PLUGIN_DIR         A folder with x86-unicode and x86-ansi in it, copied from the
#                               Plugins folder of NSIS. The installer and the uninstaller take
#                               their helper DLLs (System.dll, nsDialogs.dll and others) from
#                               there, so that they can be signed copies.
#   VSS_UNINSTALLER_EXPORT      A file to write the finished uninstaller to, unsigned.
#   VSS_UNINSTALLER_SIGNED      A file to pack as the uninstaller: that export, signed.
#
# The uninstaller is a program that NSIS makes while it builds the installer. Signing it
# takes two runs of cpack over the same tree: the first exports it, the signing step signs
# it, and the second packs the signed file. makensis therefore never sees the certificate.
# tools/ci/check-installer-contents.ps1 checks the result.

if(NOT CPACK_GENERATOR STREQUAL "NSIS")
  return()
endif()

if(VSS_UNINSTALLER_EXPORT AND VSS_UNINSTALLER_SIGNED)
  message(FATAL_ERROR "Set VSS_UNINSTALLER_EXPORT or VSS_UNINSTALLER_SIGNED, not both.")
endif()

# The path as the host's tools want it: makensis and copy take backslashes on Windows.
function(_vss_host_path path result)
  if(CMAKE_HOST_WIN32)
    string(REPLACE "/" "\\" path "${path}")
  endif()
  set(${result} "${path}" PARENT_SCOPE)
endfunction()

if(CMAKE_HOST_WIN32)
  set(_vss_copy "copy /b /y")
else()
  set(_vss_copy "cp")
endif()

# First in the script: NSIS picks the DLL where a call to it is compiled, and driver.nsh, which
# CPACK_NSIS_DEFINES includes, has such calls.
if(VSS_NSIS_PLUGIN_DIR)
  foreach(_vss_target x86-unicode x86-ansi)
    if(NOT EXISTS "${VSS_NSIS_PLUGIN_DIR}/${_vss_target}/System.dll")
      message(FATAL_ERROR "VSS_NSIS_PLUGIN_DIR has no ${_vss_target}/System.dll: ${VSS_NSIS_PLUGIN_DIR}")
    endif()
    _vss_host_path("${VSS_NSIS_PLUGIN_DIR}/${_vss_target}" _vss_path)
    string(PREPEND CPACK_NSIS_DEFINES "!addplugindir /${_vss_target} '${_vss_path}'\n")
  endforeach()
endif()

# "= 0" makes a copy that fails stop the build.
if(VSS_UNINSTALLER_EXPORT)
  _vss_host_path("${VSS_UNINSTALLER_EXPORT}" _vss_path)
  string(APPEND CPACK_NSIS_DEFINES "\n!uninstfinalize '${_vss_copy} \"%1\" \"${_vss_path}\"' = 0")
endif()

if(VSS_UNINSTALLER_SIGNED)
  if(NOT EXISTS "${VSS_UNINSTALLER_SIGNED}")
    message(FATAL_ERROR "VSS_UNINSTALLER_SIGNED does not exist: ${VSS_UNINSTALLER_SIGNED}")
  endif()
  _vss_host_path("${VSS_UNINSTALLER_SIGNED}" _vss_path)
  string(APPEND CPACK_NSIS_DEFINES "\n!uninstfinalize '${_vss_copy} \"${_vss_path}\" \"%1\"' = 0")
endif()
