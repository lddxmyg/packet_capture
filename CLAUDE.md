# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

> **注意**：仓库根目录的 `build.bat` / `build.sh` 是旧的 GCC 回退脚本，仅编译少数几个文件，已过时。请使用 CMake。
> 根目录的 `README.md` 和 `DECODER_STRUCTURE.md` 描述的是旧项目结构，同样已过时，以本文档为准。

## 构建命令

```bash
# 配置并构建（在项目根目录执行）
mkdir build && cd build
cmake .. -DENABLE_MEMORY_STATS=ON
cmake --build . --config Release

# MSVC 多配置生成器的运行方式（Windows 默认 Ninja/MSVC）
cmake --build . --config Release   # 或 Debug

# 启用抓包支持构建（需要 Npcap SDK）
cmake .. -DNPCAP_SDK_DIR=C:/npcap-sdk

# 运行示例程序
./build/Release/decoder_example          # 英文输出（默认）
./build/Release/decoder_example --chinese # 中文输出

# 运行测试（GoogleTest，未找到时通过 FetchContent 自动下载）
cmake --build . --target run_tests --config Release

# 运行单个测试过滤器
./build/Release/media_decoder_tests --gtest_filter="PngDecoderTest.*"
```

## 用 gdb 调试（MinGW 构建）

> **为什么需要这套**：默认的 MSVC 构建生成 PDB 调试信息，**gdb 读不了 PDB**（gdb 只认 GCC/MinGW 产生的 DWARF）。要在 Windows 上用 gdb 调试，必须用 MinGW 工具链单独构建一份 Debug 产物。

工具链：MSYS2 装在 `C:\msys64`（gcc/g++/gdb 在 `C:\msys64\ucrt64\bin`）。构建目录为 `build-mingw`（MinGW+Ninja），与 MSVC 的 `build`（Visual Studio 生成器）、`build-ninja`（MSVC+Ninja）并存互不影响。Npcap SDK 已放 `C:\npcap-sdk`，gtest 已通过 pacman 安装（`mingw-w64-ucrt-x86_64-gtest`，需 C++17）。

```bash
# 配置（MinGW Debug 构建，位于项目根目录）
cmake -S . -B build-mingw -G Ninja -DCMAKE_BUILD_TYPE=Debug \
      -DCMAKE_C_COMPILER=C:/msys64/ucrt64/bin/gcc.exe \
      -DCMAKE_CXX_COMPILER=C:/msys64/ucrt64/bin/g++.exe \
      -DCMAKE_MAKE_PROGRAM=C:/msys64/ucrt64/bin/ninja.exe \
      -DENABLE_MEMORY_STATS=ON -DENABLE_PACKET_CAPTURE=ON -DNPCAP_SDK_DIR=C:/npcap-sdk \
      -DBUILD_TESTS=ON -DCMAKE_PREFIX_PATH=C:/msys64/ucrt64 \
      "-DCMAKE_CXX_FLAGS=-IC:/msys64/ucrt64/include" \
      "-DCMAKE_EXE_LINKER_FLAGS=-LC:/msys64/ucrt64/lib"
# 构建全部程序
PATH="/c/msys64/ucrt64/bin:$PATH" ninja -C build-mingw

# gdb 调试任一 exe
PATH="/c/msys64/ucrt64/bin:$PATH" gdb build-mingw/decoder_example.exe
# 进入 gdb 后：break main   run   bt   print <var>   continue
```

注意：
- 测试走**系统 gtest**（pacman 装的），不走 FetchContent（GitHub 被墙）。测试目标必须 C++17（CMakeLists 已设），gtest 1.17 要求 C++17。
- `packet_capture` 链接 Npcap 的 `wpcap.lib`；`media_decoder_tests` 运行时需要 `ucrt64\bin` 在 PATH（依赖 `libgtest.dll`/`libstdc++-6.dll`）。
- `decoder_example`、`capture_shell` 仅依赖系统 UCRT DLL，可独立运行。

## git 版本控制

项目根目录已有独立 git 仓库（分支 `main`）。源码改动提交到本仓库即可。

