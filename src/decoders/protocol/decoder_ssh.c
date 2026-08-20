#include "decoders/protocol/decoder_ssh.h"
#include "decoder_internal.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// 前向声明
static bool ssh_init(Decoder* decoder);
static void ssh_reset(Decoder* decoder);
static size_t ssh_decode(Decoder* decoder, const uint8_t* data, size_t len,
                         bool is_final, uint8_t* out, size_t out_size);
static const char* ssh_get_protocol(Decoder* decoder);

// 状态处理函数
static bool handle_version(SshDecoderData* data);
static bool handle_kexinit(SshDecoderData* data);
static bool handle_kex(SshDecoderData* data);
static bool handle_newkeys(SshDecoderData* data);
static bool handle_auth(SshDecoderData* data);
static bool handle_channel(SshDecoderData* data);
static bool handle_data(SshDecoderData* data);
static bool handle_complete(SshDecoderData* data);
static bool handle_error(SshDecoderData* data);

// 辅助函数
static uint32_t read_uint32_be(const uint8_t* buf);
static const char* get_msg_type_name(uint8_t msg_type);
static const char* get_disconnect_reason(uint32_t reason_code);
static bool parse_version_string(const char* version_str, SshVersionInfo* info);
static bool read_ssh_string(const uint8_t* buf, size_t buf_size, size_t* offset,
                            char** out_str);
static void free_kexinit(SshKexInit* kexinit);

// 状态机映射表
static const SshStateMachineEntry g_state_machine[] = {
    {SSH_STATE_VERSION,  handle_version},
    {SSH_STATE_KEXINIT,  handle_kexinit},
    {SSH_STATE_KEX,      handle_kex},
    {SSH_STATE_NEWKEYS,  handle_newkeys},
    {SSH_STATE_AUTH,     handle_auth},
    {SSH_STATE_CHANNEL,  handle_channel},
    {SSH_STATE_DATA,     handle_data},
    {SSH_STATE_COMPLETE, handle_complete},
    {SSH_STATE_ERROR,    handle_error},
};

// ============================================================
// 辅助函数实现
// ============================================================

// 读取32位大端整数
static uint32_t read_uint32_be(const uint8_t* buf) {
    return (uint32_t)((buf[0] << 24) | (buf[1] << 16) | (buf[2] << 8) | buf[3]);
}

// 获取SSH消息类型名称
static const char* get_msg_type_name(uint8_t msg_type) {
    switch (msg_type) {
        case SSH_MSG_DISCONNECT:     return "DISCONNECT";
        case SSH_MSG_IGNORE:         return "IGNORE";
        case SSH_MSG_UNIMPLEMENTED:  return "UNIMPLEMENTED";
        case SSH_MSG_DEBUG:          return "DEBUG";
        case SSH_MSG_SERVICE_REQUEST: return "SERVICE_REQUEST";
        case SSH_MSG_SERVICE_ACCEPT:  return "SERVICE_ACCEPT";
        case SSH_MSG_KEXINIT:        return "KEXINIT";
        case SSH_MSG_NEWKEYS:        return "NEWKEYS";
        case SSH_MSG_KEXDH_INIT:     return "KEXDH_INIT";
        case SSH_MSG_KEXDH_REPLY:    return "KEXDH_REPLY";
        case SSH_MSG_USERAUTH_REQUEST: return "USERAUTH_REQUEST";
        case SSH_MSG_USERAUTH_FAILURE: return "USERAUTH_FAILURE";
        case SSH_MSG_USERAUTH_SUCCESS: return "USERAUTH_SUCCESS";
        case SSH_MSG_USERAUTH_BANNER:  return "USERAUTH_BANNER";
        case SSH_MSG_CHANNEL_OPEN:              return "CHANNEL_OPEN";
        case SSH_MSG_CHANNEL_OPEN_CONFIRMATION: return "CHANNEL_OPEN_CONFIRMATION";
        case SSH_MSG_CHANNEL_OPEN_FAILURE:      return "CHANNEL_OPEN_FAILURE";
        case SSH_MSG_CHANNEL_DATA:              return "CHANNEL_DATA";
        case SSH_MSG_CHANNEL_EOF:               return "CHANNEL_EOF";
        case SSH_MSG_CHANNEL_CLOSE:             return "CHANNEL_CLOSE";
        default: return "UNKNOWN";
    }
}

