#include "decoders/protocol/decoder_smb.h"
#include "decoder_internal.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#define mkdir_impl(path) _mkdir(path)
#else
#include <sys/stat.h>
#define mkdir_impl(path) mkdir(path, 0755)
#endif

/* ---- 文件提取配置 ---- */
#define SMB_FILE_SAVE_DIR      "./smb_files"
#define SMB_FILE_MIN_SIZE      64

static char g_default_save_dir[256] = SMB_FILE_SAVE_DIR;
static int  g_save_dir_initialized = 0;

// 前向声明
static bool smb_init(Decoder* decoder);
static void smb_reset(Decoder* decoder);
static void smb_destroy(Decoder* decoder);
static size_t smb_decode(Decoder* decoder, const uint8_t* data, size_t len,
                         bool is_final, uint8_t* out, size_t out_size);
static const char* smb_get_protocol(Decoder* decoder);

// 状态处理函数
static bool handle_header(SmbDecoderData* data);
static bool handle_negotiate(SmbDecoderData* data);
static bool handle_session_setup(SmbDecoderData* data);
static bool handle_tree_connect(SmbDecoderData* data);
static bool handle_command(SmbDecoderData* data);
static bool handle_payload(SmbDecoderData* data);
static bool handle_complete(SmbDecoderData* data);
static bool handle_error(SmbDecoderData* data);

// 文件提取辅助函数 (前向声明)
static void smb_file_cleanup(SmbDecoderData* data);
static bool smb_parse_create_req(SmbDecoderData* data);
static bool smb_parse_create_rsp(SmbDecoderData* data);
static bool smb_parse_read_req(SmbDecoderData* data);
static bool smb_parse_read_rsp(SmbDecoderData* data);
static bool smb_parse_close_req(SmbDecoderData* data);

// SMB1 子解析器 (前向声明)
static bool smb1_parse_nt_create_req(SmbDecoderData* data);
static bool smb1_parse_create_rsp(SmbDecoderData* data);
static bool smb1_parse_read_req(SmbDecoderData* data);
static bool smb1_parse_read_rsp(SmbDecoderData* data);
static bool smb1_parse_close_req(SmbDecoderData* data);

// 版本感知辅助函数
static bool smb_is_response(const SmbDecoderData* data);
static SmbFileHandle* smb_file_handle_find_by_version(
    SmbDecoderData* data, const uint8_t* fid, int version);

// 辅助函数：小端读取
static uint16_t read_uint16_le(const uint8_t* data) {
    return (uint16_t)(data[0] | (data[1] << 8));
}

static uint32_t read_uint32_le(const uint8_t* data) {
    return (uint32_t)(data[0] | (data[1] << 8) | (data[2] << 16) | (data[3] << 24));
}

static uint64_t read_uint64_le(const uint8_t* data) {
    uint64_t lo = read_uint32_le(data);
    uint64_t hi = read_uint32_le(data + 4);
    return lo | (hi << 32);
}

// 获取SMB2命令名称
static const char* get_command_name(uint16_t command) {
    switch (command) {
        case SMB2_CMD_NEGOTIATE:       return "NEGOTIATE";
        case SMB2_CMD_SESSION_SETUP:   return "SESSION_SETUP";
        case SMB2_CMD_LOGOFF:          return "LOGOFF";
        case SMB2_CMD_TREE_CONNECT:    return "TREE_CONNECT";
        case SMB2_CMD_TREE_DISCONNECT: return "TREE_DISCONNECT";
        case SMB2_CMD_CREATE:          return "CREATE";
        case SMB2_CMD_CLOSE:           return "CLOSE";
        case SMB2_CMD_FLUSH:           return "FLUSH";
        case SMB2_CMD_READ:            return "READ";
        case SMB2_CMD_WRITE:           return "WRITE";
        case SMB2_CMD_LOCK:            return "LOCK";
        case SMB2_CMD_IOCTL:           return "IOCTL";
        case SMB2_CMD_CANCEL:          return "CANCEL";
        case SMB2_CMD_ECHO:            return "ECHO";
        case SMB2_CMD_QUERY_DIRECTORY: return "QUERY_DIRECTORY";
        case SMB2_CMD_CHANGE_NOTIFY:   return "CHANGE_NOTIFY";
        case SMB2_CMD_QUERY_INFO:      return "QUERY_INFO";
        case SMB2_CMD_SET_INFO:        return "SET_INFO";
        case SMB2_CMD_OPLOCK_BREAK:    return "OPLOCK_BREAK";
        default:                       return "UNKNOWN";
    }
}

// 状态机映射表
static const SmbStateMachineEntry g_state_machine[] = {
    {SMB_STATE_HEADER,        handle_header},
    {SMB_STATE_NEGOTIATE,     handle_negotiate},
    {SMB_STATE_SESSION_SETUP, handle_session_setup},
    {SMB_STATE_TREE_CONNECT,  handle_tree_connect},
    {SMB_STATE_COMMAND,       handle_command},
    {SMB_STATE_PAYLOAD,       handle_payload},
    {SMB_STATE_COMPLETE,      handle_complete},
    {SMB_STATE_ERROR,         handle_error},
};

// 创建SMB解码器
Decoder* smb_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_SMB_DECODER);
    if (!decoder) return NULL;

    SmbDecoderData* data = (SmbDecoderData*)DEC_MALLOC_CAT(sizeof(SmbDecoderData), MEM_CATEGORY_SMB_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(decoder, 0, sizeof(Decoder));
    memset(data, 0, sizeof(SmbDecoderData));
    strncpy(data->protocol, "smb", sizeof(data->protocol) - 1);

    decoder->private_data = data;
    decoder->init = smb_init;
    decoder->reset = smb_reset;
    decoder->decode = smb_decode;
    decoder->get_protocol = smb_get_protocol;
    decoder->destroy = smb_destroy;
    decoder->get_metadata = NULL;
    decoder->free_metadata = NULL;

    decoder->mem_category = MEM_CATEGORY_SMB_DECODER;
    return decoder;
}

static bool smb_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;

    SmbDecoderData* data = (SmbDecoderData*)decoder->private_data;
    data->buffer_capacity = 65536;
    data->buffer = (uint8_t*)DEC_MALLOC(decoder, data->buffer_capacity);
    if (!data->buffer) return false;

    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = SMB_STATE_HEADER;
    data->offset = 0;
    data->smb_version = 0;

    memset(&data->header, 0, sizeof(Smb2Header));
    data->smb1_command  = 0;
    data->smb1_status   = 0;
    data->smb1_flags    = 0;
    data->smb1_flags2   = 0;
    data->smb1_tid      = 0;
    data->smb1_uid      = 0;
    data->smb1_mid      = 0;
    data->smb1_pid      = 0;
    data->session_id = 0;
    data->tree_id = 0;

    data->negotiate_count = 0;
    data->command_count = 0;
    data->response_count = 0;
    data->error_count = 0;

    LANG_PRINT("SMB decoder initialized\n", "SMB解码器已初始化\n");
    return true;
}