- `.gitignore` 已排除全部构建目录（`build/`、`build-ninja/`、`build-mingw/`）及 `http_files/`、`.workbuddy/`、`.claude/settings.local.json*`，这些不提交。
- 注意：上一级 `D:\code Test` 另有一个旧 git 仓库，其索引仍把本项目文件当普通文件跟踪（显示 modified）。不要在顶层仓库执行 `git add -A`（git 会把本项目目录当作内嵌仓库混进去）；除非用户明确要求，不要动顶层仓库的索引。

## 架构

这是一个 C11 流式媒体解码器框架，用于处理跨 TCP 分段边界的数据。项目以 Windows 为主平台（MSVC），使用 CMake 构建。MIT License。

### 核心层 (`src/core/`, `include/core/`)

- **Decoder** (`decoder.h/c`) — 基础解码器接口，使用虚函数表（vtable）风格。`struct Decoder` 包含 7 个函数指针：`init`、`reset`、`decode`、`get_protocol`、`destroy`、`get_metadata`、`free_metadata`，外加 `private_data` 和 `mem_category` 字段。`DecoderManager` 是一个链表注册表，将协议名称字符串映射到工厂函数。
- **DecoderMetadata** — 解码器输出元数据结构体，包含格式名、编解码器名、MIME 类型、分辨率、帧率、采样率、声道数、比特率、时长等字段。通过 `get_metadata()` / `free_metadata()` 获取和释放。
- **Framework** (`framework.h/c`) — 编排数据包处理流程：通过魔数字节自动检测协议，管理当前解码器实例，缓冲不完整帧，并生成 `DataFrame` 结果。`ProtocolType` 枚举定义在 `framework.h` 中。
- **Memory Stats** (`memory_stats.h/c`, `memory_stats_helper.h`) — 可选的内存分配跟踪系统（`-DENABLE_MEMORY_STATS=ON`）。所有解码器代码应使用宏而非原生 `malloc`/`free`。
- **Language Mode** (`language_mode.h/c`) — 通过 `LANG_PRINT`/`LANG_PRINT_SIMPLE`/`LANG_CONDITIONAL` 宏实现中英双语输出。默认启用（`ENABLE_LANGUAGE_MODE` 编译定义）。
- **decoder_internal.h** — 内部便捷头文件，一次性引入 `memory_stats_helper.h` + `language_mode.h`。大多数解码器的 `.c` 文件应包含此文件。

### 内存分配宏（完整列表）

解码器代码中**禁止**使用原生 `malloc`/`free`/`realloc`/`calloc`，统一使用以下宏：

| 宏 | 用途 |
|---|---|
| `DECODER_MALLOC(size)` | 分配内存，自动关联当前分类栈顶类别 |
| `DECODER_CALLOC(n, size)` | 分配并清零 |
| `DECODER_REALLOC(ptr, size)` | 重新分配 |
| `DECODER_FREE(ptr)` | 释放 |
| `DECODER_STRDUP(str)` | 字符串复制 |
| `DEC_MALLOC(dec, sz)` | 通过 `dec->mem_category` 直接指定分类 |
| `DEC_CALLOC(dec, n, sz)` | 同上，清零版本 |
| `DEC_REALLOC(dec, ptr, sz)` | 同上，重新分配 |
| `DEC_FREE(dec, ptr)` | 同上，释放 |
| `DEC_MALLOC_CAT(sz, cat)` | 无 Decoder* 时使用（`create` 函数中） |
| `DECODER_SCOPE_CATEGORY(cat)` | RAII 风格的作用域分类设置 |

分类管理宏：`DECODER_CATEGORY_BEGIN(cat)` / `DECODER_CATEGORY_END()`。嵌套分类通过栈管理，`DECODER_SCOPE_CATEGORY` 提供自动出栈语义。

### 解码器层 (`src/decoders/`, `include/decoders/`)