// 获取断开连接原因描述
static const char* get_disconnect_reason(uint32_t reason_code) {
    switch (reason_code) {
        case SSH_DISCONNECT_HOST_NOT_ALLOWED:       return "Host not allowed";
        case SSH_DISCONNECT_PROTOCOL_ERROR:         return "Protocol error";
        case SSH_DISCONNECT_KEY_EXCHANGE_FAILED:    return "Key exchange failed";
        case SSH_DISCONNECT_RESERVED:               return "Reserved";
        case SSH_DISCONNECT_MAC_ERROR:              return "MAC error";
        case SSH_DISCONNECT_COMPRESSION_ERROR:      return "Compression error";
        case SSH_DISCONNECT_SERVICE_NOT_AVAILABLE:  return "Service not available";
        case SSH_DISCONNECT_PROTOCOL_VERSION:       return "Protocol version not supported";
        case SSH_DISCONNECT_HOST_KEY_NOT_VERIFIABLE: return "Host key not verifiable";
        case SSH_DISCONNECT_CONNECTION_LOST:        return "Connection lost";
        case SSH_DISCONNECT_BY_APPLICATION:         return "Disconnected by application";
        case SSH_DISCONNECT_TOO_MANY_CONNECTIONS:   return "Too many connections";
        case SSH_DISCONNECT_AUTH_CANCELLED:         return "Auth cancelled";
        case SSH_DISCONNECT_NO_MORE_AUTH_METHODS:   return "No more auth methods";
        case SSH_DISCONNECT_ILLEGAL_USER_NAME:      return "Illegal user name";
        default: return "Unknown reason";
    }
}

// 解析版本字符串 (如 "SSH-2.0-OpenSSH_8.9 Ubuntu-3")
static bool parse_version_string(const char* version_str, SshVersionInfo* info) {
    if (!version_str || !info) return false;

    strncpy(info->version_string, version_str, SSH_VERSION_MAX_LEN);
    info->version_string[SSH_VERSION_MAX_LEN] = '\0';
    info->proto_version[0] = '\0';
    info->software_version[0] = '\0';
    info->comments[0] = '\0';

    // 格式: SSH-protoversion-softwareversion SP comments
    if (strncmp(version_str, "SSH-", 4) != 0) return false;

    const char* p = version_str + 4;

    // 提取协议版本 (到下一个'-')
    const char* dash = strchr(p, '-');
    if (!dash) return false;

    size_t proto_len = (size_t)(dash - p);
    if (proto_len >= sizeof(info->proto_version)) {
        proto_len = sizeof(info->proto_version) - 1;
    }
    memcpy(info->proto_version, p, proto_len);
    info->proto_version[proto_len] = '\0';

    // 提取软件版本 (到空格或行尾)
    p = dash + 1;
    const char* space = strchr(p, ' ');
    if (space) {
        size_t sw_len = (size_t)(space - p);
        if (sw_len >= sizeof(info->software_version)) {
            sw_len = sizeof(info->software_version) - 1;
        }
        memcpy(info->software_version, p, sw_len);
        info->software_version[sw_len] = '\0';

        // 提取注释
        p = space + 1;
        strncpy(info->comments, p, sizeof(info->comments) - 1);
        info->comments[sizeof(info->comments) - 1] = '\0';
    } else {
        strncpy(info->software_version, p, sizeof(info->software_version) - 1);
        info->software_version[sizeof(info->software_version) - 1] = '\0';
    }

    return true;
}

