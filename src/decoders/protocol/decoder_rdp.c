#include "decoders/protocol/decoder_rdp.h"
#include "decoder_internal.h"
#include "protocol_stream.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// 前向声明
static bool rdp_init(Decoder* decoder);
static void rdp_reset(Decoder* decoder);
static void rdp_destroy(Decoder* decoder);
static size_t rdp_decode(Decoder* decoder, const uint8_t* data, size_t len,
                         bool is_final, uint8_t* out, size_t out_size);
static const char* rdp_get_protocol(Decoder* decoder);

// 状态处理函数
static bool handle_tpkt_header(RdpDecoderData* data);
static bool handle_x224(RdpDecoderData* data);
static bool handle_mcs(RdpDecoderData* data);
static bool handle_rdp_pdu(RdpDecoderData* data);
static bool handle_skip_payload(RdpDecoderData* data);
static bool handle_complete(RdpDecoderData* data);
static bool handle_error(RdpDecoderData* data);

// 辅助函数
static uint16_t rdp_read_uint16_be(const uint8_t* data);
static uint16_t rdp_read_uint16_le(const uint8_t* data);
static uint32_t rdp_read_uint32_le(const uint8_t* data);
static const char* get_x224_type_string(uint8_t type);
static const char* get_mcs_type_string(uint8_t type);
static const char* get_rdp_pdu_type_string(uint16_t type);
static const char* get_phase_string(RdpConnectionPhase phase);
static const char* get_neg_protocol_string(uint32_t protocols);

// 状态机映射表
static const RdpStateMachineEntry g_state_machine[] = {
    {RDP_STATE_TPKT_HEADER,    handle_tpkt_header},
    {RDP_STATE_X224,           handle_x224},
    {RDP_STATE_MCS,            handle_mcs},
    {RDP_STATE_RDP_PDU,        handle_rdp_pdu},
    {RDP_STATE_SKIP_PAYLOAD,   handle_skip_payload},
    {RDP_STATE_COMPLETE,       handle_complete},
    {RDP_STATE_ERROR,          handle_error},
};

// ============================================================
// 辅助函数实现
// ============================================================

static uint16_t rdp_read_uint16_be(const uint8_t* data) {
    return (uint16_t)((data[0] << 8) | data[1]);
}

static uint16_t rdp_read_uint16_le(const uint8_t* data) {
    return (uint16_t)(data[0] | (data[1] << 8));
}

static uint32_t rdp_read_uint32_le(const uint8_t* data) {
    return (uint32_t)(data[0] | (data[1] << 8) |
                      (data[2] << 16) | (data[3] << 24));
}

static const char* get_x224_type_string(uint8_t type) {
    switch (type & 0xF0) {
        case 0xE0: return "ConnectionRequest";
        case 0xD0: return "ConnectionConfirm";
        case 0x80: return "DisconnectRequest";
        case 0xF0: return "Data";
        case 0x70: return "Error";
        default:   return "Unknown";
    }
}

static const char* get_mcs_type_string(uint8_t type) {
    switch (type) {
        case MCS_TYPE_ERECT_DOMAIN:     return "ErectDomain";
        case MCS_TYPE_ATTACH_USER_REQ:  return "AttachUserReq";
        case MCS_TYPE_ATTACH_USER_CNF:  return "AttachUserCnf";
        case MCS_TYPE_CHANNEL_JOIN_REQ: return "ChannelJoinReq";
        case MCS_TYPE_CHANNEL_JOIN_CNF: return "ChannelJoinCnf";
        case MCS_TYPE_SEND_DATA_REQ:    return "SendDataReq";
        case MCS_TYPE_SEND_DATA_IND:    return "SendDataInd";
        default:                        return "Unknown";
    }
}

static const char* get_rdp_pdu_type_string(uint16_t type) {
    switch (type & 0x000F) {
        case 0x01: return "DemandActivePDU";
        case 0x03: return "ConfirmActivePDU";
        case 0x06: return "DeactivateAllPDU";
        case 0x07: return "DataPDU";
        case 0x0A: return "ServerRedirection";
        default:   return "Unknown";
    }
}