static void smb_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;

    SmbDecoderData* data = (SmbDecoderData*)decoder->private_data;

    /* 保存所有未关闭的文件 */
    smb_file_cleanup(data);

    data->buffer_size = 0;
    data->state = SMB_STATE_HEADER;
    data->offset = 0;
    data->smb_version = 0;

    memset(&data->header, 0, sizeof(Smb2Header));
    data->smb1_command  = 0;
    data->smb1_status   = 0;
    data->smb1_flags    = 0;
    data->smb1_flags2   = 0;
    data->smb1_tid      = 0;
    data->smb1_uid      = 0;
    data->smb1_mid      = 0;
    data->smb1_pid      = 0;
    /* 清除共享状态中的临时挂起数据 */
    if (data->shared) {
        data->shared->pending_create_mid = 0;
        data->shared->pending_filename[0] = '\0';
        memset(data->shared->pending_reads, 0, sizeof(data->shared->pending_reads));
    }

    LANG_PRINT("SMB decoder reset\n", "SMB解码器已重置\n");
}

static const char* smb_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "unknown";
    SmbDecoderData* data = (SmbDecoderData*)decoder->private_data;
    return data->protocol;
}

static size_t smb_decode(Decoder* decoder, const uint8_t* input, size_t len,
                         bool is_final, uint8_t* out, size_t out_size) {
    if (!decoder || !decoder->private_data || !input) return 0;

    SmbDecoderData* data = (SmbDecoderData*)decoder->private_data;

    // 追加数据到缓冲区
    if (data->buffer_size + len > data->buffer_capacity) {
        size_t new_capacity = data->buffer_capacity * 2;
        while (new_capacity < data->buffer_size + len) {
            new_capacity *= 2;
        }
        uint8_t* new_buffer = (uint8_t*)DEC_REALLOC(decoder, data->buffer, new_capacity);
        if (!new_buffer) {
            data->state = SMB_STATE_ERROR;
            return 0;
        }
        data->buffer = new_buffer;
        data->buffer_capacity = new_capacity;
    }

    memcpy(data->buffer + data->buffer_size, input, len);
    data->buffer_size += len;
    data->total_bytes += len;

    // 状态机处理
    bool continue_processing = true;
    while (continue_processing &&
           data->state != SMB_STATE_ERROR) {
        SmbStateHandler handler = NULL;
        for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
            if (g_state_machine[i].state == data->state) {
                handler = g_state_machine[i].handler;
                break;
            }
        }

        if (handler) {
            continue_processing = handler(data);
        } else {
            data->state = SMB_STATE_ERROR;
            break;
        }
    }

    // 缓冲区压缩: 移除已消费的数据 (仿照HTTP decoder模式)
    if (data->offset > 0) {
        if (data->offset < data->buffer_size) {
            size_t remaining = data->buffer_size - data->offset;
            memmove(data->buffer, data->buffer + data->offset, remaining);
            data->buffer_size = remaining;
            data->offset = 0;
        } else {
            data->buffer_size = 0;
            data->offset = 0;
        }
    }

    // 如果解析完成，重置状态以处理下一个消息
    if (data->state == SMB_STATE_COMPLETE && is_final) {
        smb_reset(decoder);
    }

    return 0;
}

