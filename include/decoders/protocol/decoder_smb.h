#ifndef DECODER_SMB_H
#define DECODER_SMB_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// SMB解码器创建函数
Decoder* smb_decoder_create(void);

// 设置文件提取的会话信息和保存目录
void smb_decoder_set_file_output(Decoder* decoder,
                                 uint32_t src_ip, uint16_t src_port,
                                 uint32_t dst_ip, uint16_t dst_port,
                                 const char* save_dir);
void smb_decoder_set_default_save_dir(const char* dir);

// 链接两个SMB解码器共享文件状态 (请求方向和响应方向)
void smb_decoder_link_shared(Decoder* a, Decoder* b);

// SMB端口
#define SMB_DIRECT_PORT  445  // SMB直连端口
#define SMB_NETBIOS_PORT 139  // NetBIOS over TCP端口

// SMB协议版本
#define SMB_VERSION_1 1
#define SMB_VERSION_2 2
#define SMB_VERSION_3 3

// SMB1 头部大小和魔数
#define SMB1_HEADER_SIZE 32

// SMB1 命令码 (文件操作相关)
#define SMB1_COM_CLOSE            0x04  // SMB_COM_CLOSE
#define SMB1_COM_READ_ANDX        0x2E  // SMB_COM_READ_ANDX
#define SMB1_COM_WRITE_ANDX       0x2F  // SMB_COM_WRITE_ANDX
#define SMB1_COM_NT_CREATE_ANDX   0xA2  // SMB_COM_NT_CREATE_ANDX

// SMB1 Flags 位定义
#define SMB1_FLAGS_RESPONSE       0x80  // Flags[0] bit 7 = 响应
#define SMB1_FLAGS2_UNICODE       0x8000 // Flags2[15] = Unicode文件名

// SMB协议签名(魔数)
#define SMB1_MAGIC_0 0xFF  // SMB1头部魔数第1字节
#define SMB1_MAGIC_1 'S'   // SMB1头部魔数第2字节
#define SMB1_MAGIC_2 'M'   // SMB1头部魔数第3字节
#define SMB1_MAGIC_3 'B'   // SMB1头部魔数第4字节

#define SMB2_MAGIC_0 0xFE  // SMB2头部魔数第1字节
#define SMB2_MAGIC_1 'S'   // SMB2头部魔数第2字节
#define SMB2_MAGIC_2 'M'   // SMB2头部魔数第3字节
#define SMB2_MAGIC_3 'B'   // SMB2头部魔数第4字节

// SMB2头部长度
#define SMB2_HEADER_SIZE 64

// SMB2命令码
#define SMB2_CMD_NEGOTIATE       0   // 协商
#define SMB2_CMD_SESSION_SETUP   1   // 会话建立
#define SMB2_CMD_LOGOFF          2   // 注销
#define SMB2_CMD_TREE_CONNECT    3   // 树连接
#define SMB2_CMD_TREE_DISCONNECT 4   // 树断开
#define SMB2_CMD_CREATE          5   // 创建
#define SMB2_CMD_CLOSE           6   // 关闭
#define SMB2_CMD_FLUSH           7   // 刷新
#define SMB2_CMD_READ            8   // 读取
#define SMB2_CMD_WRITE           9   // 写入
#define SMB2_CMD_LOCK            10  // 锁定
#define SMB2_CMD_IOCTL           11  // IO控制
#define SMB2_CMD_CANCEL          12  // 取消
#define SMB2_CMD_ECHO            13  // 回显
#define SMB2_CMD_QUERY_DIRECTORY 14  // 查询目录
#define SMB2_CMD_CHANGE_NOTIFY   15  // 变更通知
#define SMB2_CMD_QUERY_INFO      16  // 查询信息
#define SMB2_CMD_SET_INFO        17  // 设置信息
#define SMB2_CMD_OPLOCK_BREAK    18  // 机会锁中断