static const char* get_phase_string(RdpConnectionPhase phase) {
    switch (phase) {
        case RDP_PHASE_CONNECTION_INITIATION: return "ConnectionInit";
        case RDP_PHASE_BASIC_SETTINGS:        return "BasicSettings";
        case RDP_PHASE_CHANNEL_CONNECTION:    return "ChannelConnect";
        case RDP_PHASE_SECURITY_EXCHANGE:     return "SecurityExchange";
        case RDP_PHASE_CAPABILITY_EXCHANGE:   return "CapabilityExchange";
        case RDP_PHASE_DATA_EXCHANGE:         return "DataExchange";
        default:                              return "Unknown";
    }
}

static const char* get_neg_protocol_string(uint32_t protocols) {
    if (protocols & RDP_PROTOCOL_HYBRID_EX) return "CredSSP+Early";
    if (protocols & RDP_PROTOCOL_RDSTLS)    return "RDSTLS";
    if (protocols & RDP_PROTOCOL_HYBRID)    return "CredSSP";
    if (protocols & RDP_PROTOCOL_SSL)       return "TLS";
    return "RDP";
}

// ============================================================
// 核心解码器函数
// ============================================================

Decoder* rdp_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_RDP_DECODER);
    if (!decoder) return NULL;

    RdpDecoderData* data = (RdpDecoderData*)DEC_MALLOC_CAT(sizeof(RdpDecoderData), MEM_CATEGORY_RDP_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(decoder, 0, sizeof(Decoder));
    memset(data, 0, sizeof(RdpDecoderData));
    strncpy(data->protocol, "rdp", sizeof(data->protocol) - 1);

    decoder->private_data = data;
    decoder->init = rdp_init;
    decoder->reset = rdp_reset;
    decoder->decode = rdp_decode;
    decoder->get_protocol = rdp_get_protocol;
    decoder->destroy = rdp_destroy;

    decoder->mem_category = MEM_CATEGORY_RDP_DECODER;
    return decoder;
}

static bool rdp_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;

    RdpDecoderData* data = (RdpDecoderData*)decoder->private_data;
    data->buffer_capacity = 16384;
    data->buffer = (uint8_t*)DEC_MALLOC(decoder, data->buffer_capacity);
    if (!data->buffer) return false;

    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = RDP_STATE_TPKT_HEADER;
    data->offset = 0;
    data->phase = RDP_PHASE_UNKNOWN;

    memset(&data->current_tpkt, 0, sizeof(RdpTpktHeader));
    memset(&data->x224_info, 0, sizeof(RdpX224Info));
    memset(&data->mcs_info, 0, sizeof(RdpMcsInfo));
    memset(&data->pdu_info, 0, sizeof(RdpPduInfo));

    data->tpkt_count = 0;
    data->x224_count = 0;
    data->mcs_count = 0;
    data->pdu_count = 0;
    data->error_count = 0;
    data->txn_seq = 0;
    data->mcs_user_id = 0;
    data->io_channel_id = 0x03EB; // 默认I/O通道 1003

    LANG_PRINT("RDP decoder initialized\n", "RDP解码器已初始化\n");
    return true;
}

static void rdp_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;

    RdpDecoderData* data = (RdpDecoderData*)decoder->private_data;

    data->buffer_size = 0;
    data->state = RDP_STATE_TPKT_HEADER;
    data->offset = 0;

    memset(&data->current_tpkt, 0, sizeof(RdpTpktHeader));
    memset(&data->x224_info, 0, sizeof(RdpX224Info));
    memset(&data->mcs_info, 0, sizeof(RdpMcsInfo));
    memset(&data->pdu_info, 0, sizeof(RdpPduInfo));

    LANG_PRINT("RDP decoder reset\n", "RDP解码器已重置\n");
}

static void rdp_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        RdpDecoderData* data = (RdpDecoderData*)decoder->private_data;
        if (data->buffer)
            DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}

static const char* rdp_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "unknown";
    RdpDecoderData* data = (RdpDecoderData*)decoder->private_data;
    return data->protocol;
}

