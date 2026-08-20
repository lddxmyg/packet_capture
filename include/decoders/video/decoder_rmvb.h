#ifndef DECODER_RMVB_H
#define DECODER_RMVB_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// RMVB解码器创建函数
Decoder* rmvb_decoder_create(void);

// RealMedia块类型定义 (4字节FourCC)
#define RM_CHUNK_RMF   0x2E524D46  // ".RMF"
#define RM_CHUNK_PROP  0x50524F50  // "PROP"
#define RM_CHUNK_MDPR  0x4D445052  // "MDPR"
#define RM_CHUNK_DATA  0x44415441  // "DATA"
#define RM_CHUNK_INDX  0x494E4458  // "INDX"

// RealMedia块头 (10字节)
#pragma pack(push, 1)
typedef struct {
    uint32_t type;            // 块类型 (FourCC, 大端)
    uint32_t size;            // 块大小 (大端)
    uint16_t version;         // 版本号 (大端)
} RmChunkHeader;
#pragma pack(pop)

// RMVB解码器状态定义
typedef enum {
    RMVB_STATE_CHUNK_HEADER,  // 等待块头 (10字节)
    RMVB_STATE_CHUNK_DATA,    // 处理块数据
    RMVB_STATE_COMPLETE,      // 解析完成
    RMVB_STATE_ERROR          // 错误状态
} RMVBDecoderState;

// RMVB解码器私有数据
typedef struct {
    char protocol[16];        // 协议名称
    size_t total_bytes;       // 已处理总字节数
    uint8_t* buffer;          // 缓冲区
    size_t buffer_size;       // 缓冲区大小
    size_t buffer_capacity;   // 缓冲区容量

    // RealMedia文件信息
    uint8_t has_rmf;          // 是否有RMF头
    uint8_t has_prop;         // 是否有PROP块
    uint8_t has_data;         // 是否有DATA块
    uint32_t chunk_count;     // 块数量

    // 状态机状态
    RMVBDecoderState state;   // 当前解码状态
    RmChunkHeader current_chunk; // 当前块头
    size_t chunk_data_received; // 当前块已接收的数据字节数
} RMVBDecoderData;

// 状态处理函数类型
typedef bool (*RMVBStateHandler)(RMVBDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 状态机条目
typedef struct {
    RMVBDecoderState state;
    RMVBStateHandler handler;
} RMVBStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif // DECODER_RMVB_H
