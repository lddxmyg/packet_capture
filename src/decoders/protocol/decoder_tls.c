#include "decoders/protocol/decoder_tls.h"
#include "decoder_internal.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#define TLS_MAX_RECORD_LENGTH  16640  // 2^14 + 256 (max plaintext + expansion)
static bool tls_init(Decoder* decoder);
static void tls_reset(Decoder* decoder);
static void tls_destroy(Decoder* decoder);
static size_t tls_decode(Decoder* decoder, const uint8_t* data, size_t len,
                         bool is_final, uint8_t* out, size_t out_size);
static const char* tls_get_protocol(Decoder* decoder);

// 状态处理函数
static bool handle_record_header(TlsDecoderData* data);
static bool handle_record_data(TlsDecoderData* data);
static bool handle_handshake(TlsDecoderData* data);
static bool handle_change_cipher_spec(TlsDecoderData* data);
static bool handle_alert(TlsDecoderData* data);
static bool handle_application_data(TlsDecoderData* data);
static bool handle_complete(TlsDecoderData* data);
static bool handle_error(TlsDecoderData* data);

// 辅助函数
static uint16_t read_uint16_be(const uint8_t* data);
static uint32_t read_uint24_be(const uint8_t* data);
static const char* get_version_string(uint16_t version);
static const char* get_handshake_type_string(uint8_t type);
static const char* get_content_type_string(uint8_t type);

// 状态机映射表
static const TlsStateMachineEntry g_state_machine[] = {
    {TLS_STATE_RECORD_HEADER,      handle_record_header},
    {TLS_STATE_RECORD_DATA,        handle_record_data},
    {TLS_STATE_HANDSHAKE,          handle_handshake},
    {TLS_STATE_CHANGE_CIPHER_SPEC, handle_change_cipher_spec},
    {TLS_STATE_ALERT,              handle_alert},
    {TLS_STATE_APPLICATION_DATA,   handle_application_data},
    {TLS_STATE_COMPLETE,           handle_complete},
    {TLS_STATE_ERROR,              handle_error},
};

// ============================================================
// 辅助函数实现
// ============================================================

// 读取16位大端整数
static uint16_t read_uint16_be(const uint8_t* data) {
    return (uint16_t)((data[0] << 8) | data[1]);
}

// 读取24位大端整数
static uint32_t read_uint24_be(const uint8_t* data) {
    return (uint32_t)((data[0] << 16) | (data[1] << 8) | data[2]);
}

// 获取TLS版本字符串
static const char* get_version_string(uint16_t version) {
    switch (version) {
        case TLS_VERSION_SSL30: return "SSL 3.0";
        case TLS_VERSION_TLS10: return "TLS 1.0";
        case TLS_VERSION_TLS11: return "TLS 1.1";
        case TLS_VERSION_TLS12: return "TLS 1.2";
        case TLS_VERSION_TLS13: return "TLS 1.3";
        default: return "Unknown";
    }
}

// 获取握手消息类型字符串
static const char* get_handshake_type_string(uint8_t type) {
    switch (type) {
        case TLS_HANDSHAKE_HELLO_REQUEST:       return "HelloRequest";
        case TLS_HANDSHAKE_CLIENT_HELLO:        return "ClientHello";
        case TLS_HANDSHAKE_SERVER_HELLO:        return "ServerHello";
        case TLS_HANDSHAKE_NEW_SESSION_TICKET:  return "NewSessionTicket";
        case TLS_HANDSHAKE_ENCRYPTED_EXTENSIONS: return "EncryptedExtensions";
        case TLS_HANDSHAKE_CERTIFICATE:         return "Certificate";
        case TLS_HANDSHAKE_SERVER_KEY_EXCHANGE:  return "ServerKeyExchange";
        case TLS_HANDSHAKE_CERTIFICATE_REQUEST:  return "CertificateRequest";
        case TLS_HANDSHAKE_SERVER_HELLO_DONE:   return "ServerHelloDone";
        case TLS_HANDSHAKE_CERTIFICATE_VERIFY:  return "CertificateVerify";
        case TLS_HANDSHAKE_CLIENT_KEY_EXCHANGE: return "ClientKeyExchange";
        case TLS_HANDSHAKE_FINISHED:            return "Finished";
        default: return "Unknown";
    }
}

