#include "decoders/protocol/decoder_snmp.h"
#include "decoder_internal.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// 前向声明
static bool snmp_init(Decoder* decoder);
static void snmp_reset(Decoder* decoder);
static size_t snmp_decode(Decoder* decoder, const uint8_t* data, size_t len,
                          bool is_final, uint8_t* out, size_t out_size);
static const char* snmp_get_protocol(Decoder* decoder);

// 状态处理函数
static bool handle_message_header(SnmpDecoderData* data);
static bool handle_version(SnmpDecoderData* data);
static bool handle_community(SnmpDecoderData* data);
static bool handle_pdu_header(SnmpDecoderData* data);
static bool handle_pdu_fields(SnmpDecoderData* data);
static bool handle_varbind_list(SnmpDecoderData* data);
static bool handle_complete(SnmpDecoderData* data);
static bool handle_error(SnmpDecoderData* data);

// 辅助函数
static int read_ber_length(const uint8_t* buffer, size_t buffer_size,
                           size_t* offset, size_t* length);
static int read_ber_integer(const uint8_t* buffer, size_t buffer_size,
                            size_t* offset, int32_t* value);
static int parse_oid(const uint8_t* buffer, size_t length, char* oid_str, size_t oid_str_size);
static void free_varbinds(SnmpVarbind* vb);

// 状态机映射表
static const SnmpStateMachineEntry g_state_machine[] = {
    {SNMP_STATE_MESSAGE_HEADER, handle_message_header},
    {SNMP_STATE_VERSION,        handle_version},
    {SNMP_STATE_COMMUNITY,      handle_community},
    {SNMP_STATE_PDU_HEADER,     handle_pdu_header},
    {SNMP_STATE_PDU_FIELDS,     handle_pdu_fields},
    {SNMP_STATE_VARBIND_LIST,   handle_varbind_list},
    {SNMP_STATE_COMPLETE,       handle_complete},
    {SNMP_STATE_ERROR,          handle_error},
};

// 创建SNMP解码器
Decoder* snmp_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_SNMP_DECODER);
    if (!decoder) return NULL;

    SnmpDecoderData* data = (SnmpDecoderData*)DEC_MALLOC_CAT(sizeof(SnmpDecoderData), MEM_CATEGORY_SNMP_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(decoder, 0, sizeof(Decoder));
    memset(data, 0, sizeof(SnmpDecoderData));
    strncpy(data->protocol, "snmp", sizeof(data->protocol) - 1);

    decoder->private_data = data;
    decoder->init = snmp_init;
    decoder->reset = snmp_reset;
    decoder->decode = snmp_decode;
    decoder->get_protocol = snmp_get_protocol;

    decoder->mem_category = MEM_CATEGORY_SNMP_DECODER;
    return decoder;
}

static bool snmp_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;

    SnmpDecoderData* data = (SnmpDecoderData*)decoder->private_data;
    data->buffer_capacity = 8192;
    data->buffer = (uint8_t*)DEC_MALLOC(decoder, data->buffer_capacity);
    if (!data->buffer) return false;

    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = SNMP_STATE_MESSAGE_HEADER;
    data->offset = 0;

    memset(&data->message, 0, sizeof(SnmpMessage));
    data->varbinds_parsed = 0;

    data->get_request_count = 0;
    data->get_next_count = 0;
    data->set_request_count = 0;
    data->get_response_count = 0;
    data->trap_count = 0;
    data->error_count = 0;

    LANG_PRINT("SNMP decoder initialized\n", "SNMP解码器已初始化\n");
    return true;
}

static void snmp_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;

    SnmpDecoderData* data = (SnmpDecoderData*)decoder->private_data;

    // 释放变量绑定链表
    free_varbinds(data->message.pdu.varbinds);

    // 释放团体名
    if (data->message.header.community) {
        DEC_FREE_CAT(data->message.header.community);
    }

    data->buffer_size = 0;
    data->state = SNMP_STATE_MESSAGE_HEADER;
    data->offset = 0;

    memset(&data->message, 0, sizeof(SnmpMessage));
    data->varbinds_parsed = 0;

    LANG_PRINT("SNMP decoder reset\n", "SNMP解码器已重置\n");
}

static const char* snmp_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "unknown";
    SnmpDecoderData* data = (SnmpDecoderData*)decoder->private_data;
    return data->protocol;
}

