#include "framework.h"
#include "decoder.h"
#include "memory_stats.h"
#include "memory_stats_helper.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 框架内部结构
struct DecoderFramework {
    DecoderManager* manager;
    ProtocolDetectFunc detector;
    struct {
        Decoder* decoder;
        ProtocolType protocol;
        uint8_t* buffer;
        size_t buffer_size;
        size_t buffer_capacity;
        uint32_t frame_id;
    } current_frame;
};

// 创建解码器框架
DecoderFramework* framework_create(DecoderManager* manager) {
    // 初始化内存统计系统
    memory_stats_init();

    DECODER_CATEGORY_BEGIN(MEM_CATEGORY_FRAMEWORK);

    DecoderFramework* framework = (DecoderFramework*)DECODER_MALLOC(sizeof(DecoderFramework));
    if (!framework) {
        DECODER_CATEGORY_END();
        return NULL;
    }

    framework->manager = manager;
    framework->detector = NULL;
    framework->current_frame.decoder = NULL;
    framework->current_frame.protocol = PROTOCOL_UNKNOWN;
    framework->current_frame.buffer = NULL;
    framework->current_frame.buffer_size = 0;
    framework->current_frame.buffer_capacity = 0;
    framework->current_frame.frame_id = 0;

    DECODER_CATEGORY_END();
    return framework;
}

// 销毁解码器框架
void framework_destroy(DecoderFramework* framework) {
    if (!framework) return;

    DECODER_CATEGORY_BEGIN(MEM_CATEGORY_FRAMEWORK);

    // 清理当前帧数据
    if (framework->current_frame.decoder) {
        decoder_destroy(framework->current_frame.decoder);
    }
    DECODER_FREE(framework->current_frame.buffer);
    DECODER_FREE(framework);

    DECODER_CATEGORY_END();
}

// 扩展缓冲区
static bool expand_buffer(DecoderFramework* framework, size_t needed_size) {
    if (framework->current_frame.buffer_capacity >= needed_size) {
        return true;
    }

    size_t new_capacity = framework->current_frame.buffer_capacity * 2;
    if (new_capacity < needed_size) {
        new_capacity = needed_size + 1024;  // 额外1KB
    }

    uint8_t* new_buffer = (uint8_t*)DECODER_REALLOC(framework->current_frame.buffer, new_capacity);
    if (!new_buffer) return false;

    framework->current_frame.buffer = new_buffer;
    framework->current_frame.buffer_capacity = new_capacity;
    return true;
}

// 协议类型转字符串
static const char* protocol_to_string(ProtocolType protocol) {
    switch (protocol) {
        case PROTOCOL_JPEG: return "jpeg";
        case PROTOCOL_PNG: return "png";
        case PROTOCOL_H264: return "h264";
        case PROTOCOL_H265: return "h265";
        case PROTOCOL_AAC: return "aac";
        case PROTOCOL_MP3: return "mp3";
        case PROTOCOL_GIF: return "gif";
        case PROTOCOL_BMP: return "bmp";
        default: return NULL;
    }
}

// 检测协议类型
static ProtocolType detect_protocol(DecoderFramework* framework, const uint8_t* data, size_t length) {
    // 首先使用注册的检测器
    if (framework->detector) {
        ProtocolType detected = framework->detector(data, length);
        if (detected != PROTOCOL_UNKNOWN) {
            return detected;
        }
    }

    // 简单的基于魔数的检测
    if (length >= 2) {
        // JPEG: FF D8
        if (data[0] == 0xFF && data[1] == 0xD8) return PROTOCOL_JPEG;

        // PNG: 89 50 4E 47 0D 0A 1A 0A
        if (length >= 8 && data[0] == 0x89 && data[1] == 0x50 &&
            data[2] == 0x4E && data[3] == 0x47 &&
            data[4] == 0x0D && data[5] == 0x0A &&
            data[6] == 0x1A && data[7] == 0x0A) return PROTOCOL_PNG;

        // GIF: "GIF87a" or "GIF89a"
        if (length >= 6 && data[0] == 'G' && data[1] == 'I' && data[2] == 'F' &&
            data[3] == '8' && (data[4] == '7' || data[4] == '9') && data[5] == 'a') return PROTOCOL_GIF;

        // BMP: "BM"
        if (length >= 2 && data[0] == 'B' && data[1] == 'M') return PROTOCOL_BMP;
    }

    // H.264/H.265 NALU检测 (简化)
    if (length >= 4) {
        uint32_t start_code = (data[0] << 24) | (data[1] << 16) | (data[2] << 8) | data[3];
        if (start_code == 0x00000001) {
            if (length >= 5) {
                uint8_t nalu_type = data[4] & 0x1F;
                // 简单判断：H.264 NALU类型在1-23之间
                if (nalu_type >= 1 && nalu_type <= 23) return PROTOCOL_H264;
                // H.265 NALU类型在0-63之间，但需要更多检测
            }
        }
    }

    // AAC ADTS帧检测
    if (length >= 2) {
        // ADTS帧同步字: 0xFFF
        if ((data[0] & 0xFF) == 0xFF && (data[1] & 0xF0) == 0xF0) return PROTOCOL_AAC;
    }

    return PROTOCOL_UNKNOWN;
}