// 获取内容类型字符串
static const char* get_content_type_string(uint8_t type) {
    switch (type) {
        case TLS_CONTENT_CHANGE_CIPHER_SPEC: return "ChangeCipherSpec";
        case TLS_CONTENT_ALERT:              return "Alert";
        case TLS_CONTENT_HANDSHAKE:          return "Handshake";
        case TLS_CONTENT_APPLICATION_DATA:   return "ApplicationData";
        default: return "Unknown";
    }
}

// ============================================================
// 核心解码器函数
// ============================================================

// 创建TLS解码器
Decoder* tls_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_TLS_DECODER);
    if (!decoder) return NULL;

    TlsDecoderData* data = (TlsDecoderData*)DEC_MALLOC_CAT(sizeof(TlsDecoderData), MEM_CATEGORY_TLS_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(decoder, 0, sizeof(Decoder));
    memset(data, 0, sizeof(TlsDecoderData));
    strncpy(data->protocol, "tls", sizeof(data->protocol) - 1);

    decoder->private_data = data;
    decoder->init = tls_init;
    decoder->reset = tls_reset;
    decoder->decode = tls_decode;
    decoder->get_protocol = tls_get_protocol;
    decoder->destroy = tls_destroy;
    decoder->get_metadata = NULL;
    decoder->free_metadata = NULL;

    decoder->mem_category = MEM_CATEGORY_TLS_DECODER;
    return decoder;
}

static bool tls_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;

    TlsDecoderData* data = (TlsDecoderData*)decoder->private_data;
    data->buffer_capacity = 16384;
    data->buffer = (uint8_t*)DEC_MALLOC(decoder, data->buffer_capacity);
    if (!data->buffer) return false;

    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = TLS_STATE_RECORD_HEADER;
    data->offset = 0;

    memset(&data->current_record, 0, sizeof(TlsRecordHeader));
    memset(&data->current_handshake, 0, sizeof(TlsHandshakeHeader));
    memset(&data->client_hello, 0, sizeof(TlsClientHello));
    memset(&data->server_hello, 0, sizeof(TlsServerHello));

    data->record_count = 0;
    data->handshake_count = 0;
    data->alert_count = 0;
    data->error_count = 0;

    LANG_PRINT("TLS decoder initialized\n", "TLS解码器已初始化\n");
    return true;
}

static void tls_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;

    TlsDecoderData* data = (TlsDecoderData*)decoder->private_data;

    // 释放ClientHello动态字段
    if (data->client_hello.session_id) {
        DEC_FREE(decoder, data->client_hello.session_id);
    }
    if (data->client_hello.cipher_suites) {
        DEC_FREE(decoder, data->client_hello.cipher_suites);
    }
    if (data->client_hello.compression_methods) {
        DEC_FREE(decoder, data->client_hello.compression_methods);
    }
    if (data->client_hello.extensions) {
        DEC_FREE(decoder, data->client_hello.extensions);
    }

    // 释放ServerHello动态字段
    if (data->server_hello.session_id) {
        DEC_FREE(decoder, data->server_hello.session_id);
    }
    if (data->server_hello.extensions) {
        DEC_FREE(decoder, data->server_hello.extensions);
    }

    data->buffer_size = 0;
    data->state = TLS_STATE_RECORD_HEADER;
    data->offset = 0;

    memset(&data->current_record, 0, sizeof(TlsRecordHeader));
    memset(&data->current_handshake, 0, sizeof(TlsHandshakeHeader));
    memset(&data->client_hello, 0, sizeof(TlsClientHello));
    memset(&data->server_hello, 0, sizeof(TlsServerHello));

    LANG_PRINT("TLS decoder reset", "TLS解码器已重置");
}