static size_t snmp_decode(Decoder* decoder, const uint8_t* input, size_t len,
                          bool is_final, uint8_t* out, size_t out_size) {
    if (!decoder || !decoder->private_data || !input) return 0;

    SnmpDecoderData* data = (SnmpDecoderData*)decoder->private_data;

    // 追加数据到缓冲区
    if (data->buffer_size + len > data->buffer_capacity) {
        size_t new_capacity = data->buffer_capacity * 2;
        while (new_capacity < data->buffer_size + len) {
            new_capacity *= 2;
        }
        uint8_t* new_buffer = (uint8_t*)DEC_REALLOC(decoder, data->buffer, new_capacity);
        if (!new_buffer) {
            data->state = SNMP_STATE_ERROR;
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
           data->state != SNMP_STATE_COMPLETE &&
           data->state != SNMP_STATE_ERROR) {
        SnmpStateHandler handler = NULL;
        for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
            if (g_state_machine[i].state == data->state) {
                handler = g_state_machine[i].handler;
                break;
            }
        }

        if (handler) {
            continue_processing = handler(data);
        } else {
            data->state = SNMP_STATE_ERROR;
            break;
        }
    }

    // 如果解析完成，重置状态以处理下一个消息
    if (data->state == SNMP_STATE_COMPLETE && is_final) {
        snmp_reset(decoder);
    }

    return 0;
}

// ============================================================
// 辅助函数
// ============================================================

// 读取BER编码长度
// 返回0成功，-1失败
static int read_ber_length(const uint8_t* buffer, size_t buffer_size,
                           size_t* offset, size_t* length) {
    if (*offset >= buffer_size) return -1;

    uint8_t first = buffer[*offset];
    (*offset)++;

    if (first < 0x80) {
        // 短格式：单字节长度
        *length = first;
        return 0;
    }

    // 长格式：first & 0x7F = 后续长度字节数
    uint8_t num_bytes = first & 0x7F;
    if (num_bytes == 0 || num_bytes > 4) return -1;
    if (*offset + num_bytes > buffer_size) return -1;

    *length = 0;
    for (uint8_t i = 0; i < num_bytes; i++) {
        *length = (*length << 8) | buffer[*offset];
        (*offset)++;
    }

    return 0;
}

// 读取BER编码整数（带标签验证）
// 返回0成功，-1失败
static int read_ber_integer(const uint8_t* buffer, size_t buffer_size,
                            size_t* offset, int32_t* value) {
    if (*offset >= buffer_size) return -1;

    // 检查INTEGER标签
    if (buffer[*offset] != SNMP_ASN1_INTEGER) return -1;
    (*offset)++;

    // 读取长度
    size_t len = 0;
    if (read_ber_length(buffer, buffer_size, offset, &len) < 0) return -1;
    if (len == 0 || len > 4) return -1;
    if (*offset + len > buffer_size) return -1;

    // 读取整数值（有符号，大端序）
    *value = 0;
    if (buffer[*offset] & 0x80) {
        // 负数：符号扩展
        *value = -1;
    }
    for (size_t i = 0; i < len; i++) {
        *value = (*value << 8) | buffer[*offset];
        (*offset)++;
    }

    return 0;
}

// 解析OID编码为可读字符串
static int parse_oid(const uint8_t* buffer, size_t length, char* oid_str, size_t oid_str_size) {
    if (!buffer || length == 0 || !oid_str || oid_str_size == 0) return -1;

    size_t pos = 0;
    int written = 0;

    // 第一个字节编码前两个子标识符: X*40+Y
    if (length > 0) {
        uint32_t first = buffer[0] / 40;
        uint32_t second = buffer[0] % 40;
        written = snprintf(oid_str + pos, oid_str_size - pos, "%u.%u", first, second);
        if (written < 0 || (size_t)written >= oid_str_size - pos) return -1;
        pos += (size_t)written;
    }

    // 后续子标识符使用变长编码
    size_t i = 1;
    while (i < length) {
        uint32_t sub_id = 0;
        // 变长编码：高位bit为1表示还有后续字节
        do {
            if (i >= length) return -1;
            sub_id = (sub_id << 7) | (buffer[i] & 0x7F);
        } while (buffer[i++] & 0x80);

        written = snprintf(oid_str + pos, oid_str_size - pos, ".%u", sub_id);
        if (written < 0 || (size_t)written >= oid_str_size - pos) return -1;
        pos += (size_t)written;
    }

    return 0;
}

