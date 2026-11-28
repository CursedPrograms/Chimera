@echo off
setlocal
cd /d "%~dp0"
rem Builds Chimera (Release) into build\Release, and dist\Chimera-win64.zip.
rem Needs Visual Studio 2022 (C++), CMake. SDL2's development package is fetched into external\ once.
if not exist "external\SDL2-2.30.9\cmake" (
    echo Getting SDL2's development package, once...
    if not exist external mkdir external
    curl -sL -o external\SDL2-devel.zip https://github.com/libsdl-org/SDL/releases/download/release-2.30.9/SDL2-devel-2.30.9-VC.zip || goto :error
    tar -xf external\SDL2-devel.zip -C external || goto :error
    del external\SDL2-devel.zip
)
set "ORT_OK=1"
if not exist "external\onnxruntime\onnxruntime.dll" set "ORT_OK="
findstr /c:"OrtApi" "external\onnxruntime\onnxruntime_c_api.h" >nul 2>nul || set "ORT_OK="
if not defined ORT_OK (
    echo Getting ONNX Runtime ^(Select Subject^), once...
    if not exist external\onnxruntime mkdir external\onnxruntime
    curl -sL -o external\ort.nupkg https://www.nuget.org/api/v2/package/Microsoft.ML.OnnxRuntime/1.20.1 || goto :error
    mkdir external\nug 2>nul
    tar -xf external\ort.nupkg -C external\nug runtimes/win-x64/native/onnxruntime.dll build/native/include || goto :error
    copy /y external\nug\runtimes\win-x64\native\onnxruntime.dll external\onnxruntime\ >nul
    copy /y external\nug\build\native\include\*.h external\onnxruntime\ >nul
    rmdir /s /q external\nug
    del external\ort.nupkg
)
cmake -B build -G "Visual Studio 17 2022" -A x64 || goto :error
cmake --build build --config Release || goto :error
if exist dist\Chimera rmdir /s /q dist\Chimera
mkdir dist\Chimera
xcopy /e /i /q /y build\Release\* dist\Chimera\ >nul
del /q dist\Chimera\*.lib 2>nul
del /q dist\Chimera\ltbench.exe 2>nul
rem Microsoft's Visual C++ runtime goes next to the exe, so it starts on PCs without the redistributable installed
set "CRT="
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -find VC\Redist\MSVC\*\x64\Microsoft.VC143.CRT`) do set "CRT=%%i"
if not defined CRT echo Visual C++ runtime folder not found, is Visual Studio 2022 installed?& goto :error
for %%f in (vcruntime140.dll vcruntime140_1.dll msvcp140.dll msvcp140_1.dll) do copy /y "%CRT%\%%f" dist\Chimera\ >nul || goto :error
copy /y ..\README.md dist\Chimera\ >nul
copy /y ..\LICENSE dist\Chimera\ >nul
copy /y ..\NOTICE dist\Chimera\ >nul
if exist dist\Chimera-win64.zip del dist\Chimera-win64.zip
rem Windows' own tar makes a zip with forward slashes, which every unzip tool reads
"%SystemRoot%\System32\tar.exe" -a -c -f dist\Chimera-win64.zip -C dist\Chimera * || goto :error
echo Built: build\Release\Chimera.exe and dist\Chimera-win64.zip
rem Chimera installed on this PC (Start menu and Desktop shortcuts): this build replaces that copy too
set "INST=%LOCALAPPDATA%\Programs\Chimera"
if not exist "%INST%\Chimera.exe" exit /b 0
tasklist /fi "imagename eq Chimera.exe" | find /i "Chimera.exe" >nul
if not errorlevel 1 (
    echo Chimera is open, so the installed copy wasn't updated: close it and build again.
    exit /b 0
)
xcopy /e /i /q /y dist\Chimera\* "%INST%\" >nul || goto :error
echo Updated the installed Chimera: %INST%
exit /b 0
:error
echo Build failed, see above.
pause
exit /b 1
