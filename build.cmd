@echo off
setlocal
cd /d "%~dp0" || exit /b 1
if not exist build\temp mkdir build\temp || exit /b 1
set "TEMP=%CD%\build\temp"
set "TMP=%TEMP%"
set "VSCMD_SKIP_SENDTELEMETRY=1"
if not defined VSROOT set "VSROOT=%ProgramFiles%\Microsoft Visual Studio\2022\Community"
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if /i "%~1"=="test" goto test
if /i "%~1"=="sdk" goto sdk
if not "%~1"=="" if /i not "%~1"=="runtimes" if /i not "%~1"=="loadtest" goto usage
if not exist build\CommonLibSSE.lib call :sdk || exit /b 1
if not exist build\spdlog.lib call :sdk || exit /b 1
set "flags=/nologo /O2 /std:c++latest /EHsc /MT /utf-8 /permissive- /DNDEBUG /DNOMINMAX /DWIN32_LEAN_AND_MEAN /DWIN32 /D_WINDOWS /DWINVER=0x0601 /D_WIN32_WINNT=0x0601 /DENABLE_SKYRIM_SE=1 /DENABLE_SKYRIM_AE=1 /DHAS_SKYRIM_MULTI_TARGETING=1 /DSPDLOG_COMPILED_LIB /Ibuild\sdk\include /Ibuild\spdlog\include"
set "libs=build\CommonLibSSE.lib build\spdlog.lib Advapi32.lib D3D11.lib d3dcompiler.lib Dbghelp.lib DXGI.lib Ole32.lib Version.lib user32.lib shell32.lib windowsapp.lib"
if /i "%~1"=="runtimes" goto runtimes
if /i "%~1"=="loadtest" goto loadtest
cl %flags% /Fo:build\Plugin.obj /LD src\Plugin.cpp /link /OUT:build\AnimatedHelmets.dll /IMPLIB:build\AnimatedHelmets.lib /OPT:REF /OPT:ICF %libs% || exit /b 1
dumpbin /exports build\AnimatedHelmets.dll | findstr SKSEPlugin
exit /b %errorlevel%

:test
for %%T in (Controller Probe Elbow Places) do (
    cl /nologo /std:c++20 /W4 /WX /EHsc /utf-8 /permissive- /UNDEBUG /Fo:build\%%T.obj /Fe:build\%%T.exe tests\%%T.cpp || exit /b 1
    build\%%T.exe || exit /b 1
)
exit /b 0

:runtimes
if not defined AH_LIBRARY goto usage
cl %flags% /DENABLE_COMMONLIBSSE_TESTING /Fo:build\Runtimes.obj /Fe:build\Runtimes.exe tests\Runtimes.cpp /link /OPT:REF %libs% || exit /b 1
build\Runtimes.exe "%AH_LIBRARY%"
exit /b %errorlevel%

:loadtest
if not defined AH_LIBRARY goto usage
if not exist build\AnimatedHelmets.dll goto usage
cl /nologo /O2 /MT /c /std:c++20 /utf-8 /EHsc /Ibuild\sdk\include /Fo:build\LoadHost.obj tests\LoadHost.cpp || exit /b 1
python -B tests\load.py
exit /b %errorlevel%

:sdk
setlocal
if not defined COMMONLIB_SOURCE set "COMMONLIB_SOURCE=vendor\CommonLibSSE"
if not defined SPDLOG_SOURCE set "SPDLOG_SOURCE=vendor\spdlog"
if not exist "%COMMONLIB_SOURCE%\src\SKSE\Impl\PCH.cpp" goto usage
if not exist "%SPDLOG_SOURCE%\src\bundled_fmtlib_format.cpp" goto usage
for %%D in (include src) do (
    xcopy /q /s /i /y "%COMMONLIB_SOURCE%\%%D" "build\sdk\%%D" >nul || exit /b 1
    xcopy /q /s /i /y "%SPDLOG_SOURCE%\%%D" "build\spdlog\%%D" >nul || exit /b 1
)
if not exist build\sdk\obj mkdir build\sdk\obj || exit /b 1
if not exist build\spdlog\obj mkdir build\spdlog\obj || exit /b 1
set "base=/nologo /c /O2 /Gy /std:c++latest /EHsc /MT /utf-8 /permissive- /DNDEBUG /DNOMINMAX /DWIN32_LEAN_AND_MEAN /DWIN32 /D_WINDOWS /DWINVER=0x0601 /D_WIN32_WINNT=0x0601 /DSPDLOG_COMPILED_LIB /Ibuild\spdlog\include"
cl %base% /MP6 /Fobuild\spdlog\obj\ build\spdlog\src\*.cpp || exit /b 1
lib /nologo /OUT:build\spdlog.lib build\spdlog\obj\*.obj || exit /b 1
set "sdkflags=%base% /DENABLE_SKYRIM_SE=1 /DENABLE_SKYRIM_AE=1 /DHAS_SKYRIM_MULTI_TARGETING=1 /Ibuild\sdk\include /Fpbuild\sdk.pch /FISKSE/Impl/PCH.h /wd4624"
cl %sdkflags% /YcSKSE/Impl/PCH.h /Fobuild\sdk\obj\PCH.obj build\sdk\src\SKSE\Impl\PCH.cpp || exit /b 1
set "sdkflags=%sdkflags% /YuSKSE/Impl/PCH.h"
rem Two VERSION.cpp files need distinct object names on Windows.
cl %sdkflags% /Fobuild\sdk\obj\W32Version.obj build\sdk\src\REX\W32\VERSION.cpp || exit /b 1
powershell.exe -NoProfile -NonInteractive -Command "Get-ChildItem build\sdk\src -Recurse -Filter *.cpp | Where-Object { $_.Name -ne 'PCH.cpp' -and $_.FullName -notlike '*\REX\W32\VERSION.cpp' } | ForEach-Object { $_.FullName.Substring($PWD.Path.Length + 1) } | Set-Content -Encoding ASCII build\sources.rsp" || exit /b 1
cl %sdkflags% /MP6 /Fobuild\sdk\obj\ @build\sources.rsp >build\sdk.log || (type build\sdk.log & exit /b 1)
lib /nologo /OUT:build\CommonLibSSE.lib build\sdk\obj\*.obj || exit /b 1
exit /b 0

:usage
echo Usage: build.cmd [sdk ^| test ^| runtimes ^| loadtest]
echo Set COMMONLIB_SOURCE and SPDLOG_SOURCE, or put sources in vendor\CommonLibSSE and vendor\spdlog.
echo For runtimes and loadtest set AH_LIBRARY to the Address Library folder. Build the DLL before loadtest.
exit /b 2
