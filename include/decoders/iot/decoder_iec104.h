#ifndef DECODER_IEC104_H
#define DECODER_IEC104_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

Decoder* iec104_decoder_create(void);

/* IEC 60870-5-104 常量 */
#define IEC104_START_BYTE       0x68
#define IEC104_DEFAULT_PORT     2404
#define IEC104_HEADER_SIZE      2    /* start(1) + length(1) */
#define IEC104_CTRL_SIZE        4    /* 4 control octets */
#define IEC104_MIN_APDU_SIZE    4    /* control field only (U/S frame) */
#define IEC104_MAX_APDU_SIZE    253  /* max APDU length */
#define IEC104_ASDU_HEADER_SIZE 6    /* type(1)+vsq(1)+cot(2)+common_addr(2) */
#define IEC104_IOA_SIZE         3    /* 3-byte IOA */

/* 帧类型 */
typedef enum {
    IEC104_FRAME_I = 0,  /* Information transfer */
    IEC104_FRAME_S = 1,  /* Supervisory */
    IEC104_FRAME_U = 3   /* Unnumbered */
} Iec104FrameType;

/* U-frame 功能类型 */
typedef enum {
    IEC104_U_STARTDT_ACT = 0x04,
    IEC104_U_STARTDT_CON = 0x08,
    IEC104_U_STOPDT_ACT  = 0x10,
    IEC104_U_STOPDT_CON  = 0x20,
    IEC104_U_TESTFR_ACT  = 0x40,
    IEC104_U_TESTFR_CON  = 0x80
} Iec104UFrameFunc;

/* 常用 Type ID */
#define IEC104_TID_M_SP_NA_1   1    /* 单点信息 */
#define IEC104_TID_M_DP_NA_1   3    /* 双点信息 */
#define IEC104_TID_M_ST_NA_1   5    /* 步位置信息 */
#define IEC104_TID_M_BO_NA_1   7    /* 32位串 */
#define IEC104_TID_M_ME_NA_1   9    /* 归一化测量值 */
#define IEC104_TID_M_ME_NB_1   11   /* 标度化测量值 */
#define IEC104_TID_M_ME_NC_1   13   /* 短浮点测量值 */
#define IEC104_TID_M_IT_NA_1   15   /* 累计量 */
#define IEC104_TID_M_SP_TB_1   30   /* 带时标单点 */
#define IEC104_TID_M_DP_TB_1   31   /* 带时标双点 */
#define IEC104_TID_C_SC_NA_1   45   /* 单命令 */
#define IEC104_TID_C_DC_NA_1   46   /* 双命令 */
#define IEC104_TID_C_RC_NA_1   47   /* 步调节命令 */
#define IEC104_TID_C_SE_NA_1   48   /* 归一化设定值 */
#define IEC104_TID_C_SE_NB_1   49   /* 标度化设定值 */
#define IEC104_TID_C_SE_NC_1   50   /* 短浮点设定值 */
#define IEC104_TID_C_SC_TA_1   58   /* 带时标单命令 */
#define IEC104_TID_C_IC_NA_1   100  /* 总召唤 */
#define IEC104_TID_C_CI_NA_1   101  /* 计数量召唤 */
#define IEC104_TID_C_RD_NA_1   102  /* 读命令 */
#define IEC104_TID_C_CS_NA_1   103  /* 时钟同步 */
#define IEC104_TID_C_TS_NA_1   104  /* 测试命令 */
#define IEC104_TID_C_RP_NA_1   105  /* 复位进程 */

/* 传送原因 (Cause of Transmission) */
#define IEC104_COT_PERIODIC     1
#define IEC104_COT_BACKGROUND   2
#define IEC104_COT_SPONTANEOUS  3
#define IEC104_COT_INITIALIZED  4
#define IEC104_COT_REQUEST      5
#define IEC104_COT_ACTIVATION   6
#define IEC104_COT_ACT_CON      7
#define IEC104_COT_DEACTIVATION 8
#define IEC104_COT_DEACT_CON    9
#define IEC104_COT_ACT_TERM     10
#define IEC104_COT_INTERROGATED 20

/* 解码器状态 */
typedef enum {
    IEC104_STATE_START,         /* 等待起始字节 0x68 */
    IEC104_STATE_LENGTH,        /* 等待APDU长度 */
    IEC104_STATE_CONTROL,       /* 等待控制域(4字节) */
    IEC104_STATE_ASDU,          /* 等待ASDU数据 */
    IEC104_STATE_COMPLETE,      /* 帧解析完成 */
    IEC104_STATE_ERROR          /* 错误状态 */
} Iec104State;

/* ASDU 解析详情 */
typedef struct {
    uint8_t  type_id;
    uint8_t  vsq;
    uint8_t  num_objects;
    bool     sq;              /* 顺序标志 */
    uint8_t  cot;             /* 传送原因 */
    bool     test_bit;        /* 测试位 */
    bool     pn_bit;          /* 肯定/否定确认 */
    uint8_t  originator_addr; /* 源发地址 */
    uint16_t common_addr;     /* 公共地址 */
    uint32_t ioa;             /* 信息对象地址(第一个) */
    uint8_t  data[240];       /* 信息对象数据 */
    size_t   data_length;
} Iec104AsduInfo;

/* 状态处理函数类型 */
typedef struct Iec104DecoderData_ Iec104DecoderData;
typedef bool (*Iec104StateHandler)(Iec104DecoderData* data,
                                    const uint8_t* buffer, size_t buffer_size, size_t* offset);

/* 状态机条目 */
typedef struct {
    Iec104State state;
    Iec104StateHandler handler;
} Iec104StateMachineEntry;

/* IEC 104 解码器私有数据 */
struct Iec104DecoderData_ {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    /* 状态机 */
    Iec104State state;

    /* 当前帧信息 */
    uint8_t apdu_length;        /* APDU长度 */
    Iec104FrameType frame_type;
    uint8_t control[4];         /* 控制域 */
    size_t control_received;

    /* I-frame 序号 */
    uint16_t send_seq;
    uint16_t recv_seq;

    /* U-frame 功能 */
    uint8_t u_function;

    /* ASDU */
    Iec104AsduInfo asdu;
    size_t asdu_expected;       /* 期望的ASDU字节数 */
    size_t asdu_received;
    uint8_t asdu_buffer[IEC104_MAX_APDU_SIZE];

    /* 会话状态 */
    bool started;               /* STARTDT已激活 */

    /* 统计 */
    uint32_t frame_count;
    uint32_t i_frame_count;
    uint32_t s_frame_count;
    uint32_t u_frame_count;
    uint32_t error_count;
};

#ifdef __cplusplus
}
#endif

#endif /* DECODER_IEC104_H */
