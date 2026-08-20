#ifndef DECODER_AMR_H
#define DECODER_AMR_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// AMR解码器创建函数
Decoder* amr_decoder_create(void);

// AMR文件头定义
#define AMR_NB_MAGIC "#!AMR\n"
#define AMR_WB_MAGIC "#!AMR-WB\n"
#define AMR_NB_MAGIC_SIZE 6
#define AMR_WB_MAGIC_SIZE 9

// AMR帧大小表 (AMR-NB, 字节)
static const uint8_t amr_nb_frame_sizes[16] = {
    12, 13, 15, 17, 19, 20, 26, 31, 5, 0, 0, 0, 0, 0, 0, 0
};

// AMR帧大小表 (AMR-WB, 字节)
static const uint8_t amr_wb_frame_sizes[16] = {
    17, 23, 32, 36, 40, 46, 50, 58, 60, 5, 0, 0, 0, 0, 0, 0
};

// AMR解码器状态定义
typedef enum {
    AMR_STATE_MAGIC,          // 等待魔数
    AMR_STATE_FRAME_HEADER,   // 等待帧头
    AMR_STATE_FRAME_DATA,     // 处理帧数据
    AMR_STATE_COMPLETE,       // 解析完成
    AMR_STATE_ERROR           // 错误状态
} AMRDecoderState;

// AMR解码器私有数据
typedef struct {
    char protocol[16];        // 协议名称
    size_t total_bytes;       // 已处理总字节数
    uint8_t* buffer;          // 缓冲区
    size_t buffer_size;       // 缓冲区大小
    size_t buffer_capacity;   // 缓冲区容量

    // AMR文件信息
    uint8_t is_wideband;      // 是否为宽带AMR (AMR-WB)
    uint8_t has_magic;        // 是否已解析魔数
    uint32_t frame_count;     // 帧数量
    uint8_t current_mode;     // 当前帧模式
    uint8_t current_quality;  // 当前帧质量指示
    size_t current_frame_size; // 当前帧大小

    // 状态机状态
    AMRDecoderState state;    // 当前解码状态
    size_t frame_data_received; // 当前帧已接收的数据字节数
} AMRDecoderData;

// 状态处理函数类型
typedef bool (*AMRStateHandler)(AMRDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 状态机条目
typedef struct {
    AMRDecoderState state;
    AMRStateHandler handler;
} AMRStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif // DECODER_AMR_H