// 读取SSH字符串 (uint32长度 + 数据)
static bool read_ssh_string(const uint8_t* buf, size_t buf_size, size_t* offset,
                            char** out_str) {
    if (*offset + 4 > buf_size) return false;

    uint32_t str_len = read_uint32_be(buf + *offset);
    *offset += 4;

    if (str_len > 65535 || *offset + str_len > buf_size) {
        return false;
    }

    char* str = (char*)DEC_MALLOC_CAT(str_len + 1, MEM_CATEGORY_SSH_DECODER);
    if (!str) return false;

    if (str_len > 0) {
        memcpy(str, buf + *offset, str_len);
    }
    str[str_len] = '\0';
    *offset += str_len;

    *out_str = str;
    return true;
}

// 释放密钥交换初始化数据中的字符串
static void free_kexinit(SshKexInit* kexinit) {
    if (!kexinit) return;
    if (kexinit->kex_algorithms) { DEC_FREE_CAT(kexinit->kex_algorithms); kexinit->kex_algorithms = NULL; }
    if (kexinit->server_host_key_algorithms) { DEC_FREE_CAT(kexinit->server_host_key_algorithms); kexinit->server_host_key_algorithms = NULL; }
    if (kexinit->encryption_client_to_server) { DEC_FREE_CAT(kexinit->encryption_client_to_server); kexinit->encryption_client_to_server = NULL; }
    if (kexinit->encryption_server_to_client) { DEC_FREE_CAT(kexinit->encryption_server_to_client); kexinit->encryption_server_to_client = NULL; }
    if (kexinit->mac_client_to_server) { DEC_FREE_CAT(kexinit->mac_client_to_server); kexinit->mac_client_to_server = NULL; }
    if (kexinit->mac_server_to_client) { DEC_FREE_CAT(kexinit->mac_server_to_client); kexinit->mac_server_to_client = NULL; }
    if (kexinit->compression_client_to_server) { DEC_FREE_CAT(kexinit->compression_client_to_server); kexinit->compression_client_to_server = NULL; }
    if (kexinit->compression_server_to_client) { DEC_FREE_CAT(kexinit->compression_server_to_client); kexinit->compression_server_to_client = NULL; }
}

// ============================================================
// 核心解码器函数
// ============================================================

// 创建SSH解码器
Decoder* ssh_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_SSH_DECODER);
    if (!decoder) return NULL;

    SshDecoderData* data = (SshDecoderData*)DEC_MALLOC_CAT(sizeof(SshDecoderData), MEM_CATEGORY_SSH_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(decoder, 0, sizeof(Decoder));
    memset(data, 0, sizeof(SshDecoderData));
    strncpy(data->protocol, "ssh", sizeof(data->protocol) - 1);

    decoder->private_data = data;
    decoder->init = ssh_init;
    decoder->reset = ssh_reset;
    decoder->decode = ssh_decode;
    decoder->get_protocol = ssh_get_protocol;
    decoder->destroy = NULL;
    decoder->get_metadata = NULL;
    decoder->free_metadata = NULL;

    decoder->mem_category = MEM_CATEGORY_SSH_DECODER;
    return decoder;
}

static bool ssh_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;

    SshDecoderData* data = (SshDecoderData*)decoder->private_data;
    data->buffer_capacity = 32768;
    data->buffer = (uint8_t*)DEC_MALLOC(decoder, data->buffer_capacity);
    if (!data->buffer) return false;

    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = SSH_STATE_VERSION;
    data->offset = 0;

    memset(&data->client_version, 0, sizeof(SshVersionInfo));
    memset(&data->server_version, 0, sizeof(SshVersionInfo));
    memset(&data->current_packet, 0, sizeof(SshPacketHeader));
    memset(&data->client_kexinit, 0, sizeof(SshKexInit));
    memset(&data->server_kexinit, 0, sizeof(SshKexInit));

    data->packet_count = 0;
    data->channel_count = 0;
    data->auth_attempt_count = 0;
    data->error_count = 0;

    LANG_PRINT("SSH decoder initialized\n", "SSH解码器已初始化\n");
    return true;
}