// 释放变量绑定链表
static void free_varbinds(SnmpVarbind* vb) {
    while (vb) {
        SnmpVarbind* next = vb->next;
        if (vb->oid) DEC_FREE_CAT(vb->oid);
        if (vb->value) DEC_FREE_CAT(vb->value);
        DEC_FREE_CAT(vb);
        vb = next;
    }
}

// ============================================================
// 状态处理函数
// ============================================================

// 处理消息头部（SEQUENCE标签）
static bool handle_message_header(SnmpDecoderData* data) {
    if (data->offset >= data->buffer_size) return false;

    // SNMP消息以SEQUENCE (0x30)开头
    if (data->buffer[data->offset] != SNMP_ASN1_SEQUENCE) {
        LANG_PRINT("SNMP: invalid message header tag 0x%02X\n",
                   "SNMP: 无效的消息头部标签 0x%02X\n",
                   data->buffer[data->offset]);
        data->state = SNMP_STATE_ERROR;
        return false;
    }
    data->offset++;

    // 读取消息总长度
    size_t msg_len = 0;
    if (read_ber_length(data->buffer, data->buffer_size, &data->offset, &msg_len) < 0) {
        return false; // 需要更多数据
    }

    data->message.header.message_length = msg_len;

    // 检查缓冲区是否有足够数据
    if (data->offset + msg_len > data->buffer_size) {
        return false; // 需要更多数据
    }

    LANG_PRINT("SNMP: message length=%zu\n", "SNMP: 消息长度=%zu\n", msg_len);
    data->state = SNMP_STATE_VERSION;
    return true;
}

// 处理版本号
static bool handle_version(SnmpDecoderData* data) {
    int32_t version = 0;
    if (read_ber_integer(data->buffer, data->buffer_size, &data->offset, &version) < 0) {
        return false;
    }

    data->message.header.version = version;

    const char* ver_str = "unknown";
    switch (version) {
        case SNMP_VERSION_1:  ver_str = "SNMPv1"; break;
        case SNMP_VERSION_2C: ver_str = "SNMPv2c"; break;
        case SNMP_VERSION_3:  ver_str = "SNMPv3"; break;
    }
    LANG_PRINT("SNMP: version=%s (%d)\n", "SNMP: 版本=%s (%d)\n", ver_str, version);

    data->state = SNMP_STATE_COMMUNITY;
    return true;
}

// 处理团体名
static bool handle_community(SnmpDecoderData* data) {
    if (data->offset >= data->buffer_size) return false;

    // 检查OCTET STRING标签 (0x04)
    if (data->buffer[data->offset] != SNMP_ASN1_OCTET_STRING) {
        LANG_PRINT("SNMP: invalid community tag 0x%02X\n",
                   "SNMP: 无效的团体名标签 0x%02X\n",
                   data->buffer[data->offset]);
        data->state = SNMP_STATE_ERROR;
        return false;
    }
    data->offset++;

    // 读取长度
    size_t str_len = 0;
    if (read_ber_length(data->buffer, data->buffer_size, &data->offset, &str_len) < 0) {
        return false;
    }

    if (data->offset + str_len > data->buffer_size) return false;

    // 分配并复制团体名
    char* community = (char*)DEC_MALLOC_CAT(str_len + 1, MEM_CATEGORY_SNMP_DECODER);
    if (!community) {
        data->state = SNMP_STATE_ERROR;
        return false;
    }
    memcpy(community, data->buffer + data->offset, str_len);
    community[str_len] = '\0';
    data->offset += str_len;

    data->message.header.community = community;

    LANG_PRINT("SNMP: community=\"%s\"\n", "SNMP: 团体名=\"%s\"\n", community);
    data->state = SNMP_STATE_PDU_HEADER;
    return true;
}

