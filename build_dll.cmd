@echo off
rem Builds build\dwm_demura.dll from dll\ + third_party\minhook, statically linked.
rem Needs Visual Studio 2022 Build Tools ("Desktop development with C++").
setlocal
cd /d "%~dp0"
if not exist third_party\minhook\include\MinHook.h (
  echo MinHook not found. Get it with:
  echo   git clone https://github.com/TsudaKageyu/minhook.git third_party\minhook
  exit /b 1
)
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist build mkdir build
if not exist build\obj mkdir build\obj

set MH=third_party\minhook
cl /nologo /c /O2 /MT /W3 /DNDEBUG /I%MH%\include /Fobuild\obj\ ^
   %MH%\src\buffer.c %MH%\src\hook.c %MH%\src\trampoline.c %MH%\src\hde\hde64.c || exit /b 1

cl /nologo /c /O2 /MT /EHa /W3 /std:c++20 /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /DUNICODE /D_UNICODE ^
   /I%MH%\include /Idll /Fobuild\obj\ dll\dllmain.cpp || exit /b 1

link /nologo /DLL /OUT:build\dwm_demura.dll build\obj\*.obj ^
   d3d11.lib d3dcompiler.lib dxgi.lib dxguid.lib psapi.lib advapi32.lib user32.lib || exit /b 1
echo built build\dwm_demura.dll