static void ssh_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;

    SshDecoderData* data = (SshDecoderData*)decoder->private_data;

    free_kexinit(&data->client_kexinit);
    free_kexinit(&data->server_kexinit);

    data->buffer_size = 0;
    data->state = SSH_STATE_VERSION;
    data->offset = 0;

    memset(&data->client_version, 0, sizeof(SshVersionInfo));
    memset(&data->server_version, 0, sizeof(SshVersionInfo));
    memset(&data->current_packet, 0, sizeof(SshPacketHeader));
    memset(&data->client_kexinit, 0, sizeof(SshKexInit));
    memset(&data->server_kexinit, 0, sizeof(SshKexInit));

    LANG_PRINT("SSH decoder reset\n", "SSH解码器已重置\n");
}

static const char* ssh_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "unknown";
    SshDecoderData* data = (SshDecoderData*)decoder->private_data;
    return data->protocol;
}

static size_t ssh_decode(Decoder* decoder, const uint8_t* input, size_t len,
                         bool is_final, uint8_t* out, size_t out_size) {
    if (!decoder || !decoder->private_data || !input) return 0;

    SshDecoderData* data = (SshDecoderData*)decoder->private_data;

    // 追加数据到缓冲区
    if (data->buffer_size + len > data->buffer_capacity) {
        size_t new_capacity = data->buffer_capacity * 2;
        while (new_capacity < data->buffer_size + len) {
            new_capacity *= 2;
        }
        uint8_t* new_buffer = (uint8_t*)DEC_REALLOC(decoder, data->buffer, new_capacity);
        if (!new_buffer) {
            data->state = SSH_STATE_ERROR;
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
           data->state != SSH_STATE_COMPLETE &&
           data->state != SSH_STATE_ERROR) {
        SshStateHandler handler = NULL;
        for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
            if (g_state_machine[i].state == data->state) {
                handler = g_state_machine[i].handler;
                break;
            }
        }

        if (handler) {
            continue_processing = handler(data);
        } else {
            data->state = SSH_STATE_ERROR;
            break;
        }
    }

    if (data->state == SSH_STATE_COMPLETE && is_final) {
        ssh_reset(decoder);
    }

    return 0;
}

// ============================================================
// 状态处理函数实现
// ============================================================

// 处理版本交换阶段
static bool handle_version(SshDecoderData* data) {
    // 扫描缓冲区中的换行符 (\r\n 或 \n)
    const uint8_t* buf = data->buffer + data->offset;
    size_t remaining = data->buffer_size - data->offset;

    size_t line_end = 0;
    bool found = false;
    for (size_t i = 0; i < remaining; i++) {
        if (buf[i] == '\n') {
            line_end = i;
            found = true;
            break;
        }
    }

    if (!found) return false; // 需要更多数据

    // 提取版本字符串 (去除 \r\n 或 \n)
    size_t line_len = line_end;
    if (line_len > 0 && buf[line_len - 1] == '\r') {
        line_len--;
    }

    if (line_len == 0 || line_len > SSH_VERSION_MAX_LEN) {
        data->state = SSH_STATE_ERROR;
        return false;
    }

    char version_str[SSH_VERSION_MAX_LEN + 1];
    memcpy(version_str, buf, line_len);
    version_str[line_len] = '\0';

    // 判断是客户端还是服务端版本
    bool is_client = (data->client_version.version_string[0] == '\0');
    SshVersionInfo* target = is_client ? &data->client_version : &data->server_version;

    if (!parse_version_string(version_str, target)) {
        // 可能是非SSH banner行，跳过
        data->offset += line_end + 1;
        return true;
    }

    data->offset += line_end + 1;
    data->packet_count++;

    if (is_client) {
        LANG_PRINT("SSH Client Version: %s (proto=%s, software=%s)\n",
                   "SSH客户端版本: %s (协议=%s, 软件=%s)\n",
                   target->version_string, target->proto_version, target->software_version);
    } else {
        LANG_PRINT("SSH Server Version: %s (proto=%s, software=%s)\n",
                   "SSH服务端版本: %s (协议=%s, 软件=%s)\n",
                   target->version_string, target->proto_version, target->software_version);
    }

    // 两端版本都收到后，转到KEXINIT
    if (data->client_version.version_string[0] != '\0' &&
        data->server_version.version_string[0] != '\0') {
        LANG_PRINT("SSH version exchange complete, entering key exchange\n",
                   "SSH版本交换完成，进入密钥交换阶段\n");
        data->state = SSH_STATE_KEXINIT;
    }

    return true;
}

