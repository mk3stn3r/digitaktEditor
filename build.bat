@echo off
rem  Builds the editor on Windows. Needs Git and Visual Studio 2022 or newer (the
rem  free Build Tools are enough) with "Desktop development with C++", which
rem  brings CMake along.
setlocal EnableExtensions
cd /d "%~dp0"

set "what=" & set "clean=" & set "install=" & set "tests=OFF"
:next
if "%~1"=="" goto checked
if /i "%~1"=="window"    set "what=%what% window" & shift & goto next
if /i "%~1"=="tui"       set "what=%what% tui"    & shift & goto next
if /i "%~1"=="web"       set "what=%what% web"    & shift & goto next
if /i "%~1"=="vsti"      set "what=%what% vsti"   & shift & goto next
if /i "%~1"=="bench"     set "what=%what% bench"  & shift & goto next
if /i "%~1"=="all"       set "what=%what% all"    & shift & goto next
if /i "%~1"=="digiemu-vst"        set "what=%what% digiemu-vst"        & shift & goto next
if /i "%~1"=="digiemu-standalone" set "what=%what% digiemu-standalone" & shift & goto next
if /i "%~1"=="--clean"   set "clean=1"            & shift & goto next
if /i "%~1"=="--install" set "install=1"          & shift & goto next
if /i "%~1"=="--tests"   set "tests=ON"           & shift & goto next
echo Unknown: %~1
echo.
goto usage
:checked
if not defined what goto usage

where git >nul 2>nul
if errorlevel 1 (
    echo Git is missing. Get it from https://git-scm.com/download/win
    exit /b 1
)

rem  CMake from the PATH, or the one inside Visual Studio.
set "CMAKE=cmake"
set "CTEST=ctest"
where cmake >nul 2>nul
if not errorlevel 1 goto havecmake
set "VS="
set "WHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%WHERE%" for /f "usebackq delims=" %%i in (`"%WHERE%" -latest -products * -property installationPath`) do set "VS=%%i"
set "BIN=%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin"
if not exist "%BIN%\cmake.exe" (
    echo CMake is missing. In the Visual Studio Installer, choose "Desktop development
    echo with C++", or get it from https://cmake.org/download
    exit /b 1
)
set "CMAKE=%BIN%\cmake.exe"
set "CTEST=%BIN%\ctest.exe"
:havecmake

rem  Downloaded once, and shared by all build folders. CMakeLists.txt and
rem  build.sh name the same versions.
if not defined JUCE_PATH     set "JUCE_PATH=%CD%\.deps\JUCE-8.0.14"
if not defined LINK_PATH     set "LINK_PATH=%CD%\.deps\link"
if not defined PDCURSES_PATH set "PDCURSES_PATH=%CD%\.deps\PDCurses"
set "CLONE=git -c advice.detachedHead=false clone -q --depth 1 --branch"
if exist "%JUCE_PATH%\modules\juce_core\juce_core.h" goto havejuce
echo == Downloading JUCE, once, about 200 MB
%CLONE% 8.0.14 https://github.com/juce-framework/JUCE.git "%JUCE_PATH%"
if errorlevel 1 exit /b 1
:havejuce
if exist "%LINK_PATH%\modules\asio-standalone\asio\include\asio.hpp" goto havelink
echo == Downloading Ableton Link, once
%CLONE% Link-3.1.2 https://github.com/Ableton/link.git "%LINK_PATH%"
if errorlevel 1 exit /b 1
git -C "%LINK_PATH%" submodule -q update --init --depth 1 modules/asio-standalone
if errorlevel 1 exit /b 1
:havelink
if exist "%PDCURSES_PATH%\curses.h" goto havecurses
echo == Downloading PDCurses, once
%CLONE% 3.9 https://github.com/wmcbrine/PDCurses.git "%PDCURSES_PATH%"
if errorlevel 1 exit /b 1
:havecurses

if not exist dist mkdir dist
for %%v in (%what%) do (
    call :build %%v
    if errorlevel 1 exit /b 1
)
exit /b 0

