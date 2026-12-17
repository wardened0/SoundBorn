@echo off
setlocal
cd /d "%~dp0"
if not defined QTDIR set "QTDIR=%CD%\work\Qt\6.8.3\msvc2022_64"
if not defined VSINSTALLDIR (
  for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%i\VC\Auxiliary\Build\vcvars64.bat"
)
set "PATH=%QTDIR%\bin;%PATH%"
if not defined SB_BUILD set "SB_BUILD=work\build-220"
if not defined SB_TESTS set "SB_TESTS=OFF"
if /i "%1"=="test" (
  set "SB_TESTS=ON"
  set "SB_BUILD=work\test-220"
)
cmake -S . -B "%SB_BUILD%" -G Ninja -DSOUNDBORN_TESTS=%SB_TESTS% -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="%QTDIR%" || exit /b 1
cmake --build "%SB_BUILD%" --target SoundBorn -j 6 || exit /b 1
if /i "%1"=="test" exit /b 0
if /i "%1"=="compile" exit /b 0
if not exist release\SoundBorn mkdir release\SoundBorn
copy /y %SB_BUILD%\SoundBorn.exe release\SoundBorn\ >nul || exit /b 1
copy /y %SB_BUILD%\tag.dll release\SoundBorn\ >nul || exit /b 1
windeployqt --release --no-translations --qmldir qml --no-compiler-runtime release\SoundBorn\SoundBorn.exe || exit /b 1
copy /y "%QTDIR%\plugins\platforms\qoffscreen.dll" release\SoundBorn\platforms\ >nul || exit /b 1
for /d %%d in ("%VSINSTALLDIR%VC\Redist\MSVC\14.*") do for /d %%r in ("%%d\x64\Microsoft.VC*.CRT") do copy /y "%%r\*.dll" release\SoundBorn\ >nul
if not exist release\SoundBorn\msvcp140.dll exit /b 1
exit /b 0