// 处理SMB头部
static bool handle_header(SmbDecoderData* data) {
    // 至少需要4字节来检查魔数
    if (data->buffer_size - data->offset < 4) {
        return false; // 需要更多数据
    }

    const uint8_t* buf = data->buffer + data->offset;

    // 检测并处理NetBIOS会话头部 (端口139流量)
    // NetBIOS头部: 4字节 — 类型(1字节, 0x00=会话消息) + 长度(3字节, 大端序)
    if (buf[0] == 0x00) {
        // 需要完整的4字节NetBIOS头部 + 至少4字节SMB魔数来确认
        if (data->buffer_size - data->offset < 8) {
            return false; // 等待更多数据
        }

        // 解析NetBIOS长度字段 (24-bit大端序)
        uint32_t nb_length = ((uint32_t)buf[1] << 16) |
                             ((uint32_t)buf[2] << 8)  |
                             (uint32_t)buf[3];
        size_t total_frame = 4 + nb_length;

        // 验证后续字节是否为SMB魔数
        const uint8_t* after_nb = buf + 4;
        bool is_smb1 = (after_nb[0] == SMB1_MAGIC_0 && after_nb[1] == SMB1_MAGIC_1 &&
                        after_nb[2] == SMB1_MAGIC_2 && after_nb[3] == SMB1_MAGIC_3);
        bool is_smb2 = (after_nb[0] == SMB2_MAGIC_0 && after_nb[1] == SMB2_MAGIC_1 &&
                        after_nb[2] == SMB2_MAGIC_2 && after_nb[3] == SMB2_MAGIC_3);

        if (is_smb1 || is_smb2) {
            // 检查完整的NetBIOS帧是否已可用
            if (data->buffer_size - data->offset < total_frame) {
                return false; // 等待完整NetBIOS帧
            }
            // 跳过NetBIOS头部
            data->offset += 4;
            buf = data->buffer + data->offset;
            LANG_PRINT("NetBIOS session header: frame_len=%zu, skipped 4 bytes\n",
                       "检测到NetBIOS会话头: 帧长=%zu, 已跳过4字节\n",
                       total_frame);
        }
        // 如果不是SMB魔数, 继续执行(让魔数检查来处理)
    }

    // 检查SMB1签名: 0xFF 'S' 'M' 'B'
    if (buf[0] == SMB1_MAGIC_0 && buf[1] == SMB1_MAGIC_1 &&
        buf[2] == SMB1_MAGIC_2 && buf[3] == SMB1_MAGIC_3) {
        data->smb_version = SMB_VERSION_1;

        // 等待完整的32字节SMB1头部
        if (data->buffer_size - data->offset < SMB1_HEADER_SIZE) {
            return false;
        }

        // 解析SMB1头部字段
        data->smb1_command = buf[4];
        data->smb1_status  = read_uint32_le(buf + 5);
        data->smb1_flags   = buf[9];
        data->smb1_flags2  = read_uint16_le(buf + 10);
        data->smb1_tid     = read_uint16_le(buf + 24);
        data->smb1_pid     = read_uint16_le(buf + 26);
        data->smb1_uid     = read_uint16_le(buf + 28);
        data->smb1_mid     = read_uint16_le(buf + 30);

        data->offset += SMB1_HEADER_SIZE;

        // 映射到通用header字段 (供现有代码使用)
        data->header.command    = data->smb1_command;
        data->header.status     = data->smb1_status;
        data->header.message_id = data->smb1_mid;
        data->header.tree_id    = data->smb1_tid;
        data->header.session_id = data->smb1_uid;

        bool is_response = smb_is_response(data);
        if (is_response) {
            data->response_count++;
        }

        LANG_PRINT("SMB1 Header: cmd=0x%02X, flags=0x%02X, mid=%u, tid=%u, uid=%u, %s\n",
                   "SMB1头部: 命令=0x%02X, 标志=0x%02X, MID=%u, TID=%u, UID=%u, %s\n",
                   (unsigned)data->smb1_command,
                   (unsigned)data->smb1_flags,
                   (unsigned)data->smb1_mid,
                   (unsigned)data->smb1_tid,
                   (unsigned)data->smb1_uid,
                   is_response ? "Response" : "Request");

        data->state = SMB_STATE_COMMAND;
        return true;
    }

    // 检查SMB2/SMB3签名: 0xFE 'S' 'M' 'B'
    if (buf[0] == SMB2_MAGIC_0 && buf[1] == SMB2_MAGIC_1 &&
        buf[2] == SMB2_MAGIC_2 && buf[3] == SMB2_MAGIC_3) {
        data->smb_version = SMB_VERSION_2;
    } else {
        LANG_PRINT("Invalid SMB magic: 0x%02X 0x%02X 0x%02X 0x%02X\n",
                   "无效的SMB魔数: 0x%02X 0x%02X 0x%02X 0x%02X\n",
                   buf[0], buf[1], buf[2], buf[3]);
        data->state = SMB_STATE_ERROR;
        return false;
    }

    // SMB2/SMB3: 需要64字节完整头部
    if (data->buffer_size - data->offset < SMB2_HEADER_SIZE) {
        return false; // 需要更多数据
    }

    // 读取SMB2头部所有字段（小端序）
    memcpy(data->header.magic, buf, 4);
    data->header.header_length = read_uint16_le(buf + 4);
    data->header.credit_charge = read_uint16_le(buf + 6);
    data->header.status        = read_uint32_le(buf + 8);
    data->header.command       = read_uint16_le(buf + 12);
    data->header.credit_req    = read_uint16_le(buf + 14);
    data->header.flags         = read_uint32_le(buf + 16);
    data->header.next_command  = read_uint32_le(buf + 20);
    data->header.message_id    = read_uint64_le(buf + 24);
    data->header.reserved      = read_uint32_le(buf + 32);
    data->header.tree_id       = read_uint32_le(buf + 36);
    data->header.session_id    = read_uint64_le(buf + 40);
    memcpy(data->header.signature, buf + 48, 16);

    data->offset += SMB2_HEADER_SIZE;

    // 判断是请求还是响应
    bool is_response = (data->header.flags & 0x00000001) != 0;
    if (is_response) {
        data->response_count++;
    }

    LANG_PRINT("SMB2 Header: cmd=%s(%u), status=0x%08X, mid=%llu, sid=%llu, tid=%u, %s\n",
               "SMB2头部: 命令=%s(%u), 状态=0x%08X, 消息ID=%llu, 会话ID=%llu, 树ID=%u, %s\n",
               get_command_name(data->header.command),
               (unsigned)data->header.command,
               (unsigned)data->header.status,
               (unsigned long long)data->header.message_id,
               (unsigned long long)data->header.session_id,
               (unsigned)data->header.tree_id,
               is_response ? "Response" : "Request");

    // 根据命令类型转换到对应状态
    switch (data->header.command) {
        case SMB2_CMD_NEGOTIATE:
            data->state = SMB_STATE_NEGOTIATE;
            break;
        case SMB2_CMD_SESSION_SETUP:
            data->state = SMB_STATE_SESSION_SETUP;
            break;
        case SMB2_CMD_TREE_CONNECT:
            data->state = SMB_STATE_TREE_CONNECT;
            break;
        default:
            data->state = SMB_STATE_COMMAND;
            break;
    }

    return true;
}

// 处理协商请求/响应
static bool handle_negotiate(SmbDecoderData* data) {
    data->negotiate_count++;

    LANG_PRINT("  Negotiate: credits=%u, message_id=%llu\n",
               "  协商: 信用=%u, 消息ID=%llu\n",
               (unsigned)data->header.credit_req,
               (unsigned long long)data->header.message_id);

    // 跳过负载数据（如果有next_command则跳到下一条命令）
    if (data->header.next_command > 0) {
        data->offset = (data->offset - SMB2_HEADER_SIZE) + data->header.next_command;
    } else {
        data->offset = data->buffer_size;
    }

    data->state = SMB_STATE_COMPLETE;
    return true;
}

// 处理会话建立
static bool handle_session_setup(SmbDecoderData* data) {
    data->command_count++;

    // 存储会话ID
    data->session_id = data->header.session_id;

    LANG_PRINT("  Session Setup: session_id=%llu, status=0x%08X\n",
               "  会话建立: 会话ID=%llu, 状态=0x%08X\n",
               (unsigned long long)data->header.session_id,
               (unsigned)data->header.status);

    // 跳过负载数据
    if (data->header.next_command > 0) {
        data->offset = (data->offset - SMB2_HEADER_SIZE) + data->header.next_command;
    } else {
        data->offset = data->buffer_size;
    }

    data->state = SMB_STATE_COMPLETE;
    return true;
}

// 处理树连接
static bool handle_tree_connect(SmbDecoderData* data) {
    data->command_count++;

    // 存储树ID
    data->tree_id = data->header.tree_id;

    LANG_PRINT("  Tree Connect: tree_id=%u, session_id=%llu\n",
               "  树连接: 树ID=%u, 会话ID=%llu\n",
               (unsigned)data->header.tree_id,
               (unsigned long long)data->header.session_id);

    // 跳过负载数据
    if (data->header.next_command > 0) {
        data->offset = (data->offset - SMB2_HEADER_SIZE) + data->header.next_command;
    } else {
        data->offset = data->buffer_size;
    }

    data->state = SMB_STATE_COMPLETE;
    return true;
}