// 处理密钥交换初始化阶段
static bool handle_kexinit(SshDecoderData* data) {
    size_t remaining = data->buffer_size - data->offset;

    // 需要至少5字节包头
    if (remaining < SSH_PACKET_HEADER_LEN) return false;

    const uint8_t* buf = data->buffer + data->offset;
    uint32_t packet_length = read_uint32_be(buf);
    uint8_t padding_length = buf[4];

    // 检查是否有完整的包
    if (remaining < 4 + packet_length) return false;

    // 包长度合理性检查
    if (packet_length < 2 || packet_length > 262144) {
        data->state = SSH_STATE_ERROR;
        return false;
    }

    data->current_packet.packet_length = packet_length;
    data->current_packet.padding_length = padding_length;

    // 读取消息类型
    uint8_t msg_type = buf[5];
    data->packet_count++;

    if (msg_type == SSH_MSG_KEXINIT) {
        LANG_PRINT("SSH KEXINIT packet received (length=%u)\n",
                   "SSH KEXINIT包已接收 (长度=%u)\n", packet_length);

        // 确定是客户端还是服务端的KEXINIT
        bool is_client_kex = (data->client_kexinit.kex_algorithms == NULL);
        SshKexInit* kexinit = is_client_kex ? &data->client_kexinit : &data->server_kexinit;

        // 解析KEXINIT内容
        size_t pos = data->offset + 6; // 跳过包头(5) + msg_type(1)

        // 读取cookie (16字节)
        if (pos + 16 > data->buffer_size) {
            data->state = SSH_STATE_ERROR;
            return false;
        }
        memcpy(kexinit->cookie, data->buffer + pos, 16);
        pos += 16;

        // 读取算法名称列表 (8个SSH字符串)
        char** algo_fields[] = {
            &kexinit->kex_algorithms,
            &kexinit->server_host_key_algorithms,
            &kexinit->encryption_client_to_server,
            &kexinit->encryption_server_to_client,
            &kexinit->mac_client_to_server,
            &kexinit->mac_server_to_client,
            &kexinit->compression_client_to_server,
            &kexinit->compression_server_to_client,
        };

        const char* algo_names_en[] = {
            "KEX algorithms", "Host key algorithms",
            "Encryption C->S", "Encryption S->C",
            "MAC C->S", "MAC S->C",
            "Compression C->S", "Compression S->C",
        };
        const char* algo_names_cn[] = {
            "密钥交换算法", "主机密钥算法",
            "加密算法 C->S", "加密算法 S->C",
            "MAC算法 C->S", "MAC算法 S->C",
            "压缩算法 C->S", "压缩算法 S->C",
        };

        for (int i = 0; i < 8; i++) {
            if (!read_ssh_string(data->buffer, data->buffer_size, &pos, algo_fields[i])) {
                data->state = SSH_STATE_ERROR;
                return false;
            }
            LANG_PRINT("  %s: %s\n", "  %s: %s\n",
                       is_english_mode() ? algo_names_en[i] : algo_names_cn[i],
                       *algo_fields[i] ? *algo_fields[i] : "");
        }

        // 读取 first_kex_packet_follows (bool) 和 reserved (uint32)
        if (pos + 5 <= data->buffer_size) {
            kexinit->first_kex_packet_follows = (data->buffer[pos] != 0);
            pos += 5; // 1 byte bool + 4 bytes reserved
        }
    }

    // 跳过整个包
    data->offset += 4 + packet_length;

    // 两端KEXINIT都收到后，转到KEX
    if (data->client_kexinit.kex_algorithms != NULL &&
        data->server_kexinit.kex_algorithms != NULL) {
        LANG_PRINT("SSH KEXINIT exchange complete, entering key exchange\n",
                   "SSH KEXINIT交换完成，进入密钥交换阶段\n");
        data->state = SSH_STATE_KEX;
    }

    return true;
}

