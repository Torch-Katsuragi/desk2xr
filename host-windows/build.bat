@echo off
setlocal
set "VCVARS="
set "VCVARS_DIR="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
    for /f "usebackq delims=" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
        if exist "%%I\VC\Auxiliary\Build\vcvars64.bat" (
            set "VCVARS=%%I\VC\Auxiliary\Build\vcvars64.bat"
            set "VCVARS_DIR=%%I\VC\Auxiliary\Build"
        )
    )
)
if not defined VCVARS if exist "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat" (
    set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat"
    set "VCVARS_DIR=C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build"
)
if not defined VCVARS if exist "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat" (
    set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat"
    set "VCVARS_DIR=C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build"
)
if not defined VCVARS if exist "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" (
    set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
    set "VCVARS_DIR=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build"
)
if not defined VCVARS if exist "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" (
    set "VCVARS=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
    set "VCVARS_DIR=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build"
)
if not defined VCVARS if exist "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" (
    set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
    set "VCVARS_DIR=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build"
)
if not defined VCVARS if exist "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat" (
    set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
    set "VCVARS_DIR=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build"
)
if not defined VCVARS (
    echo ERROR: vcvars64.bat not found
    exit /b 1
)

if not exist "%~dp0build" mkdir "%~dp0build"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0..\scripts\Stage-PlatformTools.ps1"
if errorlevel 1 (
    echo ERROR: Failed to stage minimal adb platform-tools
    exit /b 1
)
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0..\scripts\Stage-TsBridge.ps1" -HostOnly
if errorlevel 1 (
    echo ERROR: Failed to stage desk2xr-tsbridge
    exit /b 1
)

set "CL_COMMON=/nologo /std:c++20 /EHsc /bigobj /O2 /Zi /utf-8 /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0A00 /DNTDDI_VERSION=0x0A000006 /I"%~dp0src" /I"%~dp0..\host-common""
set "CL_LIBS=d3d11.lib dxgi.lib mfplat.lib mf.lib mfreadwrite.lib mfuuid.lib strmiids.lib windowsapp.lib dwmapi.lib user32.lib gdi32.lib gdiplus.lib imm32.lib shell32.lib shlwapi.lib ws2_32.lib advapi32.lib ole32.lib oleaut32.lib winmm.lib dnsapi.lib iphlpapi.lib winhttp.lib bcrypt.lib setupapi.lib cfgmgr32.lib wtsapi32.lib userenv.lib windowscodecs.lib"
set "VCAM_LIBS=mfplat.lib mf.lib mfuuid.lib strmiids.lib windowsapp.lib ole32.lib advapi32.lib"
set "VR_LIBS=d3d11.lib dxgi.lib advapi32.lib"
set "LINK_COMMON=/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup /PDBALTPATH:%%_PDB%%"

