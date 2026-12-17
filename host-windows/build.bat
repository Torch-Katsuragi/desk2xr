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
cl /nologo /std:c++20 /EHsc /bigobj /O2 /Zi /utf-8 /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0A00 /DNTDDI_VERSION=0x0A000006 /I"%~dp0src" "%~dp0src\main.cpp" "desk2xr_host.res" /Fe:"desk2xr-host.exe" ^
    d3d11.lib dxgi.lib mfplat.lib mf.lib mfuuid.lib strmiids.lib windowsapp.lib dwmapi.lib user32.lib gdi32.lib gdiplus.lib imm32.lib shell32.lib ws2_32.lib advapi32.lib ole32.lib oleaut32.lib winmm.lib dnsapi.lib iphlpapi.lib winhttp.lib bcrypt.lib setupapi.lib ^
    /link /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup /PDBALTPATH:%%_PDB%%
set "X64_ERR=%errorlevel%"
endlocal & set "ERR=%X64_ERR%"
if not "%ERR%"=="0" (
    popd
    exit /b %ERR%
)

if exist "%VCVARS_DIR%\vcvarsamd64_arm64.bat" (
    setlocal
    call "%VCVARS_DIR%\vcvarsamd64_arm64.bat" >nul 2>&1
    if not errorlevel 1 (
        where /q cl.exe
        if not errorlevel 1 (
            rc /nologo /fo"desk2xr_host_arm64.res" "%~dp0res\desk2xr_host.rc"
            if not errorlevel 1 (
                cl /nologo /std:c++20 /EHsc /bigobj /O2 /Zi /utf-8 /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0A00 /DNTDDI_VERSION=0x0A000006 /I"%~dp0src" "%~dp0src\main.cpp" "desk2xr_host_arm64.res" /Fe:"desk2xr-host-arm64.exe" ^
                    d3d11.lib dxgi.lib mfplat.lib mf.lib mfuuid.lib strmiids.lib windowsapp.lib dwmapi.lib user32.lib gdi32.lib gdiplus.lib imm32.lib shell32.lib ws2_32.lib advapi32.lib ole32.lib oleaut32.lib winmm.lib dnsapi.lib iphlpapi.lib winhttp.lib bcrypt.lib setupapi.lib ^
                    /link /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup /PDBALTPATH:%%_PDB%%
                set "ARM64_ERR=%errorlevel%"
            ) else (
                set "ARM64_ERR=1"
            )
        ) else (
            echo INFO: ARM64 compiler not installed locally; built x64 desk2xr-host.exe
        )
    ) else (
        echo INFO: ARM64 compiler environment unavailable; built x64 desk2xr-host.exe
    )
    endlocal & set "ERR=%ARM64_ERR%"
) else (
    echo INFO: ARM64 compiler not installed locally; built x64 desk2xr-host.exe
)
popd
exit /b %ERR%