// 处理通用命令
static bool handle_command(SmbDecoderData* data) {
    bool is_response = smb_is_response(data);

    LANG_PRINT("  Command: %s(%u), tree_id=%u, session_id=%llu, %s\n",
               "  命令: %s(%u), 树ID=%u, 会话ID=%llu, %s\n",
               get_command_name(data->header.command),
               (unsigned)data->header.command,
               (unsigned)data->header.tree_id,
               (unsigned long long)data->header.session_id,
               is_response ? "Response" : "Request");

    /* 请求侧解析 (使用共享状态) */
    if (!is_response && data->shared && data->shared->file_save_enabled) {
        if (data->smb_version == SMB_VERSION_1) {
            /* SMB1 请求侧 */
            if (data->smb1_command == SMB1_COM_NT_CREATE_ANDX) {
                if (!smb1_parse_nt_create_req(data)) return false;
            } else if (data->smb1_command == SMB1_COM_CLOSE) {
                if (!smb1_parse_close_req(data)) return false;
            } else if (data->smb1_command == SMB1_COM_READ_ANDX ||
                       data->smb1_command == SMB1_COM_WRITE_ANDX) {
                if (!smb1_parse_read_req(data)) return false;
            }
        } else {
            /* SMB2/SMB3 请求侧 */
            if (data->header.command == SMB2_CMD_CREATE) {
                if (!smb_parse_create_req(data)) return false;
            } else if (data->header.command == SMB2_CMD_CLOSE) {
                if (!smb_parse_close_req(data)) return false;
            } else if (data->header.command == SMB2_CMD_READ ||
                       data->header.command == SMB2_CMD_WRITE) {
                if (!smb_parse_read_req(data)) return false;
            }
        }
    }

    data->command_count++;
    data->state = SMB_STATE_PAYLOAD;
    return true;
}

// 处理负载数据
static bool handle_payload(SmbDecoderData* data) {
    bool is_response = smb_is_response(data);

    /* 响应侧解析 (使用共享状态) */
    if (data->shared && data->shared->file_save_enabled) {
        if (data->smb_version == SMB_VERSION_1) {
            /* SMB1 响应侧 */
            if (data->smb1_command == SMB1_COM_NT_CREATE_ANDX &&
                is_response && data->smb1_status == 0) {
                if (!smb1_parse_create_rsp(data)) return false;
            } else if (data->smb1_command == SMB1_COM_READ_ANDX &&
                       is_response && data->smb1_status == 0) {
                if (!smb1_parse_read_rsp(data)) return false;
            }
        } else {
            /* SMB2/SMB3 响应侧 */
            if (data->header.command == SMB2_CMD_CREATE &&
                is_response && data->header.status == 0) {
                if (!smb_parse_create_rsp(data)) return false;
            } else if (data->header.command == SMB2_CMD_READ &&
                       is_response && data->header.status == 0) {
                if (!smb_parse_read_rsp(data)) return false;
            }
        }
    }

    // 跳过当前消息的剩余数据
    if (data->header.next_command > 0) {
        data->offset = (data->offset - SMB2_HEADER_SIZE) + data->header.next_command;
    } else {
        data->offset = data->buffer_size;
    }

    data->state = SMB_STATE_COMPLETE;
    return true;
}

// ============================================================
// 文件提取辅助函数
// ============================================================

static void init_default_save_dir(void) {
    if (g_save_dir_initialized) return;
    g_save_dir_initialized = 1;
#ifdef _WIN32
    char exe_path[512];
    DWORD len = GetModuleFileNameA(NULL, exe_path, sizeof(exe_path) - 1);
    if (len > 0 && len < sizeof(exe_path)) {
        for (int i = (int)len - 1; i >= 0; i--) {
            if (exe_path[i] == '\\' || exe_path[i] == '/') {
                exe_path[i] = '\0'; break;
            }
        }
        snprintf(g_default_save_dir, sizeof(g_default_save_dir),
                 "%s/smb_files", exe_path);
    }
#endif
}

/* 查找空闲的文件句柄槽位 (使用共享状态) */
static SmbFileHandle* smb_file_handle_alloc(SmbDecoderData* data) {
    if (!data->shared) return NULL;
    for (int i = 0; i < SMB_MAX_FILE_HANDLES; i++) {
        if (!data->shared->handles[i].active) return &data->shared->handles[i];
    }
    return NULL;
}

/* 按FileId查找活跃句柄 (使用共享状态) */
static SmbFileHandle* smb_file_handle_find(SmbDecoderData* data, const uint8_t* fid) {
    if (!data->shared) return NULL;
    for (int i = 0; i < SMB_MAX_FILE_HANDLES; i++) {
        if (data->shared->handles[i].active &&
            memcmp(data->shared->handles[i].file_id, fid, 16) == 0)
            return &data->shared->handles[i];
    }
    return NULL;
}

/* 追加数据到文件句柄缓冲区 */
static void smb_file_append(SmbFileHandle* h, const uint8_t* buf, size_t len) {
    if (!h || len == 0) return;
    if (!h->data_buf) {
        size_t cap = len > 4096 ? len * 2 : 16384;
        h->data_buf = (uint8_t*)DEC_MALLOC_CAT(cap, MEM_CATEGORY_SMB_DECODER);
        if (!h->data_buf) return;
        h->data_cap = cap;
        h->data_len = 0;
    }
    if (h->data_len + len > h->data_cap) {
        size_t new_cap = h->data_cap * 2;
        while (new_cap < h->data_len + len) new_cap *= 2;
        uint8_t* nb = (uint8_t*)DEC_REALLOC_CAT(h->data_buf, new_cap, MEM_CATEGORY_SMB_DECODER);
        if (!nb) return;
        h->data_buf = nb;
        h->data_cap = new_cap;
    }
    memcpy(h->data_buf + h->data_len, buf, len);
    h->data_len += len;
}

/* 确保目录存在 */
static void smb_ensure_dir(const char* dir) {
    if (!dir || dir[0] == '\0') return;
    mkdir_impl(dir);
}

/* 保存文件句柄数据到磁盘并释放 */
static void smb_file_save(SmbDecoderData* data, SmbFileHandle* h) {
    if (!data->shared || !data->shared->file_save_enabled || !h || !h->active ||
        !h->data_buf || h->data_len == 0)
        goto cleanup;

    if (h->data_len < SMB_FILE_MIN_SIZE) goto cleanup;

    init_default_save_dir();
    const char* dir = data->shared->save_dir;
    if (!dir || dir[0] == '\0') dir = g_default_save_dir;
    smb_ensure_dir(dir);

    /* 五元组文件名: {srcIP}_{srcPort}_{dstIP}_{dstPort}_smb_{filename} */
    char fullpath[512];
    snprintf(fullpath, sizeof(fullpath),
             "%s/%u.%u.%u.%u_%u_%u.%u.%u.%u_%u_%s_%s",
             dir,
             (data->shared->src_ip >> 24) & 0xFF,
             (data->shared->src_ip >> 16) & 0xFF,
             (data->shared->src_ip >> 8) & 0xFF,
             data->shared->src_ip & 0xFF,
             data->shared->src_port,
             (data->shared->dst_ip >> 24) & 0xFF,
             (data->shared->dst_ip >> 16) & 0xFF,
             (data->shared->dst_ip >> 8) & 0xFF,
             data->shared->dst_ip & 0xFF,
             data->shared->dst_port,
             "smb", h->filename);

    FILE* fp = fopen(fullpath, "wb");
    if (fp) {
        size_t written = fwrite(h->data_buf, 1, h->data_len, fp);
        fclose(fp);
        LANG_PRINT("  [SMB FILE] Saved: %s (%zu bytes)\n",
                   "[SMB文件] 已保存: %s (%zu 字节)\n", fullpath, written);
    }

cleanup:
    if (h->data_buf) { DEC_FREE_CAT(h->data_buf); h->data_buf = NULL; }
    h->data_len = 0;
    h->data_cap = 0;
    h->active = false;
}