static size_t rdp_decode(Decoder* decoder, const uint8_t* input, size_t len,
                         bool is_final, uint8_t* out, size_t out_size) {
    if (!decoder || !decoder->private_data || !input) return 0;

    RdpDecoderData* data = (RdpDecoderData*)decoder->private_data;

    // 追加数据到缓冲区
    if (data->buffer_size + len > data->buffer_capacity) {
        size_t new_capacity = data->buffer_capacity * 2;
        while (new_capacity < data->buffer_size + len) {
            new_capacity *= 2;
        }
        uint8_t* new_buffer = (uint8_t*)DEC_REALLOC(decoder, data->buffer, new_capacity);
        if (!new_buffer) {
            data->state = RDP_STATE_ERROR;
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
           data->state != RDP_STATE_COMPLETE &&
           data->state != RDP_STATE_ERROR) {
        RdpStateHandler handler = NULL;
        for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
            if (g_state_machine[i].state == data->state) {
                handler = g_state_machine[i].handler;
                break;
            }
        }

        if (handler) {
            continue_processing = handler(data);
        } else {
            data->state = RDP_STATE_ERROR;
            break;
        }
    }

    if (data->state == RDP_STATE_COMPLETE && is_final) {
        rdp_reset(decoder);
    }

    return 0;
}

// ============================================================
// 状态处理函数实现
// ============================================================

// 处理TPKT头部 (4字节: version + reserved + length_be16)
static bool handle_tpkt_header(RdpDecoderData* data) {
    if (data->buffer_size - data->offset < TPKT_HEADER_LEN) {
        return false; // 需要更多数据
    }

    const uint8_t* buf = data->buffer + data->offset;

    data->current_tpkt.version = buf[0];
    data->current_tpkt.length = rdp_read_uint16_be(buf + 2);
    data->tpkt_payload_start = data->offset + TPKT_HEADER_LEN;

    // 验证TPKT
    if (data->current_tpkt.version != TPKT_VERSION) {
        // 可能不是TPKT封装 (如Fast-Path)，尝试作为Fast-Path处理
        // Fast-Path: 第一字节的bit 0-1 = action (0=fastpath)
        if ((buf[0] & 0x03) == 0x00) {
            // Fast-Path Output
            uint16_t fp_length;
            if (buf[1] & 0x80) {
                // 2字节长度
                if (data->buffer_size - data->offset < 3) return false;
                fp_length = ((buf[1] & 0x7F) << 8) | buf[2];
            } else {
                fp_length = buf[1];
            }
            LANG_PRINT("RDP FastPath: length=%u\n",
                       "RDP快速路径: 长度=%u\n", fp_length);
            data->tpkt_count++;
            // 跳过整个Fast-Path包
            if (data->buffer_size - data->offset < fp_length) {
                return false;
            }
            data->offset += fp_length;
            data->state = RDP_STATE_TPKT_HEADER;
            return true;
        }
        data->state = RDP_STATE_ERROR;
        return false;
    }

    if (data->current_tpkt.length < TPKT_HEADER_LEN ||
        data->current_tpkt.length > 65535) {
        data->state = RDP_STATE_ERROR;
        return false;
    }

    data->offset += TPKT_HEADER_LEN;
    data->tpkt_count++;

    // 检查是否有足够的TPKT载荷
    size_t payload_len = data->current_tpkt.length - TPKT_HEADER_LEN;
    if (data->buffer_size - data->offset < payload_len) {
        // 回退，等待完整TPKT
        data->offset -= TPKT_HEADER_LEN;
        data->tpkt_count--;
        return false;
    }

    // 下一步解析X.224
    data->state = RDP_STATE_X224;
    return true;
}