五类解码器，均遵循相同模式：
- **image/** — JPEG、PNG、GIF、BMP、TIFF、WebP、SVG、ICO、HEIC
- **audio/** — MP3、WAV、FLAC、AAC、OGG、M4A、WMA、AMR
- **video/** — MP4、AVI、MOV、MKV、FLV、WMV、MPEG、RMVB、WebM
- **iot/** — Modbus TCP/RTU、IEC 104、DNP3、EtherNet/IP、PROFINET、EtherCAT、CANopen、DeviceNet、CC-Link、POWERLINK、OPC UA、Profibus DP
- **protocol/** — HTTP、DNS、FTP、SMTP、POP3、IMAP、SNMP、SMB、TLS、DHCP、TFTP、Telnet、SSH、RDP，以及 MIME 附件处理

每个解码器导出一个 `xxx_decoder_create()` 工厂函数。图片、音频、视频和 IoT 解码器的工厂函数声明集中在 `include/decoders/decoders.h` 中；协议解码器（RDP 除外）的工厂函数在各协议头文件中声明（如 `decoder_http.h`）。

每个解码器的私有头文件（如 `decoder_png.h`）中包含独立的协议魔数定义和字段结构体——协议之间不共享定义。

### 会话层 (`src/session/`, `include/session/`)

管理抓包流量上的有状态协议会话：
- **SessionManager** — 以标准化五元组（源/目的 IP+端口 + 传输协议 hash）为键的 `ProtocolSession` 哈希表。处理会话生命周期和超时清理。
- **ProtocolSession** — 拥有 `ProtocolStream` 链表，根据发起方跟踪方向（请求 vs 响应）。
- **ProtocolStream** — 持有两个解码器实例（每个方向一个）和一个用于请求-响应匹配的事务列表。
- **ProtocolDispatcher** — 将知名端口映射到协议解码器，将抓获的数据包分发到会话系统。

### 抓包层 (`src/capture/`, `include/capture/`)

- **packet_capture** / **capture_main** — 使用 Npcap（Windows pcap）进行实时抓包。解析 Ethernet/IP/TCP/UDP 头部。
- **shm_writer** — 将会话快照写入 Windows 共享内存（`CreateFileMapping`/`MapViewOfFile`），供外部监控使用。
- **capture_shell** — 独立的监控 Shell，读取共享内存并显示实时会话数据。交互式命令行支持 Tab 联想补全（命令名、参数关键词、活跃会话号、协议名）与方向键历史回看。

### 数据流

```
Npcap → packet_capture → packet_parser → ProtocolDispatcher
  → SessionManager → ProtocolSession → ProtocolStream → Decoder.decode()
```

非抓包场景：`DecoderManager` + `DecoderFramework` → `framework_process_packet()`。

## 开发规范

- **内存分配**：解码器代码中禁止使用原生 `malloc`/`free`/`realloc`/`calloc`。使用 `DECODER_MALLOC` 等宏。
- **解码器模式**：每个解码器包含一个私有数据结构体、一个 `create()` 工厂函数（分配 `Decoder` + 私有数据）和 7 个虚函数表回调。`destroy()` 必须同时释放私有数据和解码器结构体本身。初始化时设置 `decoder->mem_category` 以启用内存跟踪。
- **头文件包含路径**：CMake 已将 `include`、`include/core`、`include/decoders`、`include/session`、`include/capture` 添加到搜索路径。核心库文件使用短名称（如 `#include "framework.h"`）。解码器源文件使用完整的子目录路径（如 `#include "decoders/image/decoder_png.h"`）。测试文件使用完整路径（如 `#include "decoders/image/decoder_png.h"`）。
- **测试**：所有测试编译为单一可执行文件 `media_decoder_tests`（CMakeLists.txt 显式列出每个 `.cc` 文件）。测试使用 C++（`.cc` 扩展名）和 GoogleTest 编写，主入口为 `tests/main_test.cpp`。添加新解码器时，必须在 CMakeLists.txt 的测试部分注册对应的测试文件。
- **双语输出**：面向用户的消息使用 `LANG_PRINT(english_fmt, chinese_fmt, ...)` 宏。简单字符串用 `LANG_PRINT_SIMPLE(english_str, chinese_str)`，条件选择用 `LANG_CONDITIONAL(en_true, en_false, zh_true, zh_false, condition)`。
- **`generate_decoders.py`**：代码生成脚本，用于批量生成解码器框架代码。格式定义（字段、协议名称）集中在脚本中——如需批量添加新的格式字段或修改通用模式，修改此脚本而非逐个编辑解码器文件。
- **`update_*.py` / `update_*.sh`**：一次性迁移脚本，用于将现有解码器更新为新的内部约定（如语言模式、内存统计宏等）。这些是历史工具，通常不需要重新运行。