// 处理密钥交换阶段
static bool handle_kex(SshDecoderData* data) {
    size_t remaining = data->buffer_size - data->offset;

    if (remaining < SSH_PACKET_HEADER_LEN) return false;

    const uint8_t* buf = data->buffer + data->offset;
    uint32_t packet_length = read_uint32_be(buf);
    uint8_t padding_length = buf[4];

    if (remaining < 4 + packet_length) return false;

    if (packet_length < 2 || packet_length > 262144) {
        data->state = SSH_STATE_ERROR;
        return false;
    }

    data->current_packet.packet_length = packet_length;
    data->current_packet.padding_length = padding_length;

    uint8_t msg_type = buf[5];
    data->packet_count++;

    if (msg_type == SSH_MSG_KEXDH_INIT) {
        LANG_PRINT("SSH KEXDH_INIT: Diffie-Hellman key exchange initiated\n",
                   "SSH KEXDH_INIT: Diffie-Hellman密钥交换已发起\n");
    } else if (msg_type == SSH_MSG_KEXDH_REPLY) {
        LANG_PRINT("SSH KEXDH_REPLY: Diffie-Hellman key exchange reply received\n",
                   "SSH KEXDH_REPLY: Diffie-Hellman密钥交换应答已接收\n");
    } else {
        LANG_PRINT("SSH KEX message: %s (%u)\n",
                   "SSH密钥交换消息: %s (%u)\n",
                   get_msg_type_name(msg_type), (unsigned)msg_type);
    }

    // 跳过整个包
    data->offset += 4 + packet_length;

    // KEXDH_REPLY后转到NEWKEYS
    if (msg_type == SSH_MSG_KEXDH_REPLY) {
        LANG_PRINT("SSH key exchange complete, waiting for NEWKEYS\n",
                   "SSH密钥交换完成，等待NEWKEYS\n");
        data->state = SSH_STATE_NEWKEYS;
    }

    return true;
}

// 处理新密钥生效阶段
static bool handle_newkeys(SshDecoderData* data) {
    size_t remaining = data->buffer_size - data->offset;

    if (remaining < SSH_PACKET_HEADER_LEN) return false;

    const uint8_t* buf = data->buffer + data->offset;
    uint32_t packet_length = read_uint32_be(buf);

    if (remaining < 4 + packet_length) return false;

    if (packet_length < 2 || packet_length > 262144) {
        data->state = SSH_STATE_ERROR;
        return false;
    }

    data->current_packet.packet_length = packet_length;
    data->current_packet.padding_length = buf[4];

    uint8_t msg_type = buf[5];
    data->packet_count++;

    if (msg_type == SSH_MSG_NEWKEYS) {
        LANG_PRINT("SSH NEWKEYS: New keys activated\n",
                   "SSH NEWKEYS: 新密钥已生效\n");
    } else {
        LANG_PRINT("SSH message during NEWKEYS phase: %s (%u)\n",
                   "SSH NEWKEYS阶段消息: %s (%u)\n",
                   get_msg_type_name(msg_type), (unsigned)msg_type);
    }

    data->offset += 4 + packet_length;

    if (msg_type == SSH_MSG_NEWKEYS) {
        LANG_PRINT("SSH entering authentication phase\n",
                   "SSH进入认证阶段\n");
        data->state = SSH_STATE_AUTH;
    }

    return true;
}