// 处理X.224 PDU
static bool handle_x224(RdpDecoderData* data) {
    if (data->buffer_size - data->offset < 2) {
        return false;
    }

    const uint8_t* buf = data->buffer + data->offset;
    uint8_t x224_len = buf[0];  // X.224头部长度 (不含自身)
    uint8_t pdu_type = buf[1];  // PDU类型

    if (data->buffer_size - data->offset < (size_t)(x224_len + 1)) {
        return false;
    }

    memset(&data->x224_info, 0, sizeof(RdpX224Info));
    data->x224_info.pdu_type = pdu_type;
    data->x224_count++;

    size_t x224_end = data->offset + x224_len + 1;

    if ((pdu_type & 0xF0) == 0xE0) {
        // Connection Request (CR)
        data->phase = RDP_PHASE_CONNECTION_INITIATION;
        if (x224_len >= 6) {
            data->x224_info.dst_ref = rdp_read_uint16_be(buf + 2);
            data->x224_info.src_ref = rdp_read_uint16_be(buf + 4);
            data->x224_info.class_option = buf[6];
        }

        // 解析cookie和RDP Negotiation Request
        size_t cookie_start = data->offset + 7;
        size_t tpkt_end = data->tpkt_payload_start +
                          (data->current_tpkt.length - TPKT_HEADER_LEN);

        // 查找cookie ("Cookie: mstshash=...")
        if (cookie_start + 10 < tpkt_end &&
            cookie_start + 10 < data->buffer_size) {
            const uint8_t* cookie_buf = data->buffer + cookie_start;
            if (memcmp(cookie_buf, "Cookie:", 7) == 0 ||
                memcmp(cookie_buf, "cookie:", 7) == 0) {
                size_t clen = 0;
                while (cookie_start + clen < tpkt_end &&
                       cookie_start + clen < data->buffer_size &&
                       cookie_buf[clen] != '\r' && clen < 255) {
                    data->x224_info.cookie[clen] = cookie_buf[clen];
                    clen++;
                }
                data->x224_info.cookie[clen] = '\0';
            }
        }

        // 查找RDP Negotiation Request (在TPKT末尾)
        // 格式: type(1) + flags(1) + length(2) + requestedProtocols(4) = 8字节
        if (tpkt_end >= 8 && tpkt_end <= data->buffer_size) {
            const uint8_t* neg_buf = data->buffer + tpkt_end - 8;
            if (neg_buf[0] == RDP_NEG_REQ && rdp_read_uint16_le(neg_buf + 2) == 8) {
                data->x224_info.has_neg = true;
                data->x224_info.neg_type = RDP_NEG_REQ;
                data->x224_info.neg_protocols = rdp_read_uint32_le(neg_buf + 4);
            }
        }

        LANG_PRINT("RDP X.224 ConnectionRequest: src_ref=0x%04X",
                   "RDP X.224 连接请求: 源引用=0x%04X",
                   data->x224_info.src_ref);
        if (data->x224_info.cookie[0]) {
            LANG_PRINT(" cookie=%s", " cookie=%s", data->x224_info.cookie);
        }
        if (data->x224_info.has_neg) {
            LANG_PRINT(" protocols=%s(0x%X)",
                       " 协议=%s(0x%X)",
                       get_neg_protocol_string(data->x224_info.neg_protocols),
                       data->x224_info.neg_protocols);
        }
        LANG_PRINT("\n", "\n");

        data->txn_seq++;

    } else if ((pdu_type & 0xF0) == 0xD0) {
        // Connection Confirm (CC)
        data->phase = RDP_PHASE_CONNECTION_INITIATION;
        if (x224_len >= 6) {
            data->x224_info.dst_ref = rdp_read_uint16_be(buf + 2);
            data->x224_info.src_ref = rdp_read_uint16_be(buf + 4);
            data->x224_info.class_option = buf[6];
        }

        // 查找RDP Negotiation Response (8字节)
        size_t tpkt_end = data->tpkt_payload_start +
                          (data->current_tpkt.length - TPKT_HEADER_LEN);
        if (tpkt_end >= 8 && tpkt_end <= data->buffer_size) {
            const uint8_t* neg_buf = data->buffer + tpkt_end - 8;
            if (neg_buf[0] == RDP_NEG_RSP && rdp_read_uint16_le(neg_buf + 2) == 8) {
                data->x224_info.has_neg = true;
                data->x224_info.neg_type = RDP_NEG_RSP;
                data->x224_info.neg_protocols = rdp_read_uint32_le(neg_buf + 4);
            }
        }

        LANG_PRINT("RDP X.224 ConnectionConfirm: dst_ref=0x%04X",
                   "RDP X.224 连接确认: 目标引用=0x%04X",
                   data->x224_info.dst_ref);
        if (data->x224_info.has_neg) {
            LANG_PRINT(" selected=%s(0x%X)",
                       " 选择=%s(0x%X)",
                       get_neg_protocol_string(data->x224_info.neg_protocols),
                       data->x224_info.neg_protocols);
        }
        LANG_PRINT("\n", "\n");

        data->txn_seq++;

    } else if ((pdu_type & 0xF0) == 0xF0) {
        // Data Transfer (DT)
        // X.224 DT头部: length(1) + type(1) + EOT(1) = 3字节
        data->offset = data->offset + x224_len + 1;
        // 剩余数据是MCS PDU
        data->state = RDP_STATE_MCS;
        return true;

    } else if ((pdu_type & 0xF0) == 0x80) {
        // Disconnect Request
        LANG_PRINT("RDP X.224 DisconnectRequest\n",
                   "RDP X.224 断开请求\n");
        data->txn_seq++;
    }

    // 跳到TPKT末尾，准备下一个TPKT
    data->offset = data->tpkt_payload_start +
                   (data->current_tpkt.length - TPKT_HEADER_LEN);
    data->state = RDP_STATE_TPKT_HEADER;
    return true;
}

