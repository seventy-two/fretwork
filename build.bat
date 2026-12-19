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

rem The C libraries, once (stb_vorbis is the newest of them, so it's the one looked for).
if not exist build\lib\decoders.txt del /q build\lib\*.obj 2>nul
if not exist build\lib\stb_vorbis.obj cl %CFLAGS% /c /Fobuild\lib\ third_party\miniz\miniz.c src\miniaudio.c src\stb_vorbis.c third_party\pugixml\pugixml.cpp > build\lib.log 2>&1 || (type build\lib.log & exit /b 1)
if not exist build\lib\decoders.txt echo miniaudio with its decoders> build\lib\decoders.txt
set LIBS=build\lib\miniz.obj build\lib\miniaudio.obj build\lib\stb_vorbis.obj build\lib\pugixml.obj

set CORE=src\model.cpp src\gp.cpp src\gp345.cpp src\gpif.cpp src\gpwrite.cpp src\drumkit_data.cpp src\notation.cpp src\playorder.cpp src\loops.cpp src\sequence.cpp src\player.cpp src\backing.cpp src\edit.cpp src\layout.cpp src\highway.cpp src\piano.cpp src\sing.cpp src\drums.cpp src\psarc.cpp src\rocksmith.cpp src\sng.cpp src\wem.cpp src\midi.cpp src\fingering.cpp src\sync.cpp
rem The app's own files: the Makefile's APP, less the Linux ones.
set APP=src\app.cpp src\app_chrome.cpp src\app_dialogs.cpp src\app_highway.cpp src\app_keys.cpp src\app_lyrics.cpp src\app_sound.cpp src\app_recording.cpp src\app_mixer.cpp src\app_play.cpp src\app_score.cpp src\app_settings.cpp src\app_widgets.cpp src\scoreview.cpp src\highwayview.cpp src\pianoview.cpp src\singview.cpp src\drumview.cpp src\theme.cpp src\library.cpp src\state.cpp src\bravura_data.cpp

echo Building tests...
cl %CXXFLAGS% /Fobuild\tests\ /Fe:build\tests.exe tests\tests.cpp tests\edit_tests.cpp tests\writer_tests.cpp tests\rocksmith_tests.cpp tests\wem_tests.cpp tests\midi_tests.cpp tests\drum_tests.cpp tests\state_tests.cpp tests\loop_tests.cpp tests\sync_tests.cpp src\scoreview.cpp src\state.cpp src\theme.cpp %CORE% %LIBS% third_party\imgui\imgui*.cpp ole32.lib > build\tests.log 2>&1 || (type build\tests.log & exit /b 1)
build\tests.exe || exit /b 1

rem The highway's font (Chakra Petch Bold, SIL OFL 1.1), fetched, not kept in the repo.
if not exist build\fonts mkdir build\fonts
if not exist build\fonts\ChakraPetch-Bold.ttf (
    curl.exe -sfL -o build\fonts\ChakraPetch-Bold.ttf.part https://raw.githubusercontent.com/google/fonts/ff5f6bca9517e1875f133deba6cc680c1212a936/ofl/chakrapetch/ChakraPetch-Bold.ttf || (echo Could not fetch the highway font. & exit /b 1)
    certutil -hashfile build\fonts\ChakraPetch-Bold.ttf.part SHA256 | findstr /i /x "65fbf76d95651697275e19db4d717c0e95a789ddd3476478b05292104db278a0" >nul || (echo The highway font's checksum is wrong. & del build\fonts\ChakraPetch-Bold.ttf.part & exit /b 1)
    move /y build\fonts\ChakraPetch-Bold.ttf.part build\fonts\ChakraPetch-Bold.ttf >nul
)

rem The codebooks Wwise Vorbis audio is decoded with (ww2ogg's, BSD 3-clause), fetched the same way.
if not exist build\wwise mkdir build\wwise
if not exist build\wwise\packed_codebooks_aoTuV_603.bin (
    curl.exe -sfL -o build\wwise\packed_codebooks_aoTuV_603.bin.part https://raw.githubusercontent.com/hcs64/ww2ogg/14ed9b0dd62e815a38702b5f03c57006cbe2501b/packed_codebooks_aoTuV_603.bin || (echo Could not fetch the Wwise codebooks. & exit /b 1)
    certutil -hashfile build\wwise\packed_codebooks_aoTuV_603.bin.part SHA256 | findstr /i /x "00a93eab267d281401b1efd54e888a2e183299b9e6c446c48d09f701a89d9d27" >nul || (echo The Wwise codebooks' checksum is wrong. & del build\wwise\packed_codebooks_aoTuV_603.bin.part & exit /b 1)
    move /y build\wwise\packed_codebooks_aoTuV_603.bin.part build\wwise\packed_codebooks_aoTuV_603.bin >nul
)

echo Building shredline.exe...
rc /nologo /fo build\app.res src\app.rc || exit /b 1
cl %CXXFLAGS% /Zi /FS /Fd:build\obj\ /Fobuild\obj\ /Fe:build\shredline.exe src\main_win.cpp %APP% %CORE% %LIBS% third_party\imgui\imgui*.cpp third_party\imgui\backends\imgui_impl_win32.cpp third_party\imgui\backends\imgui_impl_dx11.cpp build\app.res ^
    /link /SUBSYSTEM:WINDOWS /DEBUG /OPT:REF /OPT:ICF /PDBALTPATH:%%_PDB%% d3d11.lib dbghelp.lib dxgi.lib d3dcompiler.lib dwmapi.lib shell32.lib ole32.lib user32.lib gdi32.lib advapi32.lib comdlg32.lib > build\build.log 2>&1 || (type build\build.log & exit /b 1)
findstr /i /c:"warning" build\build.log
echo Built build\shredline.exe
