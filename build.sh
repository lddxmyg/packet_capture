#!/bin/bash

# Streaming media decoder framework build script

echo "Building streaming media decoder framework..."

# 检查gcc
if ! command -v gcc &> /dev/null; then
    echo "Error: GCC compiler not found"
    exit 1
fi

# 创建构建目录
BUILD_DIR="build"
if [ ! -d "$BUILD_DIR" ]; then
    mkdir "$BUILD_DIR"
fi

# 编译库
echo "Compiling library files..."
gcc -Iinclude -std=c11 -Wall -Wextra -c src/decoder.c -o build/decoder.o
gcc -Iinclude -std=c11 -Wall -Wextra -c src/framework.c -o build/framework.o
gcc -Iinclude -std=c11 -Wall -Wextra -c src/dummy_decoder.c -o build/dummy_decoder.o

# 创建静态库
echo "Creating static library..."
ar rcs build/libmedia_decoder.a build/decoder.o build/framework.o build/dummy_decoder.o

# 编译示例程序
echo "Compiling example program..."
gcc -Iinclude -std=c11 -Wall -Wextra example/main.c -o build/decoder_example -Lbuild -lmedia_decoder

# 编译测试程序
echo "Compiling test program..."
gcc -Iinclude -std=c11 -Wall -Wextra tests/test_basic.c -o build/test_decoder -Lbuild -lmedia_decoder

echo ""
echo "Build completed!"
echo ""
echo "Executables are located in build/ directory:"
echo "  - decoder_example: example program"
echo "  - test_decoder: test program"
echo ""
echo "Run example: ./build/decoder_example"
echo "Run tests: ./build/test_decoder"