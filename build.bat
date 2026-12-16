@echo off
rem Windows desktop release. Dependencies remain outside the checkout.
setlocal
cd /d "%~dp0" || exit /b 1
call "D:\DevTools\VSBuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
rem Force UTF-8 console code page so MSVC Spanish `/showIncludes` matches Ninja's UTF-8 msvc_deps_prefix.
chcp 65001 >nul
set "QT=D:\DevTools\Qt\6.8.3\msvc2022_64"
set "CMAKE=D:\DevTools\CMake\bin\cmake.exe"
set "PATH=%QT%\bin;D:\DevTools\Python311\Scripts;%PATH%"
"%CMAKE%" -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=%QT%" -DLAB_REQUIRE_QT=ON -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
if errorlevel 1 exit /b 1
"%CMAKE%" --build build --parallel 3
if not "%errorlevel%"=="0" exit /b %errorlevel%
rem A successful link cannot detect a stale LabBridge layout across object files.
"D:\DevTools\Python311\python.exe" -B tests\test_ninja_header_deps.py --root . --build build --check-only
if not "%errorlevel%"=="0" exit /b %errorlevel%
build\engine_tests.exe
if not "%errorlevel%"=="0" exit /b %errorlevel%
"%QT%\bin\windeployqt.exe" --release --no-translations --no-compiler-runtime build\lab_gui.exe
if errorlevel 1 exit /b 1
"%QT%\bin\windeployqt.exe" --release --no-translations --no-compiler-runtime --qmldir src\lab_3d\qml build\lab_3d.exe
if errorlevel 1 exit /b 1
for %%F in (lab_gui.exe lab_3d.exe Qt6Widgets.dll Qt6Quick3D.dll platforms\qwindows.dll) do if not exist "build\%%F" exit /b 1
echo C++23 Release: build\lab_gui.exe and build\lab_3d.exe
exit /b 0