:build
set "window=OFF" & set "tui=OFF" & set "web=OFF" & set "vsti=OFF" & set "emuvst=OFF" & set "emuapp=OFF" & set "only="
if "%1"=="window" set "window=ON"
if "%1"=="tui"    set "tui=ON"
if "%1"=="web"    set "web=ON"
if "%1"=="vsti"   set "vsti=ON"
if "%1"=="digiemu-vst"        set "emuvst=ON"
if "%1"=="digiemu-standalone" set "emuapp=ON"
if "%1"=="bench"  set "web=ON" & set "only=--target dtk-bench"
if "%1"=="all"    set "window=ON" & set "tui=ON" & set "web=ON" & set "vsti=ON"
set "dir=build-%1"
echo == %1
if defined clean if exist "%dir%" rmdir /s /q "%dir%"
"%CMAKE%" -S . -B "%dir%" "-DJUCE_PATH=%JUCE_PATH%" "-DLINK_PATH=%LINK_PATH%" "-DPDCURSES_PATH=%PDCURSES_PATH%" -DDTK_BUILD_X11=%window% -DDTK_BUILD_TUI=%tui% -DDTK_BUILD_WEB=%web% -DDTK_BUILD_VSTI=%vsti% -DDTK_BUILD_DIGIEMU_VST=%emuvst% -DDTK_BUILD_DIGIEMU_APP=%emuapp% -DDTK_BUILD_TESTS=%tests%
if errorlevel 1 exit /b 1
"%CMAKE%" --build "%dir%" --config Release --parallel %only%
if errorlevel 1 exit /b 1
if "%1"=="bench" goto built
if "%tests%"=="OFF" goto built
"%CTEST%" --test-dir "%dir%" -C Release --output-on-failure
if errorlevel 1 exit /b 1

:built
echo == %1 is ready
set "programs=%LOCALAPPDATA%\Programs\Digitakt Pattern Editor"
if "%1"=="bench" goto takebench
if "%window%"=="ON" call :take "%dir%\DigitaktPatternEditor_artefacts\Release\Digitakt Pattern Editor.exe"
if "%tui%"=="ON"    call :take "%dir%\Release\digitakt-tui.exe"
if "%web%"=="ON"    call :take "%dir%\Release\digitakt-web.exe"
if "%vsti%"=="ON"   call :takeplugin "%dir%\DigitaktPlugin_artefacts\Release\VST3\Digitakt Pattern Editor.vst3"
if "%emuvst%"=="ON" call :takeplugin "%dir%\Digiemu_artefacts\Release\VST3\digiemu.vst3"
if "%emuapp%"=="ON" call :take "%dir%\Digiemu_artefacts\Release\Standalone\digiemu.exe"
exit /b 0
:takebench
call :take "%dir%\Release\dtk-bench.exe"
exit /b 0

:take
copy /y "%~1" dist >nul
if errorlevel 1 exit /b 1
echo    dist\%~nx1
if not defined install exit /b 0
if not exist "%programs%" mkdir "%programs%"
copy /y "%~1" "%programs%" >nul
if not errorlevel 1 echo    %programs%\%~nx1
exit /b 0

:takeplugin
xcopy /e /i /y /q "%~1" "dist\%~nx1" >nul
if errorlevel 1 exit /b 1
echo    dist\%~nx1
if not defined install exit /b 0
rem  Everyone's plugin folder needs an administrator; most DAWs also look here.
set "plugins=%LOCALAPPDATA%\Programs\Common\VST3"
xcopy /e /i /y /q "%~1" "%plugins%\%~nx1" >nul
if not errorlevel 1 echo    %plugins%\%~nx1
exit /b 0

:usage
echo   build window       the window          : dist\Digitakt Pattern Editor.exe
echo   build tui          for the terminal    : dist\digitakt-tui.exe
echo   build web          for the browser     : dist\digitakt-web.exe
echo   build vsti         VST3 instrument     : dist\Digitakt Pattern Editor.vst3
echo   build all          all four
echo   build digiemu-standalone  only the emulated Digitakt : dist\digiemu.exe
echo   build digiemu-vst         the same as a VST3        : dist\digiemu.vst3
echo   build bench        measures this machine : dist\dtk-bench.exe
echo.
echo   --clean      start over instead of building only what changed
echo   --install    also copy them into your own programs and VST3 folders
echo   --tests      also build and run the tests
exit /b 2
