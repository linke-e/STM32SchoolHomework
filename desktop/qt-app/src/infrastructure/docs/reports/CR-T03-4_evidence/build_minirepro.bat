@echo off
rem 编译最小复现台（无 moc；cl 直链 Qt6Core/Network/Mqtt）
setlocal
call "D:\Visual Studio 2026\VS\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b 1
set QT=D:\BuildRequire\Qt\6.11.2\msvc2022_64
cl /nologo /std:c++20 /Zc:__cplusplus /permissive- /utf-8 /EHsc /MD ^
  /I"%QT%\include" /I"%QT%\include\QtCore" /I"%QT%\include\QtNetwork" /I"%QT%\include\QtMqtt" ^
  D:\BuildRequire\Qt\_src\cr03-4\mqtt_minirepro.cpp ^
  /Fe:D:\BuildRequire\Qt\_src\cr03-4\mqtt_minirepro.exe ^
  /link /LIBPATH:"%QT%\lib" Qt6Core.lib Qt6Network.lib Qt6Mqtt.lib
exit /b %errorlevel%
