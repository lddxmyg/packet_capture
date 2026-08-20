#ifndef DECODER_TELNET_H
#define DECODER_TELNET_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// TELNET解码器创建函数
Decoder* telnet_decoder_create(void);

// TELNET端口
#define TELNET_PORT 23

// TELNET IAC命令 (Interpret As Command)
#define TELNET_IAC   0xFF  // 命令解释符
#define TELNET_SE    240   // 子协商结束
#define TELNET_NOP   241   // 空操作
#define TELNET_DM    242   // 数据标记
#define TELNET_BRK   243   // 中断
#define TELNET_IP    244   // 中断进程
#define TELNET_AO    245   // 中止输出
#define TELNET_AYT   246   // 对方是否还在运行
#define TELNET_EC    247   // 擦除字符
#define TELNET_EL    248   // 擦除行
#define TELNET_GA    249   // 继续进行
#define TELNET_SB    250   // 子协商开始
#define TELNET_WILL  251   // 发送方希望启用选项
#define TELNET_WONT  252   // 发送方拒绝启用选项
#define TELNET_DO    253   // 发送方希望对方启用选项
#define TELNET_DONT  254   // 发送方希望对方禁用选项

// TELNET选项
#define TELNET_OPT_BINARY        0   // 二进制传输
#define TELNET_OPT_ECHO          1   // 回显
#define TELNET_OPT_RECONNECTION  2   // 重连
#define TELNET_OPT_SGA           3   // 抑制继续进行
#define TELNET_OPT_NAMS          4   // 近似消息大小协商
#define TELNET_OPT_STATUS        5   // 状态
#define TELNET_OPT_TIMING_MARK   6   // 定时标记
#define TELNET_OPT_NAOCRD        10  // 输出回车处理
#define TELNET_OPT_NAOHTS        11  // 输出水平制表位
#define TELNET_OPT_NAOHTD        12  // 输出水平制表位处理
#define TELNET_OPT_NAOFFD        13  // 输出换页处理
#define TELNET_OPT_NAOVTS        14  // 输出垂直制表位
#define TELNET_OPT_NAOVTD        15  // 输出垂直制表位处理
#define TELNET_OPT_NAOLFD        16  // 输出换行处理
#define TELNET_OPT_EXTENDED_ASCII 17 // 扩展ASCII
#define TELNET_OPT_LOGOUT        18  // 注销
#define TELNET_OPT_TERMINAL_TYPE 24  // 终端类型
#define TELNET_OPT_NAWS          31  // 窗口大小协商
#define TELNET_OPT_TERMINAL_SPEED 32 // 终端速度
#define TELNET_OPT_FLOW_CONTROL  33  // 远程流量控制
#define TELNET_OPT_LINEMODE      34  // 行模式
#define TELNET_OPT_AUTHENTICATION 37 // 认证
#define TELNET_OPT_ENCRYPTION    38  // 加密
#define TELNET_OPT_NEW_ENVIRON   39  // 新环境变量

// TELNET解码器状态
typedef enum {
    TELNET_STATE_DATA,            // 解析普通数据
    TELNET_STATE_IAC,             // 收到IAC命令字节
    TELNET_STATE_COMMAND,         // 解析命令/选项协商
    TELNET_STATE_SUBNEGOTIATION,  // 解析子协商数据
    TELNET_STATE_COMPLETE,        // 解析完成
    TELNET_STATE_ERROR            // 错误状态
} TelnetState;

// TELNET命令结构
typedef struct TelnetCommand {
    uint8_t command;              // 命令字节
    uint8_t option;               // 选项字节 (用于WILL/WONT/DO/DONT)
    struct TelnetCommand* next;
} TelnetCommand;

// TELNET子协商选项结构
typedef struct TelnetSuboption {
    uint8_t option;               // 选项类型
    uint8_t* data;                // 子协商数据
    size_t data_len;              // 数据长度
    struct TelnetSuboption* next;
} TelnetSuboption;

// TELNET解码器私有数据
typedef struct {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    // 状态机状态
    TelnetState state;
    size_t offset;

    // 当前解析的命令列表
    TelnetCommand* commands;

    // 当前解析的子协商列表
    TelnetSuboption* suboptions;

    // 子协商临时缓冲区
    uint8_t* sub_buffer;
    size_t sub_buffer_size;
    size_t sub_buffer_capacity;
    uint8_t current_sub_option;

    // 普通数据缓冲区
    uint8_t* data_buffer;
    size_t data_buffer_size;
    size_t data_buffer_capacity;

    // 统计信息
    uint32_t command_count;
    uint32_t suboption_count;
    uint32_t data_bytes;
    uint32_t error_count;
} TelnetDecoderData;

// 状态处理函数类型
typedef bool (*TelnetStateHandler)(TelnetDecoderData* data);

// 状态机条目
typedef struct {
    TelnetState state;
    TelnetStateHandler handler;
} TelnetStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif /* DECODER_TELNET_H */
