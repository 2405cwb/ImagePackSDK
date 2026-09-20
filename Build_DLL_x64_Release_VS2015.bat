@echo off
setlocal
cd /d "%~dp0"

echo [1/4] Cleaning old intermediate/output files...
if exist "Dll\obj" rmdir /s /q "Dll\obj"
if exist "SDK\bin\x64\Release\ImagePack.dll" del /q "SDK\bin\x64\Release\ImagePack.dll"
if exist "SDK\bin\x64\Release\ImagePack.pdb" del /q "SDK\bin\x64\Release\ImagePack.pdb"
if exist "SDK\lib\x64\Release\ImagePack.lib" del /q "SDK\lib\x64\Release\ImagePack.lib"
if exist "SDK\lib\x64\Release\ImagePack.exp" del /q "SDK\lib\x64\Release\ImagePack.exp"

if not exist "SDK\bin\x64\Release" mkdir "SDK\bin\x64\Release"
if not exist "SDK\lib\x64\Release" mkdir "SDK\lib\x64\Release"

echo [2/4] Loading VS2015 x64 environment...
if defined VS140COMNTOOLS (
    call "%VS140COMNTOOLS%..\..\VC\vcvarsall.bat" amd64
) else (
    echo VS140COMNTOOLS is not defined.
    echo Please run this BAT from a VS2015 Developer Command Prompt,
    echo or install Visual Studio 2015 / v140 toolset first.
)

where msbuild >nul 2>nul
if errorlevel 1 (
    echo ERROR: msbuild.exe not found.
    pause
    exit /b 1
)

echo [3/4] Rebuilding ImagePack.dll - Release x64...
msbuild "Dll\ImagePackDll.sln" /m /t:Rebuild /p:Configuration=Release /p:Platform=x64
if errorlevel 1 (
    echo.
    echo BUILD FAILED.
    pause
    exit /b 1
)

echo [4/4] Checking outputs...
if not exist "SDK\bin\x64\Release\ImagePack.dll" (
    echo ERROR: ImagePack.dll was not generated.
    pause
    exit /b 2
)
if not exist "SDK\lib\x64\Release\ImagePack.lib" (
    echo ERROR: ImagePack.lib was not generated.
    pause
    exit /b 3
)

echo.
echo BUILD SUCCESS.
echo DLL: %~dp0SDK\bin\x64\Release\ImagePack.dll
echo LIB: %~dp0SDK\lib\x64\Release\ImagePack.lib
pause
endlocal