/* 清理所有文件句柄 */
static void smb_file_cleanup(SmbDecoderData* data) {
    if (!data->shared) return;
    for (int i = 0; i < SMB_MAX_FILE_HANDLES; i++) {
        if (data->shared->handles[i].active) {
            smb_file_save(data, &data->shared->handles[i]);
        }
    }
}

// ============================================================
// CREATE请求/响应 解析 (提取文件名和FileId)
// ============================================================

/* 从SMB2 CREATE请求中提取文件名 (写入共享状态) */
static bool smb_parse_create_req(SmbDecoderData* data) {
    if (!data->shared) return true;
    size_t avail = data->buffer_size - data->offset;
    /* CREATE请求固定部分: StructureSize(2)+SecFlags(1)+Oplock(1)+Impersonation(4)
       +CreateFlags(8)+Reserved(8)+DesiredAccess(4)+FileAttrs(4)+ShareAccess(4)
       +CreateDisp(4)+CreateOpts(4)+NameOff(2)+NameLen(2)+CtxOff(4)+CtxLen(4) = 56字节 */
    if (avail < 56) return false;

    const uint8_t* pkt = data->buffer + data->offset;
    /* NameOffset在偏移44, NameLength在偏移46 */
    uint16_t name_offset = pkt[44] | ((uint16_t)pkt[45] << 8);
    uint16_t name_length = pkt[46] | ((uint16_t)pkt[47] << 8);

    if (name_length > 0) {
        if (name_offset + name_length > avail) return false;
        size_t copy = name_length < sizeof(data->shared->pending_filename) - 1
                      ? name_length : sizeof(data->shared->pending_filename) - 1;
        memcpy(data->shared->pending_filename, pkt + name_offset, copy);
        data->shared->pending_filename[copy] = '\0';
        data->shared->pending_create_mid = data->header.message_id;

        LANG_PRINT("  [SMB CREATE] File: %s\n",
                   "[SMB创建] 文件: %s\n", data->shared->pending_filename);
    }
    return true;
}

/* 从SMB2 CREATE响应中提取FileId，关联文件名 (使用共享状态) */
static bool smb_parse_create_rsp(SmbDecoderData* data) {
    if (!data->shared) return true;
    size_t avail = data->buffer_size - data->offset;
    /* CREATE响应: StructSize(2)+Oplock(1)+Flags(1)+CreateAction(4)
       +CreationTime(8)+LastAccess(8)+LastWrite(8)+ChangeTime(8)
       +AllocSize(8)+EndOfFile(8)+FileAttrs(4)+Reserved(4)+FileId(16)
       +CreateCtxOff(4)+CreateCtxLen(4) = 88字节最小 */
    if (avail < 80) return false;

    const uint8_t* pkt = data->buffer + data->offset;
    /* EndOfFile在偏移48 */
    uint64_t end_of_file = (uint64_t)pkt[48] | ((uint64_t)pkt[49] << 8) |
        ((uint64_t)pkt[50] << 16) | ((uint64_t)pkt[51] << 24) |
        ((uint64_t)pkt[52] << 32) | ((uint64_t)pkt[53] << 40) |
        ((uint64_t)pkt[54] << 48) | ((uint64_t)pkt[55] << 56);

    /* FileId在偏移64 */
    const uint8_t* fid = pkt + 64;

    SmbFileHandle* h = smb_file_handle_alloc(data);
    if (h) {
        memset(h, 0, sizeof(*h));
        memcpy(h->file_id, fid, 16);
        h->handle_version = SMB_VERSION_2;
        h->expected_size = end_of_file;
        h->active = true;

        /* 使用共享状态中的pending_filename (由请求解码器填充) */
        if (data->shared->pending_filename[0]) {
            strncpy(h->filename, data->shared->pending_filename, sizeof(h->filename) - 1);
            h->filename[sizeof(h->filename) - 1] = '\0';
        } else {
            snprintf(h->filename, sizeof(h->filename), "file_%llu",
                     (unsigned long long)data->header.message_id);
        }

        LANG_PRINT("  [SMB CREATE OK] FileId assigned, file=%s, size=%llu\n",
                   "[SMB创建成功] 已分配FileId, 文件=%s, 大小=%llu\n",
                   h->filename, (unsigned long long)end_of_file);
    }
    return true;
}

/* 从SMB2 READ/WRITE请求中提取FileId (写入共享pending_reads) */
static bool smb_parse_read_req(SmbDecoderData* data) {
    if (!data->shared) return true;
    size_t avail = data->buffer_size - data->offset;
    /* READ请求固定部分: StructureSize(2)+Padding(1)+Flags(1)+Length(4)
       +Offset(8)+FileId(16)+MinCount(4)+Channel(4)+RemainingBytes(4)
       +ChannelInfoOff(2)+ChannelInfoLen(2) = 48字节
       FileId在偏移16 */
    if (avail < 48) return false;

    const uint8_t* pkt = data->buffer + data->offset;
    const uint8_t* fid = pkt + 16;

    /* 查找空闲的pending_reads槽位并存储message_id→FileId映射 */
    for (int i = 0; i < SMB_MAX_PENDING_READS; i++) {
        if (data->shared->pending_reads[i].message_id == 0) {
            data->shared->pending_reads[i].message_id = data->header.message_id;
            memcpy(data->shared->pending_reads[i].file_id, fid, 16);
            LANG_PRINT("  [SMB READ REQ] Tracked FileId for mid=%llu\n",
                       "[SMB读取请求] 追踪FileId, 消息ID=%llu\n",
                       (unsigned long long)data->header.message_id);
            return true;
        }
    }
    /* 如果槽位满了，覆盖第一个 (环形) */
    data->shared->pending_reads[0].message_id = data->header.message_id;
    memcpy(data->shared->pending_reads[0].file_id, fid, 16);
    return true;
}