// 处理MCS PDU
static bool handle_mcs(RdpDecoderData* data) {
    if (data->buffer_size - data->offset < 1) {
        return false;
    }

    const uint8_t* buf = data->buffer + data->offset;
    uint8_t mcs_type = buf[0];
    size_t tpkt_end = data->tpkt_payload_start +
                      (data->current_tpkt.length - TPKT_HEADER_LEN);

    memset(&data->mcs_info, 0, sizeof(RdpMcsInfo));
    data->mcs_info.pdu_type = mcs_type;
    data->mcs_count++;

    // BER编码的Connect-Initial (0x7F 0x65) / Connect-Response (0x7F 0x66)
    if (mcs_type == 0x7F && data->buffer_size - data->offset >= 2) {
        uint8_t ber_tag = buf[1];
        if (ber_tag == 0x65) {
            data->phase = RDP_PHASE_BASIC_SETTINGS;
            LANG_PRINT("RDP MCS ConnectInitial (phase=%s)\n",
                       "RDP MCS 连接初始化 (阶段=%s)\n",
                       get_phase_string(data->phase));
            data->txn_seq++;
        } else if (ber_tag == 0x66) {
            data->phase = RDP_PHASE_BASIC_SETTINGS;
            LANG_PRINT("RDP MCS ConnectResponse (phase=%s)\n",
                       "RDP MCS 连接响应 (阶段=%s)\n",
                       get_phase_string(data->phase));
            data->txn_seq++;
        }
        // 跳过整个TPKT载荷
        data->offset = tpkt_end;
        data->state = RDP_STATE_TPKT_HEADER;
        return true;
    }

    // PER编码的MCS PDU
    // 取高6位作为类型标识
    uint8_t per_type = mcs_type >> 2;

    switch (mcs_type & 0xFC) {
        case 0x04: // Erect-Domain-Request
            data->phase = RDP_PHASE_CHANNEL_CONNECTION;
            LANG_PRINT("RDP MCS ErectDomainRequest\n",
                       "RDP MCS 建立域请求\n");
            data->offset = tpkt_end;
            data->state = RDP_STATE_TPKT_HEADER;
            return true;

        case 0x28: // Attach-User-Request
            data->phase = RDP_PHASE_CHANNEL_CONNECTION;
            LANG_PRINT("RDP MCS AttachUserRequest\n",
                       "RDP MCS 附加用户请求\n");
            data->offset = tpkt_end;
            data->state = RDP_STATE_TPKT_HEADER;
            return true;

        case 0x2C: // Attach-User-Confirm
            data->phase = RDP_PHASE_CHANNEL_CONNECTION;
            if (data->buffer_size - data->offset >= 4) {
                // result(1 byte) + initiator(2 bytes, PER)
                uint8_t result = (buf[1] >> 4) & 0x0F;
                // 用户ID在第2-3字节 (PER编码)
                data->mcs_info.user_id = rdp_read_uint16_be(buf + 2);
                data->mcs_user_id = data->mcs_info.user_id;
                LANG_PRINT("RDP MCS AttachUserConfirm: result=%u, user_id=%u\n",
                           "RDP MCS 附加用户确认: 结果=%u, 用户ID=%u\n",
                           result, data->mcs_info.user_id);
            }
            data->txn_seq++;
            data->offset = tpkt_end;
            data->state = RDP_STATE_TPKT_HEADER;
            return true;

        case 0x38: // Channel-Join-Request
            data->phase = RDP_PHASE_CHANNEL_CONNECTION;
            if (data->buffer_size - data->offset >= 5) {
                data->mcs_info.initiator = rdp_read_uint16_be(buf + 1);
                data->mcs_info.channel_id = rdp_read_uint16_be(buf + 3);
                LANG_PRINT("RDP MCS ChannelJoinRequest: user=%u, channel=%u\n",
                           "RDP MCS 通道加入请求: 用户=%u, 通道=%u\n",
                           data->mcs_info.initiator, data->mcs_info.channel_id);
            }
            data->offset = tpkt_end;
            data->state = RDP_STATE_TPKT_HEADER;
            return true;

        case 0x3C: // Channel-Join-Confirm
            data->phase = RDP_PHASE_CHANNEL_CONNECTION;
            if (data->buffer_size - data->offset >= 8) {
                data->mcs_info.channel_id = rdp_read_uint16_be(buf + 4);
                LANG_PRINT("RDP MCS ChannelJoinConfirm: channel=%u\n",
                           "RDP MCS 通道加入确认: 通道=%u\n",
                           data->mcs_info.channel_id);
            }
            data->txn_seq++;
            data->offset = tpkt_end;
            data->state = RDP_STATE_TPKT_HEADER;
            return true;

        case 0x64: // Send-Data-Request
        case 0x68: // Send-Data-Indication
        {
            // PER: initiator(2) + channelId(2) + dataPriority+segmentation(1) + userData length
            if (data->buffer_size - data->offset < 7) {
                data->offset = tpkt_end;
                data->state = RDP_STATE_TPKT_HEADER;
                return true;
            }
            data->mcs_info.initiator = rdp_read_uint16_be(buf + 1);
            data->mcs_info.channel_id = rdp_read_uint16_be(buf + 3);

            // userData长度 (PER编码)
            size_t hdr_len = 6;
            uint8_t len_byte = buf[5];
            if (len_byte & 0x80) {
                // 2字节长度
                hdr_len = 7;
            }

            if (data->offset + hdr_len < tpkt_end) {
                data->offset += hdr_len;
                // 如果是I/O通道，解析RDP PDU
                if (data->mcs_info.channel_id == data->io_channel_id) {
                    data->state = RDP_STATE_RDP_PDU;
                    return true;
                }
            }

            // 非I/O通道，跳过
            data->offset = tpkt_end;
            data->state = RDP_STATE_TPKT_HEADER;
            return true;
        }

        default:
            // 未知MCS类型，跳过
            LANG_PRINT("RDP MCS Unknown: type=0x%02X\n",
                       "RDP MCS 未知: 类型=0x%02X\n", mcs_type);
            data->offset = tpkt_end;
            data->state = RDP_STATE_TPKT_HEADER;
            return true;
    }
}

