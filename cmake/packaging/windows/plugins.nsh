; SPDX-License-Identifier: GPL-3.0-or-later
;
; The part of the Windows installer that lets a person select the plugins that come
; with Studio. cmake/packaging/VssPackage-windows.cmake includes this file when the
; package contains plugins, after driver.nsh, which includes the libraries used here.
;
; The installer copies all the files of the package. VssInstallPlugins then deletes the
; folder of each plugin that was not selected. Studio finds its own plugins in
; <install folder>\studio-plugins, so a plugin without a folder is not there.
;
; All plugins are selected unless the person clears a box, or a silent install has
; /BOARDS=0. The selection stays in the registry, in a key that an upgrade does not
; remove, so an upgrade does not bring back a plugin that the person left out.
;
; To add a plugin: a box and a variable, a switch, and a line in VssInstallPlugins.

!define VSS_PLUGINS_KEY "Software\Virtual Serial Studio\Installer"
!define VSS_BOARDS_FOLDER "studio-plugins\com.virtualserialstudio.boards"

Var VssBoardsWanted
Var VssBoardsCheckbox

; The command line decides first, then the selection of the earlier version.
Function VssPluginsSwitch
  Push $0
  Push $1
  ${GetParameters} $0
  ${GetOptions} $0 "/BOARDS=" $1
  ${If} $1 == ""
    ReadRegStr $1 HKLM "${VSS_PLUGINS_KEY}" "PluginBoards"
  ${EndIf}
  ${If} $1 == "0"
    StrCpy $VssBoardsWanted 0
  ${Else}
    StrCpy $VssBoardsWanted 1
  ${EndIf}
  Pop $1
  Pop $0
FunctionEnd

Function VssPluginsPageCreate
  ${If} $VssBoardsWanted == ""
    Call VssPluginsSwitch
  ${EndIf}
  !insertmacro MUI_HEADER_TEXT "Plugins" "Select the plugins to install with Studio."
  nsDialogs::Create 1018
  Pop $0
  ${If} $0 == error
    Abort
  ${EndIf}

  ${NSD_CreateCheckbox} 0 0 100% 12u "Boards"
  Pop $VssBoardsCheckbox
  ${If} $VssBoardsWanted == 1
    ${NSD_Check} $VssBoardsCheckbox
  ${EndIf}
  ${NSD_CreateLabel} 12u 14u 94% 20u "Identifies, backs up and writes ESP32 and Beken boards, and shows their logs."
  Pop $0

  ${NSD_CreateLabel} 0 50u 100% 40u "A plugin does not operate until you switch it on in Studio (Tools, Plugins). To change this selection later, run this installer again."
  Pop $0
  nsDialogs::Show
FunctionEnd

Function VssPluginsPageLeave
  ${NSD_GetState} $VssBoardsCheckbox $0
  ${If} $0 == ${BST_CHECKED}
    StrCpy $VssBoardsWanted 1
  ${Else}
    StrCpy $VssBoardsWanted 0
  ${EndIf}
FunctionEnd

; After the files are copied.
Function VssInstallPlugins
  ${If} $VssBoardsWanted == ""
    Call VssPluginsSwitch
  ${EndIf}
  ${If} $VssBoardsWanted == 1
    DetailPrint "Plugin Boards: installed."
  ${Else}
    DetailPrint "Plugin Boards: not selected, so not installed."
    RMDir /r "$INSTDIR\${VSS_BOARDS_FOLDER}"
  ${EndIf}
  WriteRegStr HKLM "${VSS_PLUGINS_KEY}" "PluginBoards" "$VssBoardsWanted"
  ; Only when no plugin is left in it.
  RMDir "$INSTDIR\studio-plugins"
FunctionEnd

; A real uninstall forgets the selection. An upgrade keeps it for the new version.
Function un.VssForgetPlugins
  ${If} $VssIsUpgrade == 1
    Return
  ${EndIf}
  DeleteRegKey HKLM "${VSS_PLUGINS_KEY}"
  DeleteRegKey /ifempty HKLM "Software\Virtual Serial Studio"
FunctionEnd
