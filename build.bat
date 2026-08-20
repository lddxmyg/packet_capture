@echo off
echo Building streaming media decoder framework...

REM 检查gcc
where gcc >nul 2>nul
if errorlevel 1 (
    echo Error: GCC compiler not found
    echo Please install MinGW or Cygwin
    pause
    exit /b 1
)

REM 创建构建目录
if not exist build mkdir build

REM 编译库
echo Compiling library files...
gcc -Iinclude -std=c11 -Wall -Wextra -c src/decoder.c -o build\decoder.o
if errorlevel 1 goto error
gcc -Iinclude -std=c11 -Wall -Wextra -c src\framework.c -o build\framework.o
if errorlevel 1 goto error
gcc -Iinclude -std=c11 -Wall -Wextra -c src\dummy_decoder.c -o build\dummy_decoder.o
if errorlevel 1 goto error

REM 创建静态库
echo Creating static library...
ar rcs build\libmedia_decoder.a build\decoder.o build\framework.o build\dummy_decoder.o
if errorlevel 1 goto error

REM 编译示例程序
echo Compiling example program...
gcc -Iinclude -std=c11 -Wall -Wextra example\main.c -o build\decoder_example -Lbuild -lmedia_decoder
if errorlevel 1 goto error

REM 编译测试程序
echo Compiling test program...
gcc -Iinclude -std=c11 -Wall -Wextra tests\test_basic.c -o build\test_decoder -Lbuild -lmedia_decoder
if errorlevel 1 goto error

echo.
echo Build completed!
echo.
echo Executables are located in build\ directory:
echo   - decoder_example: example program
echo   - test_decoder: test program
echo.
echo Run example: build\decoder_example
echo Run tests: build\test_decoder
pause
exit /b 0

:error
echo Error occurred during build
pause
exit /b 1