// SMB解码器状态
typedef enum {
    SMB_STATE_HEADER,        // 解析SMB头部
    SMB_STATE_NEGOTIATE,     // 解析协商请求/响应
    SMB_STATE_SESSION_SETUP, // 解析会话建立
    SMB_STATE_TREE_CONNECT,  // 解析树连接
    SMB_STATE_COMMAND,       // 解析命令
    SMB_STATE_PAYLOAD,       // 解析负载数据
    SMB_STATE_COMPLETE,      // 解析完成
    SMB_STATE_ERROR          // 错误状态
} SmbState;

// SMB2头部结构 (64字节)
typedef struct {
    uint8_t  magic[4];       // 协议签名
    uint16_t header_length;  // 头部长度
    uint16_t credit_charge;  // 信用消耗
    uint32_t status;         // 状态码
    uint16_t command;        // 命令码
    uint16_t credit_req;     // 请求/授予的信用
    uint32_t flags;          // 标志位
    uint32_t next_command;   // 下一条命令偏移
    uint64_t message_id;     // 消息ID
    uint32_t reserved;       // 保留字段
    uint32_t tree_id;        // 树ID
    uint64_t session_id;     // 会话ID
    uint8_t  signature[16];  // 签名
} Smb2Header;

// SMB文件句柄跟踪 (一个打开的文件)
#define SMB_MAX_FILE_HANDLES 8
typedef struct {
    uint8_t  file_id[16];           // SMB2: 128-bit FileId; SMB1: 仅前2字节有效
    int      handle_version;        // SMB_VERSION_1 或 SMB_VERSION_2
    char     filename[256];         // 提取的文件名
    uint8_t* data_buf;              // 累积的文件数据
    size_t   data_len;              // 已累积长度
    size_t   data_cap;              // 缓冲区容量
    uint64_t expected_size;         // 期望的文件大小 (从CREATE响应获取)
    bool     active;                // 是否活跃
} SmbFileHandle;

// READ请求跟踪: 用于响应时查找正确的文件句柄
#define SMB_MAX_PENDING_READS 8
typedef struct {
    uint64_t message_id;
    uint8_t  file_id[16];
} SmbPendingRead;

// SMB共享文件状态 (请求和响应解码器之间共享)
typedef struct {
    SmbFileHandle handles[SMB_MAX_FILE_HANDLES];  // 打开的文件句柄
    char     pending_filename[256];                // CREATE请求中的文件名
    uint64_t pending_create_mid;                   // 最近CREATE请求的message_id
    SmbPendingRead pending_reads[SMB_MAX_PENDING_READS]; // READ请求FileId→mid映射
    int      ref_count;                            // 引用计数 (用于安全释放)

    // 文件提取配置
    uint32_t src_ip;
    uint32_t dst_ip;
    uint16_t src_port;
    uint16_t dst_port;
    char     save_dir[256];
    bool     file_save_enabled;
} SmbSharedFileState;

// SMB解码器私有数据
typedef struct {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    // 状态机状态
    SmbState state;
    size_t offset;

    // 协议版本
    int smb_version;

    // 当前解析的头部
    Smb2Header header;

    // SMB1解析字段 (smb_version == SMB_VERSION_1 时有效)
    uint8_t  smb1_command;      // 1字节命令码
    uint32_t smb1_status;       // NT status
    uint8_t  smb1_flags;        // Flags字节 (bit7=response)
    uint16_t smb1_flags2;       // Flags2
    uint16_t smb1_tid;          // Tree ID
    uint16_t smb1_uid;          // User ID
    uint16_t smb1_mid;          // Multiplex ID (用作message_id)
    uint16_t smb1_pid;          // Process ID

    // 会话信息
    uint64_t session_id;
    uint32_t tree_id;

    // 统计信息
    uint32_t negotiate_count;
    uint32_t command_count;
    uint32_t response_count;
    uint32_t error_count;

    // === 共享文件状态指针 (请求/响应解码器间共享) ===
    SmbSharedFileState* shared;
} SmbDecoderData;

// 状态处理函数类型
typedef bool (*SmbStateHandler)(SmbDecoderData* data);

// 状态机条目
typedef struct {
    SmbState state;
    SmbStateHandler handler;
} SmbStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif /* DECODER_SMB_H */