/* 从SMB2 READ响应中提取数据 (使用共享状态查找正确的文件句柄) */
static bool smb_parse_read_rsp(SmbDecoderData* data) {
    if (!data->shared) return true;
    size_t avail = data->buffer_size - data->offset;
    /* READ响应固定头: StructureSize(2)+DataOffset(1)+Reserved(1)+DataLength(4)
       +DataRemaining(4)+Reserved2(4) = 16字节 */
    if (avail < 16) return false;

    const uint8_t* pkt = data->buffer + data->offset;
    uint8_t  data_offset = pkt[2];
    uint32_t data_length = (uint32_t)pkt[4] | ((uint32_t)pkt[5] << 8) |
                           ((uint32_t)pkt[6] << 16) | ((uint32_t)pkt[7] << 24);

    if (data_length > 0 && data_offset >= 8) {
        if (data_offset + data_length > avail) return false; // 数据不完整，等待

        const uint8_t* file_data = pkt + data_offset;

        /* 通过shared pending_reads查找FileId → 文件句柄映射 */
        SmbFileHandle* h = NULL;
        uint8_t fid[16] = {0};

        /* 先查找pending_reads中是否有此message_id的FileId记录 */
        for (int i = 0; i < SMB_MAX_PENDING_READS; i++) {
            if (data->shared->pending_reads[i].message_id == data->header.message_id) {
                memcpy(fid, data->shared->pending_reads[i].file_id, 16);
                /* 清理此映射 (已使用) */
                data->shared->pending_reads[i].message_id = 0;
                break;
            }
        }

        if (fid[0] != 0 || fid[1] != 0 || fid[2] != 0 || fid[3] != 0 ||
            fid[4] != 0 || fid[5] != 0 || fid[6] != 0 || fid[7] != 0) {
            /* 通过FileId精确查找句柄 */
            h = smb_file_handle_find(data, fid);
        }

        /* 回退: 如果无法定位到具体句柄，使用第一个活跃句柄 (单文件会话兼容) */
        if (!h) {
            for (int i = 0; i < SMB_MAX_FILE_HANDLES; i++) {
                if (data->shared->handles[i].active) {
                    h = &data->shared->handles[i];
                    break;
                }
            }
        }

        if (h) {
            smb_file_append(h, file_data, data_length);
            LANG_PRINT("  [SMB READ] Got %u bytes for %s (total: %zu)\n",
                       "[SMB读取] 获取 %u 字节, 文件=%s (累计: %zu)\n",
                       (unsigned)data_length, h->filename, h->data_len);
        }
    }
    return true;
}

/* SMB2 CLOSE请求: 保存文件 (使用共享状态查找句柄) */
static bool smb_parse_close_req(SmbDecoderData* data) {
    if (!data->shared) return true;
    size_t avail = data->buffer_size - data->offset;
    /* CLOSE请求: StructureSize(2) Flags(2) Reserved(4) FileId(16) = 24字节 */
    if (avail < 24) return false;

    const uint8_t* pkt = data->buffer + data->offset;
    /* FileId在偏移8 (跳过2+2+4) */
    const uint8_t* fid = pkt + 8;

    SmbFileHandle* h = smb_file_handle_find(data, fid);
    if (h) {
        LANG_PRINT("  [SMB CLOSE] Saving file: %s (%zu bytes)\n",
                   "[SMB关闭] 保存文件: %s (%zu 字节)\n",
                   h->filename, h->data_len);
        smb_file_save(data, h);
    }
    return true;
}

// ============================================================
// 版本感知辅助函数
// ============================================================

/* 判断当前消息是否为响应 (版本感知) */
static bool smb_is_response(const SmbDecoderData* data) {
    if (data->smb_version == SMB_VERSION_1) {
        return (data->smb1_flags & SMB1_FLAGS_RESPONSE) != 0;
    }
    return (data->header.flags & 0x00000001) != 0;
}

/* 按版本和FileId查找活跃句柄 */
static SmbFileHandle* smb_file_handle_find_by_version(
    SmbDecoderData* data, const uint8_t* fid, int version)
{
    if (!data->shared) return NULL;
    size_t id_len = (version == SMB_VERSION_1) ? 2 : 16;
    for (int i = 0; i < SMB_MAX_FILE_HANDLES; i++) {
        SmbFileHandle* h = &data->shared->handles[i];
        if (h->active && h->handle_version == version &&
            memcmp(h->file_id, fid, id_len) == 0)
            return h;
    }
    return NULL;
}

// ============================================================
// SMB1 子解析器
// ============================================================

/* 从SMB1 NT_CREATE_ANDX请求中提取文件名 */
static bool smb1_parse_nt_create_req(SmbDecoderData* data) {
    if (!data->shared) return true;

    size_t avail = data->buffer_size - data->offset;
    /* NT_CREATE_ANDX请求体: WordCount(1)+AndXCmd(1)+Reserved(1)+AndXOff(2)
       + 参数区(WordCount*2) + ByteCount(2) + Buffer区
       WordCount通常为24 → 参数区=48字节 → 总参数头=5+48=53字节 */
    if (avail < 5) return false; // 至少WordCount+AndX头

    const uint8_t* body = data->buffer + data->offset;
    uint8_t word_count = body[0];

    size_t params_size = 5 + (size_t)word_count * 2;
    if (avail < params_size + 2) return false; // 等待ByteCount

    uint16_t byte_count = read_uint16_le(body + params_size);

    /* NT_CREATE_ANDX请求参数区结构 (WordCount=24):
       偏移0: AndXCommand(1) + AndXReserved(1) + AndXOffset(2)
       偏移4: Flags(4)
       偏移8: RootDirectoryFid(4)
       偏移12: DesiredAccess(4)
       偏移16: AllocationSize(8)
       偏移24: FileAttributes(4)
       偏移28: ShareAccess(4)
       偏移32: CreateDisposition(4)
       偏移36: CreateOptions(4)
       偏移40: ImpersonationLevel(4)
       偏移44: SecurityFlags(1)
       偏移45-46: 填充/reserved
       --- 以上48字节(24 words) ---
       ByteCount(2) + 对齐字节(1) + 文件名
    */

    /* NameLength在请求的偏移44处相对于参数开始 (即AndX(5)+Flags(4)+RootFID(4)+Desired(4)
       +Alloc(8)+FileAttr(4)+Share(4)+CreateDisp(4)+CreateOpt(4)+Impersonation(4) = 40)
       实际需要计算: WordCount=24时，Name偏移位置在word索引22和23之间...
       简化处理: 文件名在Buffer区开头，从ByteCount后的对齐字节开始 */
    if (byte_count > 0) {
        size_t buffer_start = params_size + 2; /* 跳过ByteCount */
        if (avail <= buffer_start) return false;

        const uint8_t* buf_area = body + buffer_start;
        size_t buf_avail = avail - buffer_start;

        /* SMB1 Buffer: 1字节对齐填充 + Unicode文件名(null-terminated) */
        if (buf_avail < 1) return false;
        buf_area++;  /* 跳过对齐字节 */
        buf_avail--;

        /* 文件名: UTF-16LE, null-terminated */
        size_t name_len = 0;
        while (name_len + 1 < buf_avail) {
            if (buf_area[name_len] == 0 && buf_area[name_len + 1] == 0) {
                break;  /* 双null终止 */
            }
            name_len += 2;
        }
        if (name_len == 0) return true; /* 无有效文件名 */

        /* 按单字节存储ASCII文件名 */
        size_t copy = name_len / 2;
        if (copy > sizeof(data->shared->pending_filename) - 1)
            copy = sizeof(data->shared->pending_filename) - 1;
        for (size_t i = 0; i < copy; i++) {
            data->shared->pending_filename[i] = (char)buf_area[i * 2];
        }
        data->shared->pending_filename[copy] = '\0';
        data->shared->pending_create_mid = data->smb1_mid;

        LANG_PRINT("  [SMB1 CREATE] File: %s\n",
                   "[SMB1创建] 文件: %s\n", data->shared->pending_filename);
    }
    return true;
}

