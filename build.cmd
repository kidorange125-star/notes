@echo off
rem Builds build\notes.exe with the Visual Studio C compiler.
setlocal
cd /d "%~dp0"
set "VS="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`call "%VSWHERE%" -latest -products * -property installationPath`) do set "VS=%%i"
if not defined VS (echo Visual Studio C++ build tools not found & exit /b 1)
set "PATH=%PATH%;%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist build mkdir build
rc /nologo /fo build\notes.res notes.rc || exit /b 1
cl /nologo /O1 /MT /W4 /wd4100 /DUNICODE /D_UNICODE src\notes.c build\notes.res ^
   /Fo:build\ /Fe:build\notes.exe ^
   /link /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF /MANIFEST:NO || exit /b 1
echo Built build\notes.exe
