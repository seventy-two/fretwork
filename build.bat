@echo off
rem Builds build\shredline.exe and runs the tests. Needs Visual Studio 2022
rem (or its Build Tools) with the C++ workload. Run from any prompt.
setlocal
cd /d "%~dp0"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS (
    echo Visual Studio with C++ tools not found.
    exit /b 1
)
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

if not exist build\obj mkdir build\obj
if not exist build\tests mkdir build\tests
if not exist build\lib mkdir build\lib
set CFLAGS=/nologo /O2 /utf-8 /W3 /MP /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS /DIMGUI_USER_CONFIG=\"imconfig_fw.h\" /Isrc /Ithird_party /Ithird_party\imgui /Ithird_party\imgui\backends
set CXXFLAGS=%CFLAGS% /std:c++17 /EHsc

rem The C libraries, once.
if not exist build\lib\miniz.obj cl %CFLAGS% /c /Fobuild\lib\ third_party\miniz\miniz.c src\miniaudio.c third_party\pugixml\pugixml.cpp > build\lib.log 2>&1 || (type build\lib.log & exit /b 1)
set LIBS=build\lib\miniz.obj build\lib\miniaudio.obj build\lib\pugixml.obj
set CORE=src\model.cpp src\gp.cpp src\gp345.cpp src\gpif.cpp src\gpwrite.cpp src\drumkit_data.cpp src\notation.cpp src\playorder.cpp src\sequence.cpp src\player.cpp src\backing.cpp src\edit.cpp src\layout.cpp src\highway.cpp src\psarc.cpp src\rocksmith.cpp

echo Building tests...
cl %CXXFLAGS% /Fobuild\tests\ /Fe:build\tests.exe tests\tests.cpp tests\edit_tests.cpp tests\writer_tests.cpp tests\rocksmith_tests.cpp src\scoreview.cpp %CORE% %LIBS% third_party\imgui\imgui*.cpp ole32.lib > build\tests.log 2>&1 || (type build\tests.log & exit /b 1)
build\tests.exe || exit /b 1

rem The highway's font (Chakra Petch Bold, SIL OFL 1.1), fetched, not kept in the repo.
if not exist build\fonts mkdir build\fonts
if not exist build\fonts\ChakraPetch-Bold.ttf (
    curl.exe -sfL -o build\fonts\ChakraPetch-Bold.ttf.part https://raw.githubusercontent.com/google/fonts/ff5f6bca9517e1875f133deba6cc680c1212a936/ofl/chakrapetch/ChakraPetch-Bold.ttf || (echo Could not fetch the highway font. & exit /b 1)
    certutil -hashfile build\fonts\ChakraPetch-Bold.ttf.part SHA256 | findstr /i /x "65fbf76d95651697275e19db4d717c0e95a789ddd3476478b05292104db278a0" >nul || (echo The highway font's checksum is wrong. & del build\fonts\ChakraPetch-Bold.ttf.part & exit /b 1)
    move /y build\fonts\ChakraPetch-Bold.ttf.part build\fonts\ChakraPetch-Bold.ttf >nul
)

echo Building shredline.exe...
rc /nologo /fo build\app.res src\app.rc || exit /b 1
cl %CXXFLAGS% /Fobuild\obj\ /Fe:build\shredline.exe src\main_win.cpp src\app.cpp src\scoreview.cpp src\highwayview.cpp src\theme.cpp src\library.cpp src\state.cpp src\bravura_data.cpp %CORE% %LIBS% third_party\imgui\imgui*.cpp third_party\imgui\backends\imgui_impl_win32.cpp third_party\imgui\backends\imgui_impl_dx11.cpp build\app.res ^
    /link /SUBSYSTEM:WINDOWS d3d11.lib dxgi.lib d3dcompiler.lib dwmapi.lib shell32.lib ole32.lib user32.lib gdi32.lib advapi32.lib comdlg32.lib > build\build.log 2>&1 || (type build\build.log & exit /b 1)
findstr /i /c:"warning" build\build.log
echo Built build\shredline.exe
