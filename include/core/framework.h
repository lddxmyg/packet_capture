#ifndef FRAMEWORK_H
#define FRAMEWORK_H

#include "decoder.h"
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// 数据包类型枚举
typedef enum {
    PROTOCOL_UNKNOWN = 0,
    PROTOCOL_JPEG,
    PROTOCOL_PNG,
    PROTOCOL_H264,
    PROTOCOL_H265,
    PROTOCOL_AAC,
    PROTOCOL_MP3,
    PROTOCOL_GIF,
    PROTOCOL_BMP
} ProtocolType;

// 数据帧结构
typedef struct {
    uint8_t* data;          // 数据指针
    size_t length;          // 数据长度
    ProtocolType protocol;  // 协议类型
    uint32_t frame_id;      // 帧ID
    bool is_complete;       // 是否完整帧
    void* user_data;        // 用户数据
} DataFrame;

// 解码器框架
typedef struct DecoderFramework DecoderFramework;

// 创建解码器框架
DecoderFramework* framework_create(DecoderManager* manager);

// 销毁解码器框架
void framework_destroy(DecoderFramework* framework);

// 处理TCP数据包
// packet: TCP数据包
// packet_length: 数据包长度
// protocol: 协议类型（如果已知，否则为PROTOCOL_UNKNOWN）
// 返回处理后的数据帧（需要调用者释放）
DataFrame* framework_process_packet(DecoderFramework* framework,
                                   const uint8_t* packet,
                                   size_t packet_length,
                                   ProtocolType protocol);

// 释放数据帧
void framework_free_dataframe(DataFrame* frame);

// 注册协议检测回调
// 回调函数返回检测到的协议类型，如果无法检测返回PROTOCOL_UNKNOWN
typedef ProtocolType (*ProtocolDetectFunc)(const uint8_t* data, size_t length);
void framework_register_detector(DecoderFramework* framework, ProtocolDetectFunc detector);

#ifdef __cplusplus
}
#endif

#endif // FRAMEWORK_H