// 处理PDU头部
static bool handle_pdu_header(SnmpDecoderData* data) {
    if (data->offset >= data->buffer_size) return false;

    uint8_t pdu_tag = data->buffer[data->offset];

    // PDU类型标签范围: 0xA0 - 0xA7
    if (pdu_tag < SNMP_PDU_GET_REQUEST || pdu_tag > SNMP_PDU_SNMPV2_TRAP) {
        LANG_PRINT("SNMP: invalid PDU type 0x%02X\n",
                   "SNMP: 无效的PDU类型 0x%02X\n", pdu_tag);
        data->state = SNMP_STATE_ERROR;
        return false;
    }
    data->offset++;

    data->message.pdu.pdu_type = pdu_tag;

    // 读取PDU长度
    size_t pdu_len = 0;
    if (read_ber_length(data->buffer, data->buffer_size, &data->offset, &pdu_len) < 0) {
        return false;
    }

    if (data->offset + pdu_len > data->buffer_size) return false;

    // 统计PDU类型
    switch (pdu_tag) {
        case SNMP_PDU_GET_REQUEST:      data->get_request_count++; break;
        case SNMP_PDU_GET_NEXT_REQUEST: data->get_next_count++; break;
        case SNMP_PDU_SET_REQUEST:      data->set_request_count++; break;
        case SNMP_PDU_GET_RESPONSE:     data->get_response_count++; break;
        case SNMP_PDU_TRAP:
        case SNMP_PDU_SNMPV2_TRAP:      data->trap_count++; break;
        default: break;
    }

    const char* pdu_name = "Unknown";
    switch (pdu_tag) {
        case SNMP_PDU_GET_REQUEST:      pdu_name = "GetRequest"; break;
        case SNMP_PDU_GET_NEXT_REQUEST: pdu_name = "GetNextRequest"; break;
        case SNMP_PDU_GET_RESPONSE:     pdu_name = "GetResponse"; break;
        case SNMP_PDU_SET_REQUEST:      pdu_name = "SetRequest"; break;
        case SNMP_PDU_TRAP:             pdu_name = "Trap"; break;
        case SNMP_PDU_GET_BULK_REQUEST: pdu_name = "GetBulkRequest"; break;
        case SNMP_PDU_INFORM_REQUEST:   pdu_name = "InformRequest"; break;
        case SNMP_PDU_SNMPV2_TRAP:      pdu_name = "SNMPv2-Trap"; break;
    }
    LANG_PRINT("SNMP: PDU type=%s (0x%02X)\n", "SNMP: PDU类型=%s (0x%02X)\n",
               pdu_name, pdu_tag);

    data->state = SNMP_STATE_PDU_FIELDS;
    return true;
}

// 处理PDU字段（request-id, error-status, error-index）
static bool handle_pdu_fields(SnmpDecoderData* data) {
    // 读取request-id
    int32_t request_id = 0;
    if (read_ber_integer(data->buffer, data->buffer_size, &data->offset, &request_id) < 0) {
        return false;
    }
    data->message.pdu.request_id = request_id;

    // 读取error-status
    int32_t error_status = 0;
    if (read_ber_integer(data->buffer, data->buffer_size, &data->offset, &error_status) < 0) {
        return false;
    }
    data->message.pdu.error_status = error_status;

    // 读取error-index
    int32_t error_index = 0;
    if (read_ber_integer(data->buffer, data->buffer_size, &data->offset, &error_index) < 0) {
        return false;
    }
    data->message.pdu.error_index = error_index;

    LANG_PRINT("SNMP: request-id=%d, error-status=%d, error-index=%d\n",
               "SNMP: 请求ID=%d, 错误状态=%d, 错误索引=%d\n",
               request_id, error_status, error_index);

    data->state = SNMP_STATE_VARBIND_LIST;
    return true;
}

