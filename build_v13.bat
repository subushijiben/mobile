@echo off
chcp 65001 >nul
cd /d "%~dp0"

rem V1.3 主线构建：资源 → 副岛 DLL → 导入库 → 主程序
rem PATH 里 D:\msys64\mingw64\bin 必须排第一：D:\mingw64 那个 g++ 自带 manifest，
rem 和 app.manifest 撞车会报 "multiple non-default manifests"。
set PATH=D:\msys64\mingw64\bin;%PATH%

echo [1/4] 编译资源 app13.rc ...
windres -I . app13.rc -O coff -o app13_res.o
if errorlevel 1 goto err

echo [2/4] 编译 sideanim.dll ...
g++ -O2 -std=c++17 -shared -o sideanim.dll sideanim.cpp sideanim.def ^
    -luser32 -lgdi32 -lmsimg32 -ladvapi32 -lshell32 -lwinmm -lole32 -luuid -lcomctl32
if errorlevel 1 goto err

echo [3/4] 生成导入库 libsideanim.dll.a ...
dlltool --dllname sideanim.dll --input-def sideanim.def --output-lib libsideanim.dll.a
if errorlevel 1 goto err

echo [4/4] 编译主程序 mobile-v1.3.exe ...
g++ -O2 -std=c++17 -mwindows -static -s -w -o mobile-v1.3.exe Mobile1.3.cpp app13_res.o libsideanim.dll.a ^
    -luser32 -lgdi32 -lmsimg32 -ladvapi32 -lshell32 -lwinmm -lole32 -luuid -lcomctl32 ^
    -lgdiplus -lwinhttp -limm32 -lmsvcrt -lcrypt32 -lversion -lz
if errorlevel 1 goto err

echo.
echo 构建完成：mobile-v1.3.exe + sideanim.dll
echo 发布时两个文件必须一起给；sideanim.ini 可以带（不带就用 DLL 里的默认值）
goto :eof

:err
echo 构建失败，见上面的报错
exit /b 1