/* 从SMB1 NT_CREATE_ANDX响应中提取FID */
static bool smb1_parse_create_rsp(SmbDecoderData* data) {
    if (!data->shared) return true;

    size_t avail = data->buffer_size - data->offset;
    if (avail < 5) return false;

    const uint8_t* body = data->buffer + data->offset;
    uint8_t word_count = body[0];
    size_t params_size = 5 + (size_t)word_count * 2;

    if (avail < params_size) return false;

    /* NT_CREATE_ANDX响应参数区:
       偏移0: AndXCommand(1) + AndXReserved(1) + AndXOffset(2) [4字节AndX头]
       偏移4: OplockLevel(1)
       偏移5: Fid(2) ← 关键字段
       偏移7: CreateAction(4)
       ... */
    if (avail < 7) return false; /* 需要OplockLevel+Fid */

    uint16_t fid = read_uint16_le(body + 5);

    uint8_t fid_bytes[16] = {0};
    fid_bytes[0] = (uint8_t)(fid & 0xFF);
    fid_bytes[1] = (uint8_t)((fid >> 8) & 0xFF);

    SmbFileHandle* h = smb_file_handle_alloc(data);
    if (h) {
        memset(h, 0, sizeof(*h));
        memcpy(h->file_id, fid_bytes, 16); /* 仅前2字节有效 */
        h->handle_version = SMB_VERSION_1;
        h->active = true;

        if (data->shared->pending_filename[0]) {
            strncpy(h->filename, data->shared->pending_filename, sizeof(h->filename) - 1);
            h->filename[sizeof(h->filename) - 1] = '\0';
        } else {
            snprintf(h->filename, sizeof(h->filename), "file_%u",
                     (unsigned)data->smb1_mid);
        }

        LANG_PRINT("  [SMB1 CREATE OK] FID=0x%04X, file=%s\n",
                   "[SMB1创建成功] FID=0x%04X, 文件=%s\n",
                   (unsigned)fid, h->filename);
    }
    return true;
}

/* 从SMB1 READ_ANDX/WRITE_ANDX请求中提取FID */
static bool smb1_parse_read_req(SmbDecoderData* data) {
    if (!data->shared) return true;

    size_t avail = data->buffer_size - data->offset;
    /* READ_ANDX请求: WordCount(1) + AndX头(4) + Fid(2) + ... = 至少7字节 */
    if (avail < 7) return false;

    const uint8_t* body = data->buffer + data->offset;
    /* FID在偏移5 (跳过4字节AndX头 + 填充) */
    uint16_t fid = read_uint16_le(body + 5);

    uint8_t fid_bytes[16] = {0};
    fid_bytes[0] = (uint8_t)(fid & 0xFF);
    fid_bytes[1] = (uint8_t)((fid >> 8) & 0xFF);

    /* 存储message_id→FID映射 */
    for (int i = 0; i < SMB_MAX_PENDING_READS; i++) {
        if (data->shared->pending_reads[i].message_id == 0) {
            data->shared->pending_reads[i].message_id = data->smb1_mid;
            memcpy(data->shared->pending_reads[i].file_id, fid_bytes, 16);
            LANG_PRINT("  [SMB1 READ REQ] Tracked FID=0x%04X for mid=%u\n",
                       "[SMB1读取请求] 追踪FID=0x%04X, MID=%u\n",
                       (unsigned)fid, (unsigned)data->smb1_mid);
            return true;
        }
    }
    return true;
}

/* 从SMB1 READ_ANDX响应中提取文件数据 */
static bool smb1_parse_read_rsp(SmbDecoderData* data) {
    if (!data->shared) return true;

    size_t avail = data->buffer_size - data->offset;
    if (avail < 5) return false;

    const uint8_t* body = data->buffer + data->offset;
    uint8_t word_count = body[0];
    size_t params_size = 5 + (size_t)word_count * 2;

    if (avail < params_size + 2) return false; /* 等待ByteCount */

    /* READ_ANDX响应参数区:
       偏移0-3: AndX头
       偏移4: Available(2)
       偏移6: DataCompactionMode(2)
       偏移8: Reserved(2)
       偏移10: DataLength(2)
       偏移12: DataOffset(2)
       偏移14: DataLengthHigh(2)  [仅WordCount=12存在]
       ...
       ByteCount + Buffer */
    if (word_count >= 12 && params_size >= 16 /** 5+11*2 */) {
        uint16_t data_length = read_uint16_le(body + 10);
        uint16_t data_offset = read_uint16_le(body + 12);

        if (data_length > 0 && data_offset > 0 &&
            (size_t)data_offset + data_length <= avail) {

            const uint8_t* file_data = body + data_offset;

            /* 通过pending_reads查找FID */
            SmbFileHandle* h = NULL;
            uint8_t fid[16] = {0};
            for (int i = 0; i < SMB_MAX_PENDING_READS; i++) {
                if (data->shared->pending_reads[i].message_id == data->smb1_mid) {
                    memcpy(fid, data->shared->pending_reads[i].file_id, 16);
                    data->shared->pending_reads[i].message_id = 0;
                    break;
                }
            }

            if (fid[0] != 0 || fid[1] != 0) {
                h = smb_file_handle_find_by_version(data, fid, SMB_VERSION_1);
            }

            /* 回退: 使用第一个活跃的SMB1句柄 */
            if (!h) {
                for (int i = 0; i < SMB_MAX_FILE_HANDLES; i++) {
                    if (data->shared->handles[i].active &&
                        data->shared->handles[i].handle_version == SMB_VERSION_1) {
                        h = &data->shared->handles[i];
                        break;
                    }
                }
            }

            if (h) {
                smb_file_append(h, file_data, data_length);
                LANG_PRINT("  [SMB1 READ] Got %u bytes for %s (total: %zu)\n",
                           "[SMB1读取] 获取 %u 字节, 文件=%s (累计: %zu)\n",
                           (unsigned)data_length, h->filename, h->data_len);
            }
        }
    }
    return true;
}

