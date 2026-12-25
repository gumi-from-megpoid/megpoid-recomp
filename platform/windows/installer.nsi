; tools/installer.sh puts the program's files in "files" beside this. It installs for one user and needs no administrator.
Unicode true
!define NAME "Megpoid the Music#"
!define KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\MegpoidTheMusicSharp"
!include MUI2.nsh
!include LogicLib.nsh
!include x64.nsh
Name "${NAME}"
OutFile "${OUT}"
RequestExecutionLevel user
InstallDir "$LOCALAPPDATA\Programs\${NAME}"
InstallDirRegKey HKCU "${KEY}" "InstallLocation"
SetCompressor /SOLID lzma
SetCompressorDictSize 64
ManifestDPIAware true
!define MUI_ICON megpoid.ico
!define MUI_UNICON megpoid.ico
!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TEXT "$(WELCOME)"
!define MUI_FINISHPAGE_RUN "$INSTDIR\${NAME}.exe"
!define MUI_FINISHPAGE_TEXT "$(FINISH)"
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE English
!insertmacro MUI_LANGUAGE Japanese
LangString WELCOME ${LANG_ENGLISH} "The game itself is not in this installer. You need your own copy of ${NAME} for the PSP, as a disc image (.iso).$\r$\n$\r$\nThe program asks for it when it first starts, and makes the game of it on this computer."
LangString WELCOME ${LANG_JAPANESE} "このインストーラーにゲーム本体は含まれていません。お持ちのPSP版「${NAME}」のディスクイメージ（.iso）が必要です。$\r$\n$\r$\n初回起動時にディスクイメージを選ぶと、このパソコンの中でゲームを作成します。"
LangString FINISH ${LANG_ENGLISH} "Next, start the program and choose your disc image."
LangString FINISH ${LANG_JAPANESE} "続いてプログラムを起動し、ディスクイメージを選んでください。"
LangString WRONG ${LANG_ENGLISH} "This installer is for another kind of Windows. Please take the one for yours."
LangString WRONG ${LANG_JAPANESE} "このインストーラーはお使いのWindowsに対応していません。別のインストーラーをお使いください。"
LangString RUNS ${LANG_ENGLISH} "Please close ${NAME} first."
LangString RUNS ${LANG_JAPANESE} "先に「${NAME}」を終了してください。"
LangString DATA ${LANG_ENGLISH} "Delete the game's files made of your disc image, too?$\r$\nYour saves and settings stay in any case."
LangString DATA ${LANG_JAPANESE} "ディスクイメージから作成したゲームのファイルも削除しますか？$\r$\nセーブデータと設定は残ります。"

Function .onInit
!if ${ARCH} == x64
    ${IfNot} ${RunningX64}
!else if ${ARCH} == arm64
    ${IfNot} ${IsNativeARM64}
!else
    ${If} 0 = 1
!endif
        MessageBox MB_ICONSTOP "$(WRONG)" /SD IDOK
        Abort
    ${EndIf}
FunctionEnd


!macro FILES un
Function ${un}remove
    RMDir /r "$INSTDIR\kit"
    RMDir /r "$INSTDIR\fonts"
    RMDir /r "$INSTDIR\licenses"
    ClearErrors
    Delete "$INSTDIR\${NAME}.exe"
    ${If} ${Errors}
        MessageBox MB_ICONSTOP "$(RUNS)" /SD IDOK
        Abort
    ${EndIf}
FunctionEnd
!macroend
!insertmacro FILES ""
!insertmacro FILES "un."

Section
    Call remove
    SetOutPath "$INSTDIR"
    File /r "files/*"
    WriteUninstaller "$INSTDIR\uninstall.exe"
    CreateShortCut "$SMPROGRAMS\${NAME}.lnk" "$INSTDIR\${NAME}.exe"
    WriteRegStr HKCU "${KEY}" "DisplayName" "${NAME}"
    WriteRegStr HKCU "${KEY}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKCU "${KEY}" "DisplayIcon" "$INSTDIR\${NAME}.exe"
    WriteRegStr HKCU "${KEY}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${KEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
    WriteRegStr HKCU "${KEY}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
    WriteRegDWORD HKCU "${KEY}" "NoModify" 1
    WriteRegDWORD HKCU "${KEY}" "NoRepair" 1
    SectionGetSize 0 $0
    WriteRegDWORD HKCU "${KEY}" "EstimatedSize" $0
SectionEnd

Section Uninstall
    Call un.remove
    Delete "$INSTDIR\uninstall.exe"
    RMDir "$INSTDIR"
    Delete "$SMPROGRAMS\${NAME}.lnk"
    DeleteRegKey HKCU "${KEY}"
    ${If} ${FileExists} "$APPDATA\${NAME}\game\prepared.elf"
        MessageBox MB_YESNO|MB_ICONQUESTION "$(DATA)" /SD IDNO IDNO +2
        RMDir /r "$APPDATA\${NAME}\game"
    ${EndIf}
SectionEnd
