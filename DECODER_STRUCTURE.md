# 解码器头文件目录结构

## 目录组织

头文件已按照媒体类型重新组织到以下目录：

### 音频解码器 (audio/)
- decoder_aac.h - AAC音频解码器
- decoder_amr.h - AMR音频解码器
- decoder_flac.h - FLAC音频解码器
- decoder_m4a.h - M4A音频解码器
- decoder_mp3.h - MP3音频解码器
- decoder_ogg.h - OGG音频解码器
- decoder_wav.h - WAV音频解码器
- decoder_wma.h - WMA音频解码器

### 视频解码器 (video/)
- decoder_avi.h - AVI视频解码器
- decoder_flv.h - FLV视频解码器
- decoder_mkv.h - MKV视频解码器
- decoder_mov.h - MOV视频解码器
- decoder_mp4.h - MP4视频解码器
- decoder_mpeg.h - MPEG视频解码器
- decoder_rmvb.h - RMVB视频解码器
- decoder_webm.h - WebM视频解码器
- decoder_wmv.h - WMV视频解码器

### 图片解码器 (image/)
- decoder_bmp.h - BMP图片解码器
- decoder_gif.h - GIF图片解码器
- decoder_heic.h - HEIC图片解码器
- decoder_ico.h - ICO图片解码器
- decoder_jpeg.h - JPEG图片解码器
- decoder_jpeg_detailed.h - JPEG详细解码器
- decoder_png.h - PNG图片解码器
- decoder_svg.h - SVG图片解码器
- decoder_tiff.h - TIFF图片解码器
- decoder_webp.h - WebP图片解码器

### IoT协议解码器 (iot/)
- decoder_canopen.h - CANopen协议解码器
- decoder_cc_link.h - CC-Link协议解码器
- decoder_devicenet.h - DeviceNet协议解码器
- decoder_dnp3.h - DNP3协议解码器
- decoder_ethercat.h - EtherCAT协议解码器
- decoder_ethernet_ip.h - EtherNet/IP协议解码器
- decoder_iec104.h - IEC 60870-5-104协议解码器
- decoder_modbus_rtu.h - Modbus RTU协议解码器
- decoder_modbus_tcp.h - Modbus TCP协议解码器
- decoder_opcua.h - OPC UA协议解码器
- decoder_powerlink.h - POWERLINK协议解码器
- decoder_profibus_dp.h - PROFIBUS DP协议解码器
- decoder_profinet.h - PROFINET协议解码器
- iot_decoder_common.h - IoT解码器公共头文件

## 使用方法

在源文件中包含头文件时，使用完整路径：

```c
// 音频解码器
#include "decoders/audio/decoder_mp3.h"

// 视频解码器
#include "decoders/video/decoder_mp4.h"

// 图片解码器
#include "decoders/image/decoder_gif.h"

// IoT协议解码器
#include "decoders/iot/decoder_modbus_tcp.h"
```

## 目录结构

```
include/decoders/
├── decoders.h          # 主头文件，包含所有解码器工厂函数声明
├── audio/              # 音频解码器头文件
├── video/              # 视频解码器头文件
├── image/              # 图片解码器头文件
└── iot/                # IoT协议解码器头文件
```

## 注意事项

1. 所有源文件（.c）和测试文件（.cc）中的包含路径已更新
2. decoders.h 文件保持在根目录，包含所有解码器的工厂函数声明
3. 编译时确保包含路径正确配置
