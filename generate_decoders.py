#!/usr/bin/env python3
"""
生成所有音视频解码器文件的脚本
运行: python generate_decoders.py
"""

import os
import sys

# 格式定义
formats = {
    "image": [
        ("jpeg", "JPEG图像格式", ["soi", "app0", "sof", "sos", "dqt", "dht", "eoi"]),
        ("png", "PNG图像格式", ["signature", "ihdr", "plte", "idat", "iend", "trns", "phys"]),
        ("gif", "GIF图像格式", ["signature", "screen_descriptor", "global_color_table", "image_descriptor", "application_extension"]),
        ("bmp", "BMP图像格式", ["file_header", "info_header", "color_table", "pixel_data"]),
        ("tiff", "TIFF图像格式", ["byte_order", "magic", "ifd_offset", "ifd_entries"]),
        ("webp", "WebP图像格式", ["riff_header", "vp8_header", "vp8l_header", "vp8x_header"]),
        ("svg", "SVG矢量图格式", ["xml_declaration", "svg_element", "view_box", "metadata"]),
        ("ico", "ICO图标格式", ["reserved", "type", "count", "directory_entries"]),
        ("heic", "HEIC图像格式", ["ftyp", "meta", "mdat", "ipco", "ipma"]),
    ],
    "audio": [
        ("mp3", "MP3音频格式", ["sync_word", "version", "layer", "bitrate", "sampling_rate", "channel_mode"]),
        ("wav", "WAV音频格式", ["riff_header", "fmt_chunk", "data_chunk", "fact_chunk"]),
        ("flac", "FLAC音频格式", ["marker", "streaminfo", "metadata_blocks", "frame_header"]),
        ("aac", "AAC音频格式", ["adts_header", "adif_header", "audio_element", "program_config"]),
        ("ogg", "OGG音频格式", ["capture_pattern", "version", "header_type", "granule_position"]),
        ("m4a", "M4A音频格式", ["ftyp", "moov", "trak", "mdia", "minf", "stbl"]),
        ("wma", "WMA音频格式", ["asf_header", "data_header", "codec_data", "packets"]),
        ("amr", "AMR音频格式", ["magic_number", "frame_header", "mode_indicator", "quality_indicator"]),
    ],
    "video": [
        ("mp4", "MP4视频格式", ["ftyp", "moov", "trak", "mdia", "minf", "stbl", "mdat"]),
        ("avi", "AVI视频格式", ["riff_header", "avi_header", "stream_header", "idx1_index"]),
        ("mov", "MOV视频格式", ["ftyp", "moov", "trak", "mdia", "minf", "stbl"]),
        ("mkv", "MKV视频格式", ["ebml_header", "segment", "tracks", "cluster", "cues"]),
        ("flv", "FLV视频格式", ["signature", "version", "flags", "header_size", "tag_type"]),
        ("wmv", "WMV视频格式", ["asf_header", "data_header", "video_stream", "audio_stream"]),
        ("mpeg", "MPEG视频格式", ["sequence_header", "gop_header", "picture_header", "slice_header"]),
        ("rmvb", "RMVB视频格式", ["chunk_header", "packet_header", "media_packet", "index_packet"]),
        ("webm", "WebM视频格式", ["ebml_header", "segment", "tracks", "cluster", "cues"]),
    ]
}

# 模板
header_template = """#ifndef DECODE_{uppercase}_H
#define DECODE_{uppercase}_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {{
#endif

// {name_upper}解码器创建函数
Decoder* {name}_decoder_create(void);

// {desc}关键字段定义
#pragma pack(push, 1)
{struct_definitions}
#pragma pack(pop)

// {name_upper}解码器私有数据
typedef struct {{
    char protocol[16];        // 协议名称
    size_t total_bytes;       // 已处理总字节数
    uint8_t* buffer;          // 缓冲区
    size_t buffer_size;       // 缓冲区大小
    size_t buffer_capacity;   // 缓冲区容量
    // 格式特定字段
{private_fields}
}} {name_upper}DecoderData;

#ifdef __cplusplus
}}
#endif

#endif // DECODE_{uppercase}_H
"""