// 处理RDP PDU (在MCS Send-Data的userData中)
static bool handle_rdp_pdu(RdpDecoderData* data) {
    size_t tpkt_end = data->tpkt_payload_start +
                      (data->current_tpkt.length - TPKT_HEADER_LEN);

    // RDP Share Control Header: totalLength(2) + pduType(2) + pduSource(2)
    if (data->buffer_size - data->offset < 6) {
        data->offset = tpkt_end;
        data->state = RDP_STATE_TPKT_HEADER;
        return true;
    }

    const uint8_t* buf = data->buffer + data->offset;
    uint16_t total_length = rdp_read_uint16_le(buf);
    uint16_t pdu_type = rdp_read_uint16_le(buf + 2);
    uint16_t pdu_source = rdp_read_uint16_le(buf + 4);

    memset(&data->pdu_info, 0, sizeof(RdpPduInfo));
    data->pdu_info.pdu_type = pdu_type;
    data->pdu_info.pdu_source = pdu_source;
    data->pdu_count++;

    uint16_t pdu_type_masked = pdu_type & 0x000F;

    switch (pdu_type_masked) {
        case 0x01: // Demand Active PDU
            data->phase = RDP_PHASE_CAPABILITY_EXCHANGE;
            LANG_PRINT("RDP DemandActivePDU: source=%u, length=%u (phase=%s)\n",
                       "RDP 请求激活PDU: 来源=%u, 长度=%u (阶段=%s)\n",
                       pdu_source, total_length,
                       get_phase_string(data->phase));
            data->txn_seq++;
            break;

        case 0x03: // Confirm Active PDU
            data->phase = RDP_PHASE_CAPABILITY_EXCHANGE;
            LANG_PRINT("RDP ConfirmActivePDU: source=%u, length=%u (phase=%s)\n",
                       "RDP 确认激活PDU: 来源=%u, 长度=%u (阶段=%s)\n",
                       pdu_source, total_length,
                       get_phase_string(data->phase));
            data->txn_seq++;
            break;

        case 0x06: // Deactivate All PDU
            LANG_PRINT("RDP DeactivateAllPDU: source=%u\n",
                       "RDP 全部停用PDU: 来源=%u\n", pdu_source);
            data->txn_seq++;
            break;

        case 0x07: // Data PDU
        {
            data->phase = RDP_PHASE_DATA_EXCHANGE;
            // Share Data Header: shareId(4) + pad(1) + streamId(1) +
            //   uncompressedLength(2) + pduType2(1) + ...
            if (data->buffer_size - data->offset >= 18) {
                data->pdu_info.data_pdu_type = buf[15];
                LANG_PRINT("RDP DataPDU: type2=0x%02X, source=%u, length=%u\n",
                           "RDP 数据PDU: 子类型=0x%02X, 来源=%u, 长度=%u\n",
                           data->pdu_info.data_pdu_type, pdu_source, total_length);
            } else {
                LANG_PRINT("RDP DataPDU: source=%u, length=%u\n",
                           "RDP 数据PDU: 来源=%u, 长度=%u\n",
                           pdu_source, total_length);
            }
            break;
        }

        default:
            LANG_PRINT("RDP PDU: type=0x%04X, source=%u, length=%u\n",
                       "RDP PDU: 类型=0x%04X, 来源=%u, 长度=%u\n",
                       pdu_type, pdu_source, total_length);
            break;
    }

    // 跳到TPKT末尾
    data->offset = tpkt_end;
    data->state = RDP_STATE_TPKT_HEADER;
    return true;
}