// 处理用户认证阶段
static bool handle_auth(SshDecoderData* data) {
    size_t remaining = data->buffer_size - data->offset;

    if (remaining < SSH_PACKET_HEADER_LEN) return false;

    const uint8_t* buf = data->buffer + data->offset;
    uint32_t packet_length = read_uint32_be(buf);

    if (remaining < 4 + packet_length) return false;

    if (packet_length < 2 || packet_length > 262144) {
        data->state = SSH_STATE_ERROR;
        return false;
    }

    data->current_packet.packet_length = packet_length;
    data->current_packet.padding_length = buf[4];

    uint8_t msg_type = buf[5];
    data->packet_count++;

    switch (msg_type) {
        case SSH_MSG_USERAUTH_REQUEST:
            data->auth_attempt_count++;
            LANG_PRINT("SSH USERAUTH_REQUEST: Authentication attempt #%u\n",
                       "SSH USERAUTH_REQUEST: 第%u次认证尝试\n",
                       data->auth_attempt_count);
            break;
        case SSH_MSG_USERAUTH_FAILURE:
            LANG_PRINT("SSH USERAUTH_FAILURE: Authentication failed\n",
                       "SSH USERAUTH_FAILURE: 认证失败\n");
            break;
        case SSH_MSG_USERAUTH_SUCCESS:
            LANG_PRINT("SSH USERAUTH_SUCCESS: Authentication successful\n",
                       "SSH USERAUTH_SUCCESS: 认证成功\n");
            break;
        case SSH_MSG_USERAUTH_BANNER:
            LANG_PRINT("SSH USERAUTH_BANNER: Server banner received\n",
                       "SSH USERAUTH_BANNER: 服务端横幅已接收\n");
            break;
        case SSH_MSG_SERVICE_REQUEST:
            LANG_PRINT("SSH SERVICE_REQUEST\n", "SSH服务请求\n");
            break;
        case SSH_MSG_SERVICE_ACCEPT:
            LANG_PRINT("SSH SERVICE_ACCEPT\n", "SSH服务接受\n");
            break;
        default:
            LANG_PRINT("SSH auth phase message: %s (%u)\n",
                       "SSH认证阶段消息: %s (%u)\n",
                       get_msg_type_name(msg_type), (unsigned)msg_type);
            break;
    }

    data->offset += 4 + packet_length;

    if (msg_type == SSH_MSG_USERAUTH_SUCCESS) {
        LANG_PRINT("SSH authentication complete, entering channel phase\n",
                   "SSH认证完成，进入通道阶段\n");
        data->state = SSH_STATE_CHANNEL;
    }

    return true;
}

// 处理通道管理阶段
static bool handle_channel(SshDecoderData* data) {
    size_t remaining = data->buffer_size - data->offset;

    if (remaining < SSH_PACKET_HEADER_LEN) return false;

    const uint8_t* buf = data->buffer + data->offset;
    uint32_t packet_length = read_uint32_be(buf);

    if (remaining < 4 + packet_length) return false;

    if (packet_length < 2 || packet_length > 262144) {
        data->state = SSH_STATE_ERROR;
        return false;
    }

    data->current_packet.packet_length = packet_length;
    data->current_packet.padding_length = buf[4];

    uint8_t msg_type = buf[5];
    data->packet_count++;

    switch (msg_type) {
        case SSH_MSG_CHANNEL_OPEN:
            data->channel_count++;
            LANG_PRINT("SSH CHANNEL_OPEN: Channel #%u open request\n",
                       "SSH CHANNEL_OPEN: 通道#%u打开请求\n",
                       data->channel_count);
            break;
        case SSH_MSG_CHANNEL_OPEN_CONFIRMATION:
            LANG_PRINT("SSH CHANNEL_OPEN_CONFIRMATION: Channel confirmed\n",
                       "SSH CHANNEL_OPEN_CONFIRMATION: 通道已确认\n");
            break;
        case SSH_MSG_CHANNEL_OPEN_FAILURE:
            LANG_PRINT("SSH CHANNEL_OPEN_FAILURE: Channel open failed\n",
                       "SSH CHANNEL_OPEN_FAILURE: 通道打开失败\n");
            break;
        case SSH_MSG_CHANNEL_DATA:
            LANG_PRINT("SSH CHANNEL_DATA: Data on channel (packet_len=%u)\n",
                       "SSH CHANNEL_DATA: 通道数据 (包长度=%u)\n",
                       packet_length);
            break;
        case SSH_MSG_CHANNEL_EOF:
            LANG_PRINT("SSH CHANNEL_EOF: Channel end of file\n",
                       "SSH CHANNEL_EOF: 通道文件结束\n");
            break;
        case SSH_MSG_CHANNEL_CLOSE:
            LANG_PRINT("SSH CHANNEL_CLOSE: Channel closed\n",
                       "SSH CHANNEL_CLOSE: 通道已关闭\n");
            break;
        case SSH_MSG_DISCONNECT: {
            uint32_t reason = 0;
            if (packet_length >= 6) {
                reason = read_uint32_be(buf + 6);
            }
            LANG_PRINT("SSH DISCONNECT: %s (code=%u)\n",
                       "SSH DISCONNECT: %s (代码=%u)\n",
                       get_disconnect_reason(reason), reason);
            data->offset += 4 + packet_length;
            data->state = SSH_STATE_COMPLETE;
            return true;
        }
        default:
            LANG_PRINT("SSH channel phase message: %s (%u)\n",
                       "SSH通道阶段消息: %s (%u)\n",
                       get_msg_type_name(msg_type), (unsigned)msg_type);
            break;
    }

    data->offset += 4 + packet_length;

    // 收到通道数据后转到DATA状态
    if (msg_type == SSH_MSG_CHANNEL_DATA) {
        LANG_PRINT("SSH entering data transfer phase\n",
                   "SSH进入数据传输阶段\n");
        data->state = SSH_STATE_DATA;
    }

    return true;
}