set "ARM64_ERR=0"
pushd "%~dp0build"
setlocal
call "%VCVARS%" >nul
if errorlevel 1 (
    endlocal
    popd
    exit /b 1
)
rc /nologo /fo"desk2xr_host.res" "%~dp0res\desk2xr_host.rc"
if errorlevel 1 (
    endlocal
    popd
    exit /b 1
)
cl %CL_COMMON% "%~dp0src\main.cpp" "desk2xr_host.res" /Fe:"desk2xr-host.exe" %CL_LIBS% /link %LINK_COMMON%
if errorlevel 1 (
    endlocal & set "ERR=1"
    popd
    exit /b 1
)
cl /nologo /std:c++20 /EHsc /O2 /Zi /utf-8 /LD /DWIN32_LEAN_AND_MEAN /I"%~dp0src" "%~dp0src\vcam_source_dll.cpp" /Fe:"desk2xr-vcam.dll" %VCAM_LIBS% /link /DEF:"%~dp0src\vcam_source.def" /PDBALTPATH:%%_PDB%%
set "X64_ERR=%errorlevel%"
if "%X64_ERR%"=="0" (
    cl /nologo /std:c++20 /EHsc /O2 /Zi /utf-8 /LD /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0A00 /DNTDDI_VERSION=0x0A000006 /I"%~dp0src" /I"%~dp0third_party\openvr" "%~dp0src\vr_driver_dll.cpp" /Fe:"driver_desk2xr.dll" %VR_LIBS% /link /DEF:"%~dp0src\vr_driver.def" /PDBALTPATH:%%_PDB%%
    set "X64_ERR=%errorlevel%"
)
if "%X64_ERR%"=="0" (
    if not exist "vrdriver\desk2xr\bin\win64" mkdir "vrdriver\desk2xr\bin\win64"
    if not exist "vrdriver\desk2xr\resources\settings" mkdir "vrdriver\desk2xr\resources\settings"
    if not exist "vrdriver\desk2xr\resources\rendermodels\desk2xr_hand" mkdir "vrdriver\desk2xr\resources\rendermodels\desk2xr_hand"
    copy /y "driver_desk2xr.dll" "vrdriver\desk2xr\bin\win64\driver_desk2xr.dll" >nul
    copy /y "%~dp0vrdriver\driver.vrdrivermanifest" "vrdriver\desk2xr\driver.vrdrivermanifest" >nul
    copy /y "%~dp0vrdriver\resources\settings\default.vrsettings" "vrdriver\desk2xr\resources\settings\default.vrsettings" >nul
    copy /y "%~dp0vrdriver\resources\rendermodels\desk2xr_hand\desk2xr_hand.obj" "vrdriver\desk2xr\resources\rendermodels\desk2xr_hand\desk2xr_hand.obj" >nul
    copy /y "%~dp0vrdriver\resources\rendermodels\desk2xr_hand\desk2xr_hand.json" "vrdriver\desk2xr\resources\rendermodels\desk2xr_hand\desk2xr_hand.json" >nul
    set "X64_ERR=%errorlevel%"
)
endlocal & set "ERR=%X64_ERR%"
if not "%ERR%"=="0" (
    popd
    exit /b %ERR%
)

if exist "%VCVARS_DIR%\vcvarsamd64_arm64.bat" (
    setlocal EnableDelayedExpansion
    call "%VCVARS_DIR%\vcvarsamd64_arm64.bat" >nul 2>&1
    if not errorlevel 1 (
        where /q cl.exe
        if not errorlevel 1 (
            if exist "desk2xr-host-arm64.exe" del /q "desk2xr-host-arm64.exe"
            rc /nologo /fo"desk2xr_host_arm64.res" "%~dp0res\desk2xr_host.rc"
            if not errorlevel 1 (
                cl %CL_COMMON% "%~dp0src\main.cpp" "desk2xr_host_arm64.res" /Fe:"desk2xr-host-arm64.exe" %CL_LIBS% /link %LINK_COMMON%
                set "ARM64_ERR=!errorlevel!"
                if "!ARM64_ERR!"=="0" (
                    cl /nologo /std:c++20 /EHsc /O2 /Zi /utf-8 /LD /DWIN32_LEAN_AND_MEAN /I"%~dp0src" "%~dp0src\vcam_source_dll.cpp" /Fe:"desk2xr-vcam-arm64.dll" %VCAM_LIBS% /link /DEF:"%~dp0src\vcam_source.def" /PDBALTPATH:%%_PDB%%
                    set "ARM64_ERR=!errorlevel!"
                )
                if "!ARM64_ERR!"=="0" (
                    powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0..\scripts\Stage-TsBridge.ps1" -HostOnly -IncludeArm64
                    set "ARM64_ERR=!errorlevel!"
                )
            ) else (
                set "ARM64_ERR=1"
            )
        ) else (
            echo INFO: ARM64 compiler not installed locally; built x64 desk2xr-host.exe
            set "ARM64_ERR=0"
        )
    ) else (
        echo INFO: ARM64 compiler environment unavailable; built x64 desk2xr-host.exe
        set "ARM64_ERR=0"
    )
    for %%E in ("!ARM64_ERR!") do (
        endlocal
        set "ERR=%%~E"
    )
) else (
    echo INFO: ARM64 compiler not installed locally; built x64 desk2xr-host.exe
)
popd
exit /b %ERR%
