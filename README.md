# 流式音视频解码框架

一个用C语言编写的模块化流式音视频解码框架，支持TCP分段数据的跨包处理。

## 功能特性

- **模块化设计**：支持多种音视频格式解码器
- **流式处理**：支持TCP分段数据，可跨包处理
- **自动协议检测**：支持基于魔数和内容的协议检测
- **统一接口**：所有解码器使用相同的接口
- **易于扩展**：可轻松添加新的解码器

## 支持的协议

### 图片格式
- JPEG (模拟)
- PNG (模拟)
- GIF (检测支持)
- BMP (检测支持)

### 视频格式
- H.264/AVC (模拟)
- H.265/HEVC (检测支持)

### 音频格式
- AAC (模拟)
- MP3 (模拟)

## 项目结构

```
media/
├── include/              # 头文件
│   ├── decoder.h        # 解码器接口
│   ├── framework.h      # 框架接口
│   └── dummy_decoder.h  # 模拟解码器
├── src/                 # 源文件
│   ├── decoder.c        # 解码器管理器实现
│   ├── framework.c      # 框架实现
│   └── dummy_decoder.c  # 模拟解码器实现
├── example/             # 示例代码
│   └── main.c          # 使用示例
├── tests/               # 测试目录
├── CMakeLists.txt       # CMake构建配置
├── Makefile            # Makefile构建
└── README.md           # 本文档
```

## 快速开始

### 构建项目

#### 使用CMake
```bash
mkdir build
cd build
cmake ..
make
```

#### 使用Makefile
```bash
make
```

### 运行示例
```bash
./decoder_example
```

## 使用示例

### 1. 初始化解码器框架

```c
#include "framework.h"
#include "dummy_decoder.h"

// 创建解码器管理器
DecoderManager* manager = decoder_manager_create();

// 注册解码器
decoder_manager_register(manager, "jpeg", jpeg_decoder_create);
decoder_manager_register(manager, "h264", h264_decoder_create);
decoder_manager_register(manager, "aac", aac_decoder_create);

// 创建框架
DecoderFramework* framework = framework_create(manager);
```

### 2. 处理TCP数据包

```c
// 模拟TCP数据包
uint8_t packet[] = "JPEG image data - FF D8 FF E0 END";
size_t packet_size = sizeof(packet) - 1;

// 处理数据包（自动检测协议）
DataFrame* frame = framework_process_packet(
    framework,
    packet,
    packet_size,
    PROTOCOL_UNKNOWN  // 自动检测
);

if (frame) {
    printf("解码成功: 协议=%d, 大小=%zu\n", frame->protocol, frame->length);
    framework_free_dataframe(frame);
}
```

### 3. 注册自定义协议检测器

```c
ProtocolType my_detector(const uint8_t* data, size_t length) {
    // 自定义检测逻辑
    if (length >= 4 && data[0] == 0xFF && data[1] == 0xD8) {
        return PROTOCOL_JPEG;
    }
    return PROTOCOL_UNKNOWN;
}

framework_register_detector(framework, my_detector);
```

## 添加新的解码器

### 1. 实现解码器接口

```c
// my_decoder.h
Decoder* my_decoder_create(void);

// my_decoder.c
#include "decoder.h"

typedef struct {
    char protocol[32];
    // 私有数据
} MyDecoderData;

static bool my_decoder_init(Decoder* decoder) { /* ... */ }
static void my_decoder_reset(Decoder* decoder) { /* ... */ }
static size_t my_decoder_decode(Decoder* decoder, ...) { /* ... */ }
static const char* my_decoder_get_protocol(Decoder* decoder) { /* ... */ }
static void my_decoder_destroy(Decoder* decoder) { /* ... */ }

Decoder* my_decoder_create(void) {
    Decoder* decoder = malloc(sizeof(Decoder));
    MyDecoderData* data = malloc(sizeof(MyDecoderData));
    strcpy(data->protocol, "myformat");

    decoder->private_data = data;
    decoder->init = my_decoder_init;
    decoder->reset = my_decoder_reset;
    decoder->decode = my_decoder_decode;
    decoder->get_protocol = my_decoder_get_protocol;
    decoder->destroy = my_decoder_destroy;

    return decoder;
}
```

### 2. 注册解码器

```c
decoder_manager_register(manager, "myformat", my_decoder_create);
```

## 流式处理机制

框架支持TCP数据流的跨包处理：

1. **数据缓冲**：不完整的数据帧会缓存在内部缓冲区
2. **协议连续性**：同一协议的数据会继续使用相同的解码器
3. **状态重置**：解码完成后自动重置解码器状态
4. **帧完整性**：根据协议特征判断帧边界

## 注意事项

1. **内存管理**：解码器返回的`DataFrame`需要调用`framework_free_dataframe()`释放
2. **线程安全**：当前实现不是线程安全的，需要在多线程环境中添加同步机制
3. **错误处理**：所有函数都返回错误码或NULL，需要检查返回值
4. **性能考虑**：实际解码器需要优化内存使用和算法效率

## 待实现功能

- [ ] 实际编解码器集成（libjpeg, ffmpeg等）
- [ ] 更精确的协议检测
- [ ] 支持UDP/RTP协议
- [ ] 多线程处理
- [ ] 硬件加速支持
- [ ] 性能监控和统计

## 许可证

MIT License