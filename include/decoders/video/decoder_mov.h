#ifndef DECODER_MOV_H
#define DECODER_MOV_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// MOV解码器创建函数
Decoder* mov_decoder_create(void);

// MOV/MP4 Box类型定义 (FourCC)
#define MOV_BOX_FTYP  0x66747970  // "ftyp" - File Type Box
#define MOV_BOX_MOOV  0x6D6F6F76  // "moov" - Movie Box
#define MOV_BOX_MDAT  0x6D646174  // "mdat" - Media Data Box
#define MOV_BOX_TRAK  0x7472616B  // "trak" - Track Box
#define MOV_BOX_MDIA  0x6D646961  // "mdia" - Media Box
#define MOV_BOX_MINF  0x6D696E66  // "minf" - Media Information Box
#define MOV_BOX_STBL  0x7374626C  // "stbl" - Sample Table Box
#define MOV_BOX_MVHD  0x6D766864  // "mvhd" - Movie Header Box
#define MOV_BOX_TKHD  0x746B6864  // "tkhd" - Track Header Box
#define MOV_BOX_MDHD  0x6D646864  // "mdhd" - Media Header Box
#define MOV_BOX_HDLR  0x68646C72  // "hdlr" - Handler Reference Box
#define MOV_BOX_STSD  0x73747364  // "stsd" - Sample Description Box
#define MOV_BOX_STTS  0x73747473  // "stts" - Time-to-Sample Box
#define MOV_BOX_STSC  0x73747363  // "stsc" - Sample-to-Chunk Box
#define MOV_BOX_STSZ  0x7374737A  // "stsz" - Sample Size Box
#define MOV_BOX_STCO  0x7374636F  // "stco" - Chunk Offset Box

// MOV Box头结构 (8字节或16字节)
#pragma pack(push, 1)
typedef struct {
    uint32_t size;      // Box大小 (大端)，如果为1则使用largesize
    uint32_t type;      // Box类型 (FourCC, 大端)
} MovBoxHeader;
#pragma pack(pop)

// MOV解码器状态定义
typedef enum {
    MOV_STATE_BOX_HEADER,   // 等待Box头 (8字节)
    MOV_STATE_BOX_DATA,     // 处理Box数据
    MOV_STATE_COMPLETE,     // 解析完成
    MOV_STATE_ERROR         // 错误状态
} MOVDecoderState;

// MOV解码器私有数据
typedef struct {
    char protocol[16];        // 协议名称
    size_t total_bytes;       // 已处理总字节数
    uint8_t* buffer;          // 缓冲区
    size_t buffer_size;       // 缓冲区大小
    size_t buffer_capacity;   // 缓冲区容量

    // MOV文件信息
    uint8_t has_ftyp;         // 是否有ftyp box
    uint8_t has_moov;         // 是否有moov box
    uint8_t has_mdat;         // 是否有mdat box
    uint32_t box_count;       // Box数量

    // 状态机状态
    MOVDecoderState state;    // 当前解码状态
    MovBoxHeader current_box; // 当前Box头
    uint64_t current_box_size; // 当前Box大小 (支持largesize)
    size_t box_data_received; // 当前Box已接收的数据字节数
} MOVDecoderData;

// 状态处理函数类型
typedef bool (*MOVStateHandler)(MOVDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 状态机条目
typedef struct {
    MOVDecoderState state;
    MOVStateHandler handler;
} MOVStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif // DECODER_MOV_H