// 处理变量绑定列表
static bool handle_varbind_list(SnmpDecoderData* data) {
    if (data->offset >= data->buffer_size) return false;

    // VarBindList是一个SEQUENCE
    if (data->buffer[data->offset] != SNMP_ASN1_SEQUENCE) {
        LANG_PRINT("SNMP: invalid varbind list tag 0x%02X\n",
                   "SNMP: 无效的变量绑定列表标签 0x%02X\n",
                   data->buffer[data->offset]);
        data->state = SNMP_STATE_ERROR;
        return false;
    }
    data->offset++;

    // 读取VarBindList长度
    size_t list_len = 0;
    if (read_ber_length(data->buffer, data->buffer_size, &data->offset, &list_len) < 0) {
        return false;
    }

    size_t list_end = data->offset + list_len;
    if (list_end > data->buffer_size) return false;

    // 解析每个VarBind
    data->varbinds_parsed = 0;
    while (data->offset < list_end) {
        // 每个VarBind是一个SEQUENCE
        if (data->buffer[data->offset] != SNMP_ASN1_SEQUENCE) {
            data->state = SNMP_STATE_ERROR;
            return false;
        }
        data->offset++;

        size_t vb_len = 0;
        if (read_ber_length(data->buffer, data->buffer_size, &data->offset, &vb_len) < 0) {
            data->state = SNMP_STATE_ERROR;
            return false;
        }

        size_t vb_end = data->offset + vb_len;
        if (vb_end > data->buffer_size) return false;

        // 分配VarBind节点
        SnmpVarbind* vb = (SnmpVarbind*)DEC_MALLOC_CAT(sizeof(SnmpVarbind), MEM_CATEGORY_SNMP_DECODER);
        if (!vb) {
            data->state = SNMP_STATE_ERROR;
            return false;
        }
        memset(vb, 0, sizeof(SnmpVarbind));

        // 解析OID
        if (data->offset >= data->buffer_size ||
            data->buffer[data->offset] != SNMP_ASN1_OID) {
            DEC_FREE_CAT(vb);
            data->state = SNMP_STATE_ERROR;
            return false;
        }
        data->offset++;

        size_t oid_len = 0;
        if (read_ber_length(data->buffer, data->buffer_size, &data->offset, &oid_len) < 0) {
            DEC_FREE_CAT(vb);
            data->state = SNMP_STATE_ERROR;
            return false;
        }

        if (data->offset + oid_len > data->buffer_size) {
            DEC_FREE_CAT(vb);
            return false;
        }

        // 将OID编码转换为字符串
        char oid_str[256];
        if (parse_oid(data->buffer + data->offset, oid_len, oid_str, sizeof(oid_str)) < 0) {
            DEC_FREE_CAT(vb);
            data->state = SNMP_STATE_ERROR;
            return false;
        }
        data->offset += oid_len;

        vb->oid = (char*)DEC_MALLOC_CAT(strlen(oid_str) + 1, MEM_CATEGORY_SNMP_DECODER);
        if (vb->oid) {
            strcpy(vb->oid, oid_str);
        }

        // 解析值（任意ASN.1类型）
        if (data->offset >= data->buffer_size) {
            if (vb->oid) DEC_FREE_CAT(vb->oid);
            DEC_FREE_CAT(vb);
            return false;
        }

        vb->value_type = data->buffer[data->offset];
        data->offset++;

        size_t val_len = 0;
        if (read_ber_length(data->buffer, data->buffer_size, &data->offset, &val_len) < 0) {
            if (vb->oid) DEC_FREE_CAT(vb->oid);
            DEC_FREE_CAT(vb);
            data->state = SNMP_STATE_ERROR;
            return false;
        }

        if (data->offset + val_len > data->buffer_size) {
            if (vb->oid) DEC_FREE_CAT(vb->oid);
            DEC_FREE_CAT(vb);
            return false;
        }

        vb->value_length = val_len;
        if (val_len > 0) {
            vb->value = (uint8_t*)DEC_MALLOC_CAT(val_len, MEM_CATEGORY_SNMP_DECODER);
            if (vb->value) {
                memcpy(vb->value, data->buffer + data->offset, val_len);
            }
        }
        data->offset += val_len;

        // 插入链表头部
        vb->next = data->message.pdu.varbinds;
        data->message.pdu.varbinds = vb;
        data->varbinds_parsed++;

        LANG_PRINT("SNMP: varbind OID=%s, type=0x%02X, len=%zu\n",
                   "SNMP: 变量绑定 OID=%s, 类型=0x%02X, 长度=%zu\n",
                   vb->oid ? vb->oid : "(null)", vb->value_type, vb->value_length);
    }

    LANG_PRINT("SNMP: parsed %u varbinds\n", "SNMP: 解析了 %u 个变量绑定\n",
               data->varbinds_parsed);

    data->state = SNMP_STATE_COMPLETE;
    return true;
}

// 处理完成状态
static bool handle_complete(SnmpDecoderData* data) {
    LANG_PRINT("SNMP message parsed successfully\n", "SNMP消息解析成功\n");
    return false;
}

// 处理错误状态
static bool handle_error(SnmpDecoderData* data) {
    data->error_count++;
    LANG_PRINT("SNMP parsing error\n", "SNMP解析错误\n");
    return false;
}
