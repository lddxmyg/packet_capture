#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "framework.h"
#include "dummy_decoder.h"
#include "decoder.h"

// 示例协议检测函数
static ProtocolType example_detector(const uint8_t* data, size_t length) {
    // 简单检测：根据数据内容判断协议
    if (length >= 4) {
        // 模拟JPEG数据：以0xFF开始
        if (data[0] == 0xFF) return PROTOCOL_JPEG;

        // 模拟PNG数据：以0x89开始
        if (data[0] == 0x89) return PROTOCOL_PNG;

        // 模拟H.264数据：包含0x00 0x00 0x00 0x01
        if (length >= 4 && data[0] == 0x00 && data[1] == 0x00 &&
            data[2] == 0x00 && data[3] == 0x01) return PROTOCOL_H264;

        // 模拟AAC数据：以0xFF 0xF0开始
        if (length >= 2 && data[0] == 0xFF && (data[1] & 0xF0) == 0xF0) return PROTOCOL_AAC;
    }

    // 检查是否包含协议标识字符串
    if (length >= 3) {
        if (strstr((const char*)data, "JPEG") != NULL) return PROTOCOL_JPEG;
        if (strstr((const char*)data, "PNG") != NULL) return PROTOCOL_PNG;
        if (strstr((const char*)data, "H264") != NULL) return PROTOCOL_H264;
        if (strstr((const char*)data, "AAC") != NULL) return PROTOCOL_AAC;
        if (strstr((const char*)data, "MP3") != NULL) return PROTOCOL_MP3;
    }

    return PROTOCOL_UNKNOWN;
}

// 创建测试数据包
static uint8_t* create_test_packet(const char* protocol, size_t* packet_size) {
    char buffer[1024];
    size_t size;

    // 根据协议创建不同的测试数据
    if (strcmp(protocol, "jpeg") == 0) {
        snprintf(buffer, sizeof(buffer), "JPEG image data - FF D8 FF E0 END");
        size = strlen(buffer);
    } else if (strcmp(protocol, "png") == 0) {
        snprintf(buffer, sizeof(buffer), "PNG image data - 89 50 4E 47 END");
        size = strlen(buffer);
    } else if (strcmp(protocol, "h264") == 0) {
        snprintf(buffer, sizeof(buffer), "H.264 video data - NALU 00 00 00 01 END");
        size = strlen(buffer);
    } else if (strcmp(protocol, "aac") == 0) {
        snprintf(buffer, sizeof(buffer), "AAC audio data - ADTS frame END");
        size = strlen(buffer);
    } else if (strcmp(protocol, "mp3") == 0) {
        snprintf(buffer, sizeof(buffer), "MP3 audio data - Frame sync END");
        size = strlen(buffer);
    } else {
        snprintf(buffer, sizeof(buffer), "Unknown data END");
        size = strlen(buffer);
    }

    uint8_t* packet = (uint8_t*)malloc(size);
    if (packet) {
        memcpy(packet, buffer, size);
        *packet_size = size;
    }

    return packet;
}

// 主函数
int main() {
    printf("=== 流式音视频解码框架演示 ===\n\n");

    // 1. 创建解码器管理器
    DecoderManager* manager = decoder_manager_create();
    if (!manager) {
        printf("错误：无法创建解码器管理器\n");
        return 1;
    }
    printf("✓ 创建解码器管理器\n");

    // 2. 注册解码器
    decoder_manager_register(manager, "jpeg", jpeg_decoder_create);
    decoder_manager_register(manager, "png", png_decoder_create);
    decoder_manager_register(manager, "h264", h264_decoder_create);
    decoder_manager_register(manager, "aac", aac_decoder_create);
    decoder_manager_register(manager, "mp3", mp3_decoder_create);
    printf("✓ 注册了5个解码器: JPEG, PNG, H.264, AAC, MP3\n");

    // 3. 创建解码器框架
    DecoderFramework* framework = framework_create(manager);
    if (!framework) {
        printf("错误：无法创建解码器框架\n");
        decoder_manager_destroy(manager);
        return 1;
    }
    printf("✓ 创建解码器框架\n");

    // 4. 注册协议检测器
    framework_register_detector(framework, example_detector);
    printf("✓ 注册协议检测器\n\n");

    // 5. 测试数据
    const char* test_protocols[] = {"jpeg", "png", "h264", "aac", "mp3"};
    size_t num_protocols = sizeof(test_protocols) / sizeof(test_protocols[0]);

    printf("开始模拟TCP数据流处理...\n");
    printf("========================================\n");

    for (size_t i = 0; i < num_protocols; i++) {
        printf("\n测试协议: %s\n", test_protocols[i]);
        printf("----------------------------------------\n");

        // 模拟TCP分段：将数据分成3个包
        size_t total_packet_size;
        uint8_t* full_packet = create_test_packet(test_protocols[i], &total_packet_size);

        if (!full_packet) {
            printf("错误：无法创建测试数据包\n");
            continue;
        }

        // 模拟3个TCP分段
        size_t segment_size = total_packet_size / 3;
        if (segment_size == 0) segment_size = 1;

        DataFrame* decoded_frame = NULL;

        for (int segment = 0; segment < 3; segment++) {
            size_t offset = segment * segment_size;
            size_t this_segment_size = segment_size;

            // 最后一个分段包含剩余数据
            if (segment == 2) {
                this_segment_size = total_packet_size - offset;
            }

            if (offset >= total_packet_size) break;

            printf("  分段 %d: %zu 字节 (偏移量: %zu)\n",
                   segment + 1, this_segment_size, offset);

            // 处理数据包
            decoded_frame = framework_process_packet(
                framework,
                full_packet + offset,
                this_segment_size,
                PROTOCOL_UNKNOWN  // 让框架自动检测协议
            );

            if (decoded_frame) {
                printf("  ✓ 解码成功！帧ID: %u, 大小: %zu 字节\n",
                       decoded_frame->frame_id, decoded_frame->length);
                framework_free_dataframe(decoded_frame);
                decoded_frame = NULL;
            }
        }

        free(full_packet);

        if (!decoded_frame) {
            printf("  ⚠ 未产生完整解码帧（可能数据不完整）\n");
        }
    }

    printf("\n========================================\n");
    printf("模拟完成\n\n");

    // 6. 清理资源
    framework_destroy(framework);
    decoder_manager_destroy(manager);

    printf("✓ 释放所有资源\n");
    printf("\n=== 演示结束 ===\n");

    return 0;
}