// 处理TCP数据包
DataFrame* framework_process_packet(DecoderFramework* framework,
                                   const uint8_t* packet,
                                   size_t packet_length,
                                   ProtocolType protocol) {
    if (!framework || !packet || packet_length == 0) return NULL;

    // 如果协议未知，尝试检测
    if (protocol == PROTOCOL_UNKNOWN) {
        protocol = detect_protocol(framework, packet, packet_length);
        if (protocol == PROTOCOL_UNKNOWN) {
            // 无法识别协议
            return NULL;
        }
    }

    // 检查是否需要创建新的解码器
    if (!framework->current_frame.decoder ||
        framework->current_frame.protocol != protocol) {

        // 销毁旧的解码器
        if (framework->current_frame.decoder) {
            decoder_destroy(framework->current_frame.decoder);
            framework->current_frame.decoder = NULL;
        }

        // 创建新的解码器
        const char* protocol_str = protocol_to_string(protocol);
        if (!protocol_str) return NULL;

        framework->current_frame.decoder = decoder_manager_create_decoder(framework->manager, protocol_str);
        if (!framework->current_frame.decoder) {
            return NULL;
        }

        // 初始化解码器
        if (!decoder_init(framework->current_frame.decoder)) {
            decoder_destroy(framework->current_frame.decoder);
            framework->current_frame.decoder = NULL;
            return NULL;
        }

        framework->current_frame.protocol = protocol;
        framework->current_frame.buffer_size = 0;
        framework->current_frame.frame_id++;
    }

    // 扩展缓冲区以容纳当前数据
    size_t needed_size = framework->current_frame.buffer_size + packet_length;
    if (!expand_buffer(framework, needed_size)) {
        return NULL;
    }

    // 复制数据到缓冲区
    memcpy(framework->current_frame.buffer + framework->current_frame.buffer_size,
           packet, packet_length);
    framework->current_frame.buffer_size += packet_length;

    // 尝试解码（这里简化处理，假设每个包都是完整帧的一部分）
    // 在实际应用中，需要根据协议判断帧边界
    size_t output_buf_size = 1024 * 1024;  // 1MB输出缓冲区
    uint8_t* output_buffer = (uint8_t*)DECODER_MALLOC(output_buf_size);
    if (!output_buffer) return NULL;

    size_t decoded_size = decoder_decode(framework->current_frame.decoder,
                                        framework->current_frame.buffer,
                                        framework->current_frame.buffer_size,
                                        true,  // 假设这是最后一个包
                                        output_buffer,
                                        output_buf_size);

    if (decoded_size > 0) {
        // 创建数据帧
        DataFrame* frame = (DataFrame*)DECODER_MALLOC(sizeof(DataFrame));
        if (!frame) { DECODER_FREE(output_buffer); return NULL; }

        frame->data = (uint8_t*)DECODER_MALLOC(decoded_size);
        if (!frame->data) {
            DECODER_FREE(frame);
            DECODER_FREE(output_buffer);
            return NULL;
        }

        memcpy(frame->data, output_buffer, decoded_size);
        frame->length = decoded_size;
        frame->protocol = protocol;
        frame->frame_id = framework->current_frame.frame_id;
        frame->is_complete = true;
        frame->user_data = NULL;

        // 重置当前帧状态
        framework->current_frame.buffer_size = 0;
        decoder_reset(framework->current_frame.decoder);

        DECODER_FREE(output_buffer);
        return frame;
    }

    DECODER_FREE(output_buffer);
    return NULL;
}

// 释放数据帧
void framework_free_dataframe(DataFrame* frame) {
    if (frame) {
        DECODER_FREE(frame->data);
        DECODER_FREE(frame);
    }
}

// 注册协议检测回调
void framework_register_detector(DecoderFramework* framework, ProtocolDetectFunc detector) {
    if (framework) {
        framework->detector = detector;
    }
}