source_template = """#include "decoders/decode_{name}.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool {name}_decoder_init(Decoder* decoder);
static void {name}_decoder_reset(Decoder* decoder);
static size_t {name}_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* {name}_decoder_get_protocol(Decoder* decoder);
static void {name}_decoder_destroy(Decoder* decoder);
static bool parse_{name}_header({name_upper}DecoderData* data, const uint8_t* buffer, size_t length);

// 创建{name_upper}解码器
Decoder* {name}_decoder_create(void) {{
    Decoder* decoder = (Decoder*)malloc(sizeof(Decoder));
    if (!decoder) return NULL;

    {name_upper}DecoderData* data = ({name_upper}DecoderData*)malloc(sizeof({name_upper}DecoderData));
    if (!data) {{
        free(decoder);
        return NULL;
    }}

    memset(data, 0, sizeof({name_upper}DecoderData));
    strncpy(data->protocol, "{name}", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;

    decoder->private_data = data;
    decoder->init = {name}_decoder_init;
    decoder->reset = {name}_decoder_reset;
    decoder->decode = {name}_decoder_decode;
    decoder->get_protocol = {name}_decoder_get_protocol;
    decoder->destroy = {name}_decoder_destroy;

    return decoder;
}}

// 初始化解码器
static bool {name}_decoder_init(Decoder* decoder) {{
    if (!decoder || !decoder->private_data) return false;
    {name_upper}DecoderData* data = ({name_upper}DecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    return true;
}}

// 重置解码器
static void {name}_decoder_reset(Decoder* decoder) {{
    if (!decoder || !decoder->private_data) return;
    {name_upper}DecoderData* data = ({name_upper}DecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
}}

// 解析{desc}头
static bool parse_{name}_header({name_upper}DecoderData* data, const uint8_t* buffer, size_t length) {{
    if (length < 4) return false;

    // TODO: 实现具体的{desc}头解析
    printf("[{name_upper} decoder] Parsing {desc} header, data length: %zu\\n", length);

    // 示例：检查魔数
    // if (memcmp(buffer, "{name}_signature", 4) != 0) {{
    //     return false;
    // }}

    return true;
}}

// {name_upper}解码函数
static size_t {name}_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {{
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    {name_upper}DecoderData* {name}_data = ({name_upper}DecoderData*)decoder->private_data;

    // 更新统计
    {name}_data->total_bytes += length;

    // 如果是第一次接收数据，尝试解析头
    if ({name}_data->total_bytes == length) {{
        if (!parse_{name}_header({name}_data, data, length)) {{
            printf("[{name_upper}解码器] 错误：无效的{desc}文件头\\n");
            return 0;
        }}
    }}

    // TODO: 实现具体的{desc}解析逻辑
    printf("[{name_upper}解码器] 处理 %zu 字节，累计 %zu 字节，是否结束: %d\\n",
           length, {name}_data->total_bytes, is_final);

    // 模拟解码输出：简单反转数据作为示例
    size_t output_size = length > output_capacity ? output_capacity : length;
    for (size_t i = 0; i < output_size; i++) {{
        output_buffer[i] = data[output_size - 1 - i];
    }}

    if (is_final) {{
        printf("[{name_upper}解码器] 完成解码\\n");
        return output_size;
    }}

    return 0;  // 流式处理中，等待更多数据
}}

// 获取协议名称
static const char* {name}_decoder_get_protocol(Decoder* decoder) {{
    if (!decoder || !decoder->private_data) return NULL;
    {name_upper}DecoderData* data = ({name_upper}DecoderData*)decoder->private_data;
    return data->protocol;
}}

// 销毁解码器
static void {name}_decoder_destroy(Decoder* decoder) {{
    if (!decoder) return;

    if (decoder->private_data) {{
        {name_upper}DecoderData* data = ({name_upper}DecoderData*)decoder->private_data;
        free(data->buffer);
        free(data);
    }}
    free(decoder);
}}
"""