// 跳过当前TPKT剩余载荷
static bool handle_skip_payload(RdpDecoderData* data) {
    size_t tpkt_end = data->tpkt_payload_start +
                      (data->current_tpkt.length - TPKT_HEADER_LEN);

    if (data->buffer_size < tpkt_end) {
        return false; // 需要更多数据
    }

    data->offset = tpkt_end;
    data->state = RDP_STATE_TPKT_HEADER;
    return true;
}

// 处理完成状态
static bool handle_complete(RdpDecoderData* data) {
    LANG_PRINT("RDP parsing complete\n", "RDP解析完成\n");
    return false;
}

// 处理错误状态
static bool handle_error(RdpDecoderData* data) {
    data->error_count++;
    LANG_PRINT("RDP parsing error\n", "RDP解析错误\n");
    return false;
}

// ============================================================
// 事务ID支持
// ============================================================

bool rdp_get_transaction_id(Decoder* decoder, uint32_t* txn_id) {
    if (!decoder || !decoder->private_data || !txn_id) return false;

    RdpDecoderData* data = (RdpDecoderData*)decoder->private_data;

    if (data->txn_seq == 0) return false;

    *txn_id = data->txn_seq;
    return true;
}

void rdp_stream_setup(ProtocolStream* stream,
                      OnTransactionCompleteFunc on_complete,
                      void* user_data) {
    if (!stream) return;
    protocol_stream_set_txn_callback(stream, rdp_get_transaction_id,
                                     on_complete, user_data);
}