static void tls_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        TlsDecoderData* data = (TlsDecoderData*)decoder->private_data;

        // 释放ClientHello动态字段
        if (data->client_hello.session_id)
            DEC_FREE(decoder, data->client_hello.session_id);
        if (data->client_hello.cipher_suites)
            DEC_FREE(decoder, data->client_hello.cipher_suites);
        if (data->client_hello.compression_methods)
            DEC_FREE(decoder, data->client_hello.compression_methods);
        if (data->client_hello.extensions)
            DEC_FREE(decoder, data->client_hello.extensions);

        // 释放ServerHello动态字段
        if (data->server_hello.session_id)
            DEC_FREE(decoder, data->server_hello.session_id);
        if (data->server_hello.extensions)
            DEC_FREE(decoder, data->server_hello.extensions);

        // 释放缓冲区
        if (data->buffer)
            DEC_FREE(decoder, data->buffer);

        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}

static const char* tls_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "unknown";
    TlsDecoderData* data = (TlsDecoderData*)decoder->private_data;
    return data->protocol;
}

static size_t tls_decode(Decoder* decoder, const uint8_t* input, size_t len,
                         bool is_final, uint8_t* out, size_t out_size) {
    if (!decoder || !decoder->private_data || !input) return 0;

    TlsDecoderData* data = (TlsDecoderData*)decoder->private_data;

    // 追加数据到缓冲区
    if (data->buffer_size + len > data->buffer_capacity) {
        size_t new_capacity = data->buffer_capacity * 2;
        while (new_capacity < data->buffer_size + len) {
            new_capacity *= 2;
        }
        uint8_t* new_buffer = (uint8_t*)DEC_REALLOC(decoder, data->buffer, new_capacity);
        if (!new_buffer) {
            data->state = TLS_STATE_ERROR;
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
    while (continue_processing && data->state != TLS_STATE_COMPLETE && data->state != TLS_STATE_ERROR) {
        TlsStateHandler handler = NULL;
        for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
            if (g_state_machine[i].state == data->state) {
                handler = g_state_machine[i].handler;
                break;
            }
        }

        if (handler) {
            continue_processing = handler(data);
        } else {
            data->state = TLS_STATE_ERROR;
            break;
        }
    }

    // 压缩缓冲区: 将未处理数据移到开头, 释放已处理空间
    if (data->offset > 0 && data->offset < data->buffer_size) {
        size_t remaining = data->buffer_size - data->offset;
        memmove(data->buffer, data->buffer + data->offset, remaining);
        data->buffer_size = remaining;
        data->offset = 0;
    } else if (data->offset >= data->buffer_size) {
        // 全部处理完毕, 清空缓冲区
        data->buffer_size = 0;
        data->offset = 0;
    }

    // 出错或请求最终化时进行重置
    if ((data->state == TLS_STATE_ERROR || data->state == TLS_STATE_COMPLETE) && is_final) {
        tls_reset(decoder);
    }

    return 0;
}

// ============================================================
// 状态处理函数实现
// ============================================================

// 处理TLS记录头部 (5字节)
static bool handle_record_header(TlsDecoderData* data) {
    if (data->buffer_size - data->offset < TLS_RECORD_HEADER_LEN) {
        return false; // 需要更多数据
    }

    const uint8_t* buf = data->buffer + data->offset;

    data->current_record.content_type = buf[0];
    data->current_record.version = read_uint16_be(buf + 1);
    data->current_record.length = read_uint16_be(buf + 3);
    data->offset += TLS_RECORD_HEADER_LEN;
    data->record_count++;

    // 校验记录长度合法性 (TLS记录最大2^14+256字节)
    if (data->current_record.length > TLS_MAX_RECORD_LENGTH) {
        LANG_PRINT("TLS Record: invalid length %u (max %u)", "TLS记录: 无效长度 %u (最大 %u)",
                   data->current_record.length, (unsigned)TLS_MAX_RECORD_LENGTH);
        data->state = TLS_STATE_ERROR;
        return false;
    }

    LANG_PRINT("TLS Record: type=%s(%u), version=%s(0x%04X), length=%u",
               "TLS记录: 类型=%s(%u), 版本=%s(0x%04X), 长度=%u",
               get_content_type_string(data->current_record.content_type),
               data->current_record.content_type,
               get_version_string(data->current_record.version),
               data->current_record.version,
               data->current_record.length);

    // 根据内容类型转换状态
    switch (data->current_record.content_type) {
        case TLS_CONTENT_HANDSHAKE:
            data->state = TLS_STATE_HANDSHAKE;
            break;
        case TLS_CONTENT_CHANGE_CIPHER_SPEC:
            data->state = TLS_STATE_CHANGE_CIPHER_SPEC;
            break;
        case TLS_CONTENT_ALERT:
            data->state = TLS_STATE_ALERT;
            break;
        case TLS_CONTENT_APPLICATION_DATA:
            data->state = TLS_STATE_APPLICATION_DATA;
            break;
        default:
            // 未知content_type: 可能是加密数据流中的随机字节, 停止解析
            data->error_count++;
            data->state = TLS_STATE_ERROR;
            break;
    }

    return true;
}

// 处理握手消息
static bool handle_handshake(TlsDecoderData* data) {
    // 需要至少4字节的握手头部
    if (data->buffer_size - data->offset < 4) {
        return false; // 需要更多数据
    }

    const uint8_t* buf = data->buffer + data->offset;

    data->current_handshake.msg_type = buf[0];
    data->current_handshake.length = read_uint24_be(buf + 1);
    data->offset += 4;
    data->handshake_count++;

    LANG_PRINT("TLS Handshake: type=%s(%u), length=%u",
               "TLS握手: 类型=%s(%u), 长度=%u",
               get_handshake_type_string(data->current_handshake.msg_type),
               data->current_handshake.msg_type,
               data->current_handshake.length);

    // 检查是否有足够的数据来解析握手消息体
    if (data->buffer_size - data->offset < data->current_handshake.length) {
        // 回退握手头部偏移，等待更多数据
        data->offset -= 4;
        data->handshake_count--;
        return false;
    }

    size_t handshake_start = data->offset;

    // 根据握手消息类型解析
    if (data->current_handshake.msg_type == TLS_HANDSHAKE_CLIENT_HELLO) {
        // ClientHello解析
        if (data->buffer_size - data->offset < 34) {
            data->offset = handshake_start + data->current_handshake.length;
            data->state = TLS_STATE_RECORD_HEADER;
            return true;
        }

        buf = data->buffer + data->offset;
        data->client_hello.version = read_uint16_be(buf);
        memcpy(data->client_hello.random, buf + 2, 32);
        data->offset += 34;

        // session_id
        if (data->offset >= data->buffer_size) {
            data->offset = handshake_start + data->current_handshake.length;
            data->state = TLS_STATE_RECORD_HEADER;
            return true;
        }
        data->client_hello.session_id_len = data->buffer[data->offset];
        data->offset += 1;
        if (data->client_hello.session_id_len > 0) {
            data->offset += data->client_hello.session_id_len; // skip session_id
        }

        // cipher_suites
        if (data->offset + 2 > data->buffer_size) {
            data->offset = handshake_start + data->current_handshake.length;
            data->state = TLS_STATE_RECORD_HEADER;
            return true;
        }
        data->client_hello.cipher_suites_len = read_uint16_be(data->buffer + data->offset);
        data->offset += 2;
        data->offset += data->client_hello.cipher_suites_len; // skip cipher_suites

        // compression_methods
        if (data->offset >= data->buffer_size) {
            data->offset = handshake_start + data->current_handshake.length;
            data->state = TLS_STATE_RECORD_HEADER;
            return true;
        }
        data->client_hello.compression_len = data->buffer[data->offset];
        data->offset += 1;
        data->offset += data->client_hello.compression_len; // skip compression

        LANG_PRINT("  ClientHello: version=%s(0x%04X), session_id_len=%u, cipher_suites_len=%u",
                   "  客户端问候: 版本=%s(0x%04X), 会话ID长度=%u, 密码套件长度=%u",
                   get_version_string(data->client_hello.version),
                   data->client_hello.version,
                   data->client_hello.session_id_len,
                   data->client_hello.cipher_suites_len);

    } else if (data->current_handshake.msg_type == TLS_HANDSHAKE_SERVER_HELLO) {
        // ServerHello解析
        if (data->buffer_size - data->offset < 34) {
            data->offset = handshake_start + data->current_handshake.length;
            data->state = TLS_STATE_RECORD_HEADER;
            return true;
        }

        buf = data->buffer + data->offset;
        data->server_hello.version = read_uint16_be(buf);
        memcpy(data->server_hello.random, buf + 2, 32);
        data->offset += 34;

        // session_id
        if (data->offset >= data->buffer_size) {
            data->offset = handshake_start + data->current_handshake.length;
            data->state = TLS_STATE_RECORD_HEADER;
            return true;
        }
        data->server_hello.session_id_len = data->buffer[data->offset];
        data->offset += 1;
        if (data->server_hello.session_id_len > 0) {
            data->offset += data->server_hello.session_id_len; // skip session_id
        }

        // cipher_suite (2 bytes) + compression_method (1 byte)
        if (data->offset + 3 > data->buffer_size) {
            data->offset = handshake_start + data->current_handshake.length;
            data->state = TLS_STATE_RECORD_HEADER;
            return true;
        }
        data->server_hello.cipher_suite = read_uint16_be(data->buffer + data->offset);
        data->offset += 2;
        data->server_hello.compression_method = data->buffer[data->offset];
        data->offset += 1;

        LANG_PRINT("  ServerHello: version=%s(0x%04X), cipher_suite=0x%04X, compression=%u",
                   "  服务端问候: 版本=%s(0x%04X), 密码套件=0x%04X, 压缩方法=%u",
                   get_version_string(data->server_hello.version),
                   data->server_hello.version,
                   data->server_hello.cipher_suite,
                   data->server_hello.compression_method);
    }

    // 跳过剩余的握手数据
    data->offset = handshake_start + data->current_handshake.length;

    // 回到记录头部状态，准备解析下一个记录
    data->state = TLS_STATE_RECORD_HEADER;
    return true;
}

// 处理密码规格变更
static bool handle_change_cipher_spec(TlsDecoderData* data) {
    // ChangeCipherSpec消息固定1字节，值应为1
    if (data->buffer_size - data->offset < 1) {
        return false; // 需要更多数据
    }

    uint8_t value = data->buffer[data->offset];
    data->offset += 1;

    LANG_PRINT("TLS ChangeCipherSpec: value=%u", "TLS密码规格变更: 值=%u", value);

    data->state = TLS_STATE_RECORD_HEADER;
    return true;
}

// 处理警报消息
static bool handle_alert(TlsDecoderData* data) {
    // Alert消息固定2字节: level(1) + description(1)
    if (data->buffer_size - data->offset < 2) {
        return false; // 需要更多数据
    }

    uint8_t level = data->buffer[data->offset];
    uint8_t description = data->buffer[data->offset + 1];
    data->offset += 2;
    data->alert_count++;

    LANG_PRINT("TLS Alert: level=%s(%u), description=%u",
               "TLS警报: 级别=%s(%u), 描述=%u",
               LANG_CONDITIONAL("Warning", "Fatal", "警告", "致命",
                                level == TLS_ALERT_LEVEL_WARNING),
               level, description);

    data->state = TLS_STATE_RECORD_HEADER;
    return true;
}

// 处理应用数据
static bool handle_application_data(TlsDecoderData* data) {
    // 跳过整个记录的载荷
    if (data->buffer_size - data->offset < data->current_record.length) {
        return false; // 需要更多数据
    }

    LANG_PRINT("TLS ApplicationData: length=%u", "TLS应用数据: 长度=%u",
               data->current_record.length);

    data->offset += data->current_record.length;
    data->state = TLS_STATE_RECORD_HEADER;
    return true;
}

// 处理未知记录数据 (回退处理)
static bool handle_record_data(TlsDecoderData* data) {
    // 跳过整个记录的载荷
    if (data->buffer_size - data->offset < data->current_record.length) {
        return false; // 需要更多数据
    }

    data->offset += data->current_record.length;
    data->state = TLS_STATE_RECORD_HEADER;
    return true;
}

// 处理完成状态
static bool handle_complete(TlsDecoderData* data) {
    LANG_PRINT("TLS record parsed successfully", "TLS记录解析成功");
    return false;
}

// 处理错误状态
static bool handle_error(TlsDecoderData* data) {
    data->error_count++;
    LANG_PRINT("TLS parsing error", "TLS解析错误");
    return false;
}