/* SMB1 CLOSE请求: 保存文件 */
static bool smb1_parse_close_req(SmbDecoderData* data) {
    if (!data->shared) return true;

    size_t avail = data->buffer_size - data->offset;
    /* CLOSE请求: WordCount(3) + FID(2) + LastWriteTime(4)
       参数区: WordCount(1) + AndX固定(4) + FID(2) + ... = 至少7字节 */
    if (avail < 7) return false;

    const uint8_t* body = data->buffer + data->offset;
    uint16_t fid = read_uint16_le(body + 5);

    uint8_t fid_bytes[16] = {0};
    fid_bytes[0] = (uint8_t)(fid & 0xFF);
    fid_bytes[1] = (uint8_t)((fid >> 8) & 0xFF);

    SmbFileHandle* h = smb_file_handle_find_by_version(data, fid_bytes, SMB_VERSION_1);
    if (h) {
        LANG_PRINT("  [SMB1 CLOSE] Saving file: %s (%zu bytes)\n",
                   "[SMB1关闭] 保存文件: %s (%zu 字节)\n",
                   h->filename, h->data_len);
        smb_file_save(data, h);
    }
    return true;
}

// 处理完成状态
static bool handle_complete(SmbDecoderData* data) {
    LANG_PRINT("SMB message parsed (total: %u negotiate, %u commands, %u responses, %u errors)\n",
               "SMB消息解析完成（共: %u 协商, %u 命令, %u 响应, %u 错误）\n",
               (unsigned)data->negotiate_count,
               (unsigned)data->command_count,
               (unsigned)data->response_count,
               (unsigned)data->error_count);

    // 重置状态以处理下一个消息
    data->state = SMB_STATE_HEADER;
    memset(&data->header, 0, sizeof(Smb2Header));

    // 如果缓冲区中还有更多数据，继续处理 (化合物消息/流水线请求)
    if (data->offset < data->buffer_size) {
        return true;
    }

    return false;
}

// 处理错误状态
static bool handle_error(SmbDecoderData* data) {
    data->error_count++;
    LANG_PRINT("SMB parsing error\n", "SMB解析错误\n");
    return false;
}

// 销毁解码器
static void smb_destroy(Decoder* decoder) {
    if (!decoder) return;
    if (decoder->private_data) {
        SmbDecoderData* data = (SmbDecoderData*)decoder->private_data;
        /* 保存所有未关闭的文件 */
        smb_file_cleanup(data);
        if (data->buffer) DEC_FREE(decoder, data->buffer);
        /* 共享状态引用计数管理 */
        if (data->shared) {
            data->shared->ref_count--;
            if (data->shared->ref_count <= 0) {
                DEC_FREE_CAT(data->shared);
            }
        }
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}

// ============================================================
// 公开 API
// ============================================================

void smb_decoder_set_file_output(Decoder* decoder,
                                 uint32_t src_ip, uint16_t src_port,
                                 uint32_t dst_ip, uint16_t dst_port,
                                 const char* save_dir) {
    if (!decoder || !decoder->private_data) return;
    SmbDecoderData* data = (SmbDecoderData*)decoder->private_data;

    /* 如果还没有共享状态，创建一个 */
    if (!data->shared) {
        data->shared = (SmbSharedFileState*)DEC_MALLOC_CAT(sizeof(SmbSharedFileState), MEM_CATEGORY_SMB_DECODER);
        if (!data->shared) return;
        memset(data->shared, 0, sizeof(SmbSharedFileState));
        data->shared->ref_count = 1;
    }

    data->shared->src_ip   = src_ip;
    data->shared->src_port = src_port;
    data->shared->dst_ip   = dst_ip;
    data->shared->dst_port = dst_port;
    data->shared->file_save_enabled = true;

    init_default_save_dir();
    if (save_dir && save_dir[0]) {
        strncpy(data->shared->save_dir, save_dir, sizeof(data->shared->save_dir) - 1);
        data->shared->save_dir[sizeof(data->shared->save_dir) - 1] = '\0';
    } else {
        strncpy(data->shared->save_dir, g_default_save_dir, sizeof(data->shared->save_dir) - 1);
        data->shared->save_dir[sizeof(data->shared->save_dir) - 1] = '\0';
    }
    /* 提前创建目录 */
    smb_ensure_dir(data->shared->save_dir);
}

void smb_decoder_link_shared(Decoder* a, Decoder* b) {
    if (!a || !a->private_data || !b || !b->private_data) return;

    SmbDecoderData* data_a = (SmbDecoderData*)a->private_data;
    SmbDecoderData* data_b = (SmbDecoderData*)b->private_data;

    /* 如果两者都有shared但不同 (各自通过set_file_output创建): 合并 */
    if (data_a->shared && data_b->shared && data_a->shared != data_b->shared) {
        /* 保持a的shared，将b的shared信息合并后释放 */
        if (!data_a->shared->file_save_enabled && data_b->shared->file_save_enabled) {
            data_a->shared->file_save_enabled = true;
            data_a->shared->src_ip   = data_b->shared->src_ip;
            data_a->shared->src_port = data_b->shared->src_port;
            data_a->shared->dst_ip   = data_b->shared->dst_ip;
            data_a->shared->dst_port = data_b->shared->dst_port;
            memcpy(data_a->shared->save_dir, data_b->shared->save_dir, sizeof(data_a->shared->save_dir));
        }
        DEC_FREE_CAT(data_b->shared);
        data_b->shared = data_a->shared;
        data_a->shared->ref_count++;
    } else if (data_a->shared && !data_b->shared) {
        data_b->shared = data_a->shared;
        data_a->shared->ref_count++;
    } else if (data_b->shared && !data_a->shared) {
        data_a->shared = data_b->shared;
        data_b->shared->ref_count++;
    } else if (!data_a->shared && !data_b->shared) {
        /* 两者都没有: 创建新的共享状态 */
        SmbSharedFileState* shared = (SmbSharedFileState*)DEC_MALLOC_CAT(
            sizeof(SmbSharedFileState), MEM_CATEGORY_SMB_DECODER);
        if (!shared) return;
        memset(shared, 0, sizeof(SmbSharedFileState));
        shared->ref_count = 2;
        data_a->shared = shared;
        data_b->shared = shared;
    }
    /* 如果两者都已指向相同的shared, 不做任何操作 (已经链接过) */
}

void smb_decoder_set_default_save_dir(const char* dir) {
    if (dir && dir[0]) {
        strncpy(g_default_save_dir, dir, sizeof(g_default_save_dir) - 1);
        g_default_save_dir[sizeof(g_default_save_dir) - 1] = '\0';
    }
}