def generate_struct_definitions(fields):
    """生成结构体定义"""
    structs = []
    for field in fields:
        if isinstance(field, tuple):
            # 嵌套结构体
            struct_name, field_name, field_type = field
            structs.append(f"typedef struct {{\n    uint32_t {field_name}; // {field_type}\n}} {struct_name};")
        else:
            # 简单字段
            structs.append(f"uint32_t {field}; // {field}字段")
    return "\n".join(structs)

def generate_private_fields(fields):
    """生成私有字段"""
    private = []
    for field in fields:
        if isinstance(field, tuple):
            struct_name, field_name, field_type = field
            private.append(f"    {struct_name} {field_name}; // {field_type}")
        else:
            private.append(f"    uint32_t {field}; // {field}字段")
    return "\n".join(private) if private else "    // 暂无特定字段"

def main():
    # 创建目录
    os.makedirs("include/decoders", exist_ok=True)
    os.makedirs("src/decoders/image", exist_ok=True)
    os.makedirs("src/decoders/audio", exist_ok=True)
    os.makedirs("src/decoders/video", exist_ok=True)

    # 生成decoders.h
    with open("include/decoders/decoders.h", "w", encoding="utf-8") as f:
        f.write("#ifndef DECODERS_H\n#define DECODERS_H\n\n")
        f.write('#include "decoder.h"\n\n')
        f.write("#ifdef __cplusplus\nextern \"C\" {\n#endif\n\n")

        # 图片解码器声明
        f.write("// 图片解码器工厂函数\n")
        for fmt, desc, fields in formats["image"]:
            f.write(f"Decoder* {fmt}_decoder_create(void);\n")

        f.write("\n// 音频解码器工厂函数\n")
        for fmt, desc, fields in formats["audio"]:
            f.write(f"Decoder* {fmt}_decoder_create(void);\n")

        f.write("\n// 视频解码器工厂函数\n")
        for fmt, desc, fields in formats["video"]:
            f.write(f"Decoder* {fmt}_decoder_create(void);\n")

        f.write("\n#ifdef __cplusplus\n}\n#endif\n\n")
        f.write("#endif // DECODERS_H\n")

    # 为每种格式生成文件
    for category, format_list in formats.items():
        for fmt, desc, fields in format_list:
            name_upper = fmt.upper()

            # 生成头文件
            header_content = header_template.format(
                uppercase=name_upper,
                name=fmt,
                name_upper=name_upper,
                desc=desc,
                struct_definitions=generate_struct_definitions(fields),
                private_fields=generate_private_fields(fields)
            )

            header_path = f"include/decoders/decode_{fmt}.h"
            with open(header_path, "w", encoding="utf-8") as f:
                f.write(header_content)

            # 生成源文件
            source_content = source_template.format(
                name=fmt,
                name_upper=name_upper,
                desc=desc
            )

            if category == "image":
                source_path = f"src/decoders/image/decode_{fmt}.c"
            elif category == "audio":
                source_path = f"src/decoders/audio/decode_{fmt}.c"
            else:  # video
                source_path = f"src/decoders/video/decode_{fmt}.c"

            with open(source_path, "w", encoding="utf-8") as f:
                f.write(source_content)

            print(f"生成: {header_path}")
            print(f"生成: {source_path}")

    print("\n生成完成！")
    print("总共生成:")
    print(f"  图片解码器: {len(formats['image'])}个")
    print(f"  音频解码器: {len(formats['audio'])}个")
    print(f"  视频解码器: {len(formats['video'])}个")
    print(f"  总计: {sum(len(v) for v in formats.values())}个解码器")

    # 更新示例程序以使用所有解码器
    update_example()

def update_example():
    """更新示例程序以注册所有解码器"""
    example_path = "example/main.c"
    if not os.path.exists(example_path):
        print("警告: 示例程序不存在")
        return

    with open(example_path, "r", encoding="utf-8") as f:
        content = f.read()

    # 查找注册解码器的部分
    # 这里简单添加包含语句和注册代码
    # 实际需要更复杂的更新

    print("请手动更新示例程序以包含所有解码器的注册")

if __name__ == "__main__":
    main()