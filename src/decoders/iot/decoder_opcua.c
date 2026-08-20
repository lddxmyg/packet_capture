#include "decoders/iot/decoder_opcua.h"
#include "language_mode.h"
#include "memory_stats_helper.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static bool opcua_init(Decoder* decoder);
static void opcua_reset(Decoder* decoder);
static size_t opcua_decode(Decoder* decoder, const uint8_t* data, size_t length,
                            bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* opcua_get_protocol(Decoder* decoder);
static void opcua_destroy(Decoder* decoder);

static bool handle_opcua_msg_header(OpcuaDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_opcua_msg_body(OpcuaDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_opcua_complete(OpcuaDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_opcua_error(OpcuaDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

static void opcua_expand_buffer(OpcuaDecoderData* data, size_t needed_size, int mem_category);
static OpcuaStateHandler opcua_get_state_handler(OpcuaState state);
static void opcua_parse_body(OpcuaDecoderData* data);

static uint32_t opcua_read_u32_le(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static const OpcuaStateMachineEntry g_opcua_state_machine[] = {
    {OPCUA_STATE_MSG_HEADER, handle_opcua_msg_header},
    {OPCUA_STATE_MSG_BODY,   handle_opcua_msg_body},
    {OPCUA_STATE_COMPLETE,   handle_opcua_complete},
    {OPCUA_STATE_ERROR,      handle_opcua_error},
};

static void opcua_expand_buffer(OpcuaDecoderData* data, size_t needed_size, int mem_category) {
    if (data->buffer_capacity >= needed_size) return;
    size_t new_cap = data->buffer_capacity * 2;
    if (new_cap < needed_size) new_cap = needed_size + 256;
    uint8_t* nb = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_cap, mem_category);
    if (nb) { data->buffer = nb; data->buffer_capacity = new_cap; }
}

static OpcuaStateHandler opcua_get_state_handler(OpcuaState state) {
    for (size_t i = 0; i < sizeof(g_opcua_state_machine) / sizeof(g_opcua_state_machine[0]); i++) {
        if (g_opcua_state_machine[i].state == state)
            return g_opcua_state_machine[i].handler;
    }
    return handle_opcua_error;
}

static bool handle_opcua_msg_header(OpcuaDecoderData* data,
                                     const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (buffer_size - *offset < OPCUA_HEADER_SIZE) return false;

    const uint8_t* p = buffer + *offset;
    data->msg_type[0] = (char)p[0];
    data->msg_type[1] = (char)p[1];
    data->msg_type[2] = (char)p[2];
    data->msg_type[3] = '\0';
    data->chunk_type = p[3];
    data->msg_size = opcua_read_u32_le(p + 4);
    *offset += OPCUA_HEADER_SIZE;

    const char* chunk_name = "Unknown";
    switch (data->chunk_type) {
    case 'F': chunk_name = "Final"; break;
    case 'C': chunk_name = "Continuation"; break;
    case 'A': chunk_name = "Abort"; break;
    }

    LANG_PRINT("  [OPC UA] Message: %s, Chunk: %s, Size: %u\n",
               "[OPC UA] 消息: %s, 块: %s, 大小: %u\n",
               data->msg_type, chunk_name, data->msg_size);

    bool valid_type = (strcmp(data->msg_type, "HEL") == 0 || strcmp(data->msg_type, "ACK") == 0 ||
                       strcmp(data->msg_type, "ERR") == 0 || strcmp(data->msg_type, "MSG") == 0 ||
                       strcmp(data->msg_type, "OPN") == 0 || strcmp(data->msg_type, "CLO") == 0);

    if (!valid_type) {
        LANG_PRINT_SIMPLE("  [OPC UA] [ANOMALY] Unknown message type\n",
                          "[OPC UA] [异常] 未知消息类型\n");
        data->state = OPCUA_STATE_ERROR;
        return true;
    }

    data->body_length = (data->msg_size > OPCUA_HEADER_SIZE) ? data->msg_size - OPCUA_HEADER_SIZE : 0;
    data->body_received = 0;

    if (data->body_length == 0) {
        data->frame_count++;
        data->state = OPCUA_STATE_COMPLETE;
    } else {
        /* Ensure body buffer capacity */
        if (data->body_capacity < data->body_length) {
            size_t new_cap = data->body_length + 256;
            uint8_t* nb = (uint8_t*)DEC_REALLOC_CAT(data->body_buffer, new_cap, data->mem_category);
            if (nb) { data->body_buffer = nb; data->body_capacity = new_cap; }
        }
        data->state = OPCUA_STATE_MSG_BODY;
    }
    return true;
}

static bool handle_opcua_msg_body(OpcuaDecoderData* data,
                                   const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    while (data->body_received < data->body_length && *offset < buffer_size) {
        if (data->body_received < data->body_capacity)
            data->body_buffer[data->body_received] = buffer[*offset];
        data->body_received++;
        (*offset)++;
    }
    if (data->body_received < data->body_length) return false;

    opcua_parse_body(data);
    data->frame_count++;
    data->state = OPCUA_STATE_COMPLETE;
    return true;
}

static void opcua_parse_body(OpcuaDecoderData* data) {
    const uint8_t* b = data->body_buffer;
    size_t blen = data->body_received;

    if (strcmp(data->msg_type, "HEL") == 0 || strcmp(data->msg_type, "ACK") == 0) {
        if (blen >= 20) {
            data->protocol_version = opcua_read_u32_le(b);
            data->recv_buffer_size = opcua_read_u32_le(b + 4);
            data->send_buffer_size = opcua_read_u32_le(b + 8);
            data->max_message_size = opcua_read_u32_le(b + 12);
            data->max_chunk_count = opcua_read_u32_le(b + 16);

            LANG_PRINT("  [OPC UA] Version: %u, RecvBuf: %u, SendBuf: %u\n",
                       "[OPC UA] 版本: %u, 接收缓冲: %u, 发送缓冲: %u\n",
                       data->protocol_version, data->recv_buffer_size, data->send_buffer_size);
        }
        if (strcmp(data->msg_type, "HEL") == 0 && blen >= 24) {
            uint32_t url_len = opcua_read_u32_le(b + 20);
            if (url_len != 0xFFFFFFFF && url_len > 0 && 24 + url_len <= blen) {
                size_t copy = url_len < sizeof(data->endpoint_url) - 1 ? url_len : sizeof(data->endpoint_url) - 1;
                memcpy(data->endpoint_url, b + 24, copy);
                data->endpoint_url[copy] = '\0';
                LANG_PRINT("  [OPC UA] Endpoint: %s\n",
                           "[OPC UA] 端点: %s\n", data->endpoint_url);
            }
        }
        data->hello_count++;
    } else if (strcmp(data->msg_type, "ERR") == 0) {
        if (blen >= 4) {
            data->error_code = opcua_read_u32_le(b);
            LANG_PRINT("  [OPC UA] Error Code: 0x%08X\n",
                       "[OPC UA] 错误码: 0x%08X\n", data->error_code);
        }
        if (blen >= 8) {
            uint32_t reason_len = opcua_read_u32_le(b + 4);
            if (reason_len != 0xFFFFFFFF && reason_len > 0 && 8 + reason_len <= blen) {
                size_t copy = reason_len < sizeof(data->error_reason) - 1 ? reason_len : sizeof(data->error_reason) - 1;
                memcpy(data->error_reason, b + 8, copy);
                data->error_reason[copy] = '\0';
            }
        }
        LANG_PRINT_SIMPLE("  [OPC UA] [ANOMALY] OPC UA error message\n",
                          "[OPC UA] [异常] OPC UA错误消息\n");
        data->error_msg_count++;
    } else if (strcmp(data->msg_type, "OPN") == 0 || strcmp(data->msg_type, "CLO") == 0) {
        if (blen >= 4) {
            data->secure_channel_id = opcua_read_u32_le(b);
            LANG_PRINT("  [OPC UA] Secure Channel ID: %u\n",
                       "[OPC UA] 安全通道ID: %u\n", data->secure_channel_id);
        }
        data->msg_count++;
    } else if (strcmp(data->msg_type, "MSG") == 0) {
        if (blen >= 16) {
            data->secure_channel_id = opcua_read_u32_le(b);
            data->token_id = opcua_read_u32_le(b + 4);
            data->sequence_number = opcua_read_u32_le(b + 8);
            data->request_id = opcua_read_u32_le(b + 12);
            LANG_PRINT("  [OPC UA] MSG: Channel=%u, Token=%u, Seq=%u, ReqID=%u\n",
                       "[OPC UA] MSG: 通道=%u, 令牌=%u, 序号=%u, 请求ID=%u\n",
                       data->secure_channel_id, data->token_id,
                       data->sequence_number, data->request_id);
        }
        data->msg_count++;
    }
}

static bool handle_opcua_complete(OpcuaDecoderData* data,
                                   const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT("  [OPC UA] Frame #%u complete\n",
               "[OPC UA] 帧 #%u 完成\n", data->frame_count);

    if (*offset < buffer_size) {
        data->state = OPCUA_STATE_MSG_HEADER;
        data->data_received = 0;
        data->body_received = 0;
        return true;
    }
    return true;
}

static bool handle_opcua_error(OpcuaDecoderData* data,
                                const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    (void)buffer; (void)buffer_size; (void)offset;
    LANG_PRINT_SIMPLE("  [OPC UA] Error state\n", "[OPC UA] 错误状态\n");
    data->error_count++;
    return false;
}

Decoder* opcua_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_OPCUA_DECODER);
    if (!decoder) { return NULL; }

    OpcuaDecoderData* d = (OpcuaDecoderData*)DEC_MALLOC_CAT(sizeof(OpcuaDecoderData), MEM_CATEGORY_OPCUA_DECODER);
    if (!d) { DEC_FREE_CAT(decoder); return NULL; }

    memset(d, 0, sizeof(OpcuaDecoderData));
    strncpy(d->protocol, "opcua", sizeof(d->protocol) - 1);
    d->state = OPCUA_STATE_MSG_HEADER;
    d->mem_category = MEM_CATEGORY_OPCUA_DECODER;

    decoder->private_data = d;
    decoder->init = opcua_init;
    decoder->reset = opcua_reset;
    decoder->decode = opcua_decode;
    decoder->get_protocol = opcua_get_protocol;
    decoder->destroy = opcua_destroy;
    decoder->get_metadata = NULL;
    decoder->free_metadata = NULL;
    decoder->mem_category = MEM_CATEGORY_OPCUA_DECODER;
    return decoder;
}

static bool opcua_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    OpcuaDecoderData* d = (OpcuaDecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = OPCUA_STATE_MSG_HEADER;
    d->data_received = 0;
    d->body_received = 0;
    d->frame_count = 0;
    d->error_count = 0;
    d->hello_count = 0;
    d->msg_count = 0;
    d->error_msg_count = 0;
    return true;
}

static void opcua_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    OpcuaDecoderData* d = (OpcuaDecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = OPCUA_STATE_MSG_HEADER;
    d->data_received = 0;
    d->body_received = 0;
    d->frame_count = 0;
    d->error_count = 0;
    d->hello_count = 0;
    d->msg_count = 0;
    d->error_msg_count = 0;
}

static size_t opcua_decode(Decoder* decoder, const uint8_t* data, size_t length,
                            bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    (void)is_final; (void)output_buffer; (void)output_capacity;
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;
    OpcuaDecoderData* d = (OpcuaDecoderData*)decoder->private_data;

    d->total_bytes += length;
    opcua_expand_buffer(d, d->buffer_size + length, decoder->mem_category);
    if (d->buffer_capacity < d->buffer_size + length) return 0;

    memcpy(d->buffer + d->buffer_size, data, length);
    d->buffer_size += length;

    size_t offset = 0;
    while (offset < d->buffer_size) {
        OpcuaStateHandler handler = opcua_get_state_handler(d->state);
        if (!handler) { d->state = OPCUA_STATE_ERROR; return 0; }

        bool success = handler(d, d->buffer, d->buffer_size, &offset);
        if (!success) {
            if (d->state == OPCUA_STATE_ERROR) return 0;
            break;
        }
        if (d->state == OPCUA_STATE_COMPLETE) {
            if (offset >= d->buffer_size) break;
            continue;
        }
    }

    if (offset > 0) {
        size_t remaining = d->buffer_size - offset;
        if (remaining > 0)
            memmove(d->buffer, d->buffer + offset, remaining);
        d->buffer_size = remaining;
    }

    return 0;
}

static const char* opcua_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "opcua";
    return ((OpcuaDecoderData*)decoder->private_data)->protocol;
}

static void opcua_destroy(Decoder* decoder) {
    if (!decoder) return;
    if (decoder->private_data) {
        OpcuaDecoderData* d = (OpcuaDecoderData*)decoder->private_data;
        if (d->buffer) DEC_FREE(decoder, d->buffer);
        if (d->body_buffer) DEC_FREE(decoder, d->body_buffer);
        DEC_FREE(decoder, d);
    }
    DEC_FREE(decoder, decoder);
}
