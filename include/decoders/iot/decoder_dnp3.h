#ifndef DECODER_DNP3_H
#define DECODER_DNP3_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

Decoder* dnp3_decoder_create(void);

/* DNP3 常量 */
#define DNP3_START_BYTES_0      0x05
#define DNP3_START_BYTES_1      0x64
#define DNP3_DEFAULT_PORT       20000
#define DNP3_LINK_HEADER_SIZE   10   /* start(2)+len(1)+ctrl(1)+dest(2)+src(2)+crc(2) */
#define DNP3_MAX_FRAME_SIZE     292  /* 10 + 282 (max data blocks) */
#define DNP3_DATA_BLOCK_SIZE    16   /* data bytes per block */
#define DNP3_BLOCK_CRC_SIZE     2

/* 功能码 */
#define DNP3_FC_CONFIRM             0x00
#define DNP3_FC_READ                0x01
#define DNP3_FC_WRITE               0x02
#define DNP3_FC_SELECT              0x03
#define DNP3_FC_OPERATE             0x04
#define DNP3_FC_DIRECT_OPERATE      0x05
#define DNP3_FC_DIRECT_OPERATE_NR   0x06
#define DNP3_FC_IMMED_FREEZE        0x07
#define DNP3_FC_IMMED_FREEZE_NR     0x08
#define DNP3_FC_FREEZE_CLEAR        0x09
#define DNP3_FC_FREEZE_CLEAR_NR     0x0A
#define DNP3_FC_FREEZE_AT_TIME      0x0B
#define DNP3_FC_FREEZE_AT_TIME_NR   0x0C
#define DNP3_FC_COLD_RESTART        0x0D
#define DNP3_FC_WARM_RESTART        0x0E
#define DNP3_FC_INIT_DATA           0x0F
#define DNP3_FC_INIT_APP            0x10
#define DNP3_FC_START_APP           0x11
#define DNP3_FC_STOP_APP            0x12
#define DNP3_FC_DISABLE_UNSOL       0x15
#define DNP3_FC_ENABLE_UNSOL        0x16
#define DNP3_FC_ASSIGN_CLASS        0x17
#define DNP3_FC_DELAY_MEASURE       0x18
#define DNP3_FC_RESPONSE            0x81
#define DNP3_FC_UNSOLICITED_RESP    0x82

/* 解码器状态 */
typedef enum {
    DNP3_STATE_START,           /* 等待起始字节 0x0564 */
    DNP3_STATE_LINK_HEADER,     /* 解析链路层头 */
    DNP3_STATE_DATA_BLOCKS,     /* 收集数据块 */
    DNP3_STATE_COMPLETE,        /* 帧解析完成 */
    DNP3_STATE_ERROR            /* 错误状态 */
} Dnp3State;

/* 链路层信息 */
typedef struct {
    uint8_t  length;
    uint8_t  control;
    bool     dir;           /* 方向位 */
    bool     prm;           /* 主站位 */
    bool     fcb;           /* 帧计数位 */
    bool     fcv;           /* 帧计数有效位 */
    uint8_t  link_fc;       /* 链路功能码 */
    uint16_t destination;
    uint16_t source;
    uint16_t crc;
} Dnp3LinkHeader;

/* 传输层信息 */
typedef struct {
    bool     fir;           /* 首段 */
    bool     fin;           /* 末段 */
    uint8_t  sequence;
} Dnp3TransportHeader;

/* 应用层信息 */
typedef struct {
    uint8_t  control;
    bool     fir;
    bool     fin;
    bool     con;           /* 确认请求 */
    bool     uns;           /* 非请求 */
    uint8_t  sequence;
    uint8_t  function_code;
    uint16_t iin;           /* 内部指示 (仅响应) */
    bool     has_iin;
} Dnp3ApplicationHeader;

/* 对象头信息 */
typedef struct {
    uint8_t  group;
    uint8_t  variation;
    uint8_t  qualifier;
    uint8_t  range_code;
    uint16_t start;
    uint16_t stop;
    uint16_t count;
} Dnp3ObjectHeader;

/* 状态处理函数类型 */
typedef struct Dnp3DecoderData_ Dnp3DecoderData;
typedef bool (*Dnp3StateHandler)(Dnp3DecoderData* data,
                                  const uint8_t* buffer, size_t buffer_size, size_t* offset);

typedef struct {
    Dnp3State state;
    Dnp3StateHandler handler;
} Dnp3StateMachineEntry;

/* DNP3 解码器私有数据 */
struct Dnp3DecoderData_ {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    /* 状态机 */
    Dnp3State state;
    size_t start_received;      /* 起始字节接收计数 */

    /* 链路层 */
    Dnp3LinkHeader link;
    uint8_t link_header_buf[8]; /* len+ctrl+dest+src (不含start和crc) */
    size_t link_header_received;
    size_t link_crc_received;
    uint8_t link_crc_buf[2];

    /* 数据块 */
    size_t data_expected;       /* 期望的数据字节数(含CRC) */
    size_t data_received;
    uint8_t raw_data[DNP3_MAX_FRAME_SIZE];

    /* 剥离CRC后的数据 */
    uint8_t stripped_data[256];
    size_t stripped_len;

    /* 传输层 */
    Dnp3TransportHeader transport;

    /* 应用层 */
    Dnp3ApplicationHeader app;

    /* 对象头 */
    Dnp3ObjectHeader objects[16];
    size_t object_count;

    /* 统计 */
    uint32_t frame_count;
    uint32_t request_count;
    uint32_t response_count;
    uint32_t error_count;
};

#ifdef __cplusplus
}
#endif

#endif /* DECODER_DNP3_H */
