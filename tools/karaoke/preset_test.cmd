@echo off
setlocal
if not defined QT_ROOT set "QT_ROOT=D:\Libraries\win64\Qt-6.12.0"
if not defined LIBS_ROOT set "LIBS_ROOT=D:\Libraries\win64"
if not defined VS_ROOT set "VS_ROOT=C:\Program Files\Microsoft Visual Studio\2022\Community"
call "%VS_ROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
cd /d "%~dp0..\.."
if not exist out\karaoke-tests mkdir out\karaoke-tests
cl /nologo /std:c++20 /permissive- /Zc:__cplusplus /EHsc /utf-8 /MT /O2 /Gy /W3 /DNOMINMAX /DQT_STATIC /DQT_NO_KEYWORDS /FI tools\karaoke\preset_test_prefix.h /I . /I Telegram\SourceFiles /I "%QT_ROOT%\include" /I "%QT_ROOT%\include\QtCore" /I "%QT_ROOT%\include\QtGui" /I "%QT_ROOT%\mkspecs\win32-msvc" tools\karaoke\preset_test.cpp Telegram\SourceFiles\white\features\music\karaoke_preset.cpp Telegram\SourceFiles\white\ui\components\karaoke_film.cpp Telegram\SourceFiles\white\ui\components\karaoke_film_shots.cpp /Foout\karaoke-tests\ /Feout\karaoke-tests\preset_test.exe /link /OPT:REF /LIBPATH:"%QT_ROOT%\lib" Qt6Gui.lib Qt6Core.lib Qt6BundledPcre2.lib Qt6BundledHarfbuzz.lib Qt6BundledFreetype.lib Qt6BundledLibpng.lib "%LIBS_ROOT%\liblcms2\out\Release\src\liblcms2.a" "%LIBS_ROOT%\zlib\Release\libzs.lib" synchronization.lib mpr.lib userenv.lib advapi32.lib authz.lib kernel32.lib netapi32.lib ntdll.lib ole32.lib oleaut32.lib runtimeobject.lib shell32.lib user32.lib gdi32.lib uuid.lib version.lib winmm.lib ws2_32.lib icuuc.lib icuin.lib d3d11.lib dxgi.lib dxguid.lib d3d12.lib d2d1.lib dwrite.lib uxtheme.lib
if errorlevel 1 exit /b 1
out\karaoke-tests\preset_test.exe