// 处理数据传输阶段
static bool handle_data(SshDecoderData* data) {
    size_t remaining = data->buffer_size - data->offset;

    if (remaining < SSH_PACKET_HEADER_LEN) return false;

    const uint8_t* buf = data->buffer + data->offset;
    uint32_t packet_length = read_uint32_be(buf);

    if (remaining < 4 + packet_length) return false;

    if (packet_length < 2 || packet_length > 262144) {
        data->state = SSH_STATE_ERROR;
        return false;
    }

    data->current_packet.packet_length = packet_length;
    data->current_packet.padding_length = buf[4];

    uint8_t msg_type = buf[5];
    data->packet_count++;

    LANG_PRINT("SSH data packet: %s (%u), length=%u, total_packets=%u\n",
               "SSH数据包: %s (%u), 长度=%u, 总包数=%u\n",
               get_msg_type_name(msg_type), (unsigned)msg_type,
               packet_length, data->packet_count);

    // 检查断开连接或通道关闭
    if (msg_type == SSH_MSG_DISCONNECT) {
        uint32_t reason = 0;
        if (packet_length >= 6) {
            reason = read_uint32_be(buf + 6);
        }
        LANG_PRINT("SSH DISCONNECT during data: %s (code=%u)\n",
                   "SSH数据传输中断开: %s (代码=%u)\n",
                   get_disconnect_reason(reason), reason);
        data->offset += 4 + packet_length;
        data->state = SSH_STATE_COMPLETE;
        return true;
    }

    if (msg_type == SSH_MSG_CHANNEL_CLOSE) {
        LANG_PRINT("SSH channel closed during data transfer\n",
                   "SSH数据传输中通道关闭\n");
        data->offset += 4 + packet_length;
        data->state = SSH_STATE_COMPLETE;
        return true;
    }

    if (msg_type == SSH_MSG_CHANNEL_EOF) {
        LANG_PRINT("SSH channel EOF during data transfer\n",
                   "SSH数据传输中通道EOF\n");
    }

    data->offset += 4 + packet_length;
    return true;
}

// 处理完成状态
static bool handle_complete(SshDecoderData* data) {
    LANG_PRINT("SSH session parsed: %u packets, %u channels, %u auth attempts, %zu bytes\n",
               "SSH会话解析完成: %u个包, %u个通道, %u次认证尝试, %zu字节\n",
               data->packet_count, data->channel_count,
               data->auth_attempt_count, data->total_bytes);
    return false;
}

// 处理错误状态
static bool handle_error(SshDecoderData* data) {
    data->error_count++;
    LANG_PRINT("SSH parsing error (error_count=%u, state_offset=%zu)\n",
               "SSH解析错误 (错误计数=%u, 状态偏移=%zu)\n",
               data->error_count, data->offset);
    return false;
}
