@echo off
set "PATH=%SystemRoot%\system32;%SystemRoot%;%SystemRoot%\System32\Wbem;D:\DevTools\CMake\bin;D:\DevTools\GeodeCLI"
call "D:\VS2022BT\VC\Auxiliary\Build\vcvars64.bat"
cd /d "D:\GeodeMods\Extra Editor Objects"
ninja -C build
