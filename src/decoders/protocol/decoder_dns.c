#include "decoders/protocol/decoder_dns.h"
#include "decoder_internal.h"
#include "protocol_stream.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// 前向声明
static bool dns_init(Decoder* decoder);
static void dns_reset(Decoder* decoder);
static void dns_destroy(Decoder* decoder);
static size_t dns_decode(Decoder* decoder, const uint8_t* data, size_t len,
                         bool is_final, uint8_t* out, size_t out_size);
static const char* dns_get_protocol(Decoder* decoder);

// 状态处理函数
static bool handle_header(DnsDecoderData* data);
static bool handle_question(DnsDecoderData* data);
static bool handle_answer(DnsDecoderData* data);
static bool handle_authority(DnsDecoderData* data);
static bool handle_additional(DnsDecoderData* data);
static bool handle_complete(DnsDecoderData* data);
static bool handle_error(DnsDecoderData* data);

// 辅助函数
static uint16_t read_uint16(const uint8_t* data);
static uint32_t read_uint32(const uint8_t* data);
static int parse_domain_name(const uint8_t* buffer, size_t buffer_size,
                             size_t* offset, char* name, size_t name_size);
static void free_questions(DnsQuestion* q);
static void free_resource_records(DnsResourceRecord* rr);

// 状态机映射表
static const DnsStateMachineEntry g_state_machine[] = {
    {DNS_STATE_HEADER, handle_header},
    {DNS_STATE_QUESTION, handle_question},
    {DNS_STATE_ANSWER, handle_answer},
    {DNS_STATE_AUTHORITY, handle_authority},
    {DNS_STATE_ADDITIONAL, handle_additional},
    {DNS_STATE_COMPLETE, handle_complete},
    {DNS_STATE_ERROR, handle_error},
};

// 创建DNS解码器
Decoder* dns_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_DNS_DECODER);
    if (!decoder) return NULL;

    DnsDecoderData* data = (DnsDecoderData*)DEC_MALLOC_CAT(sizeof(DnsDecoderData), MEM_CATEGORY_DNS_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(decoder, 0, sizeof(Decoder));
    memset(data, 0, sizeof(DnsDecoderData));
    strncpy(data->protocol, "dns", sizeof(data->protocol) - 1);

    decoder->private_data = data;
    decoder->init = dns_init;
    decoder->reset = dns_reset;
    decoder->decode = dns_decode;
    decoder->get_protocol = dns_get_protocol;
    decoder->destroy = dns_destroy;

    decoder->mem_category = MEM_CATEGORY_DNS_DECODER;
    return decoder;
}

static bool dns_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;

    DnsDecoderData* data = (DnsDecoderData*)decoder->private_data;
    data->buffer_capacity = 8192;
    data->buffer = (uint8_t*)DEC_MALLOC(decoder, data->buffer_capacity);
    if (!data->buffer) return false;

    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = DNS_STATE_HEADER;
    data->offset = 0;

    memset(&data->message, 0, sizeof(DnsMessage));
    data->questions_parsed = 0;
    data->answers_parsed = 0;
    data->authorities_parsed = 0;
    data->additionals_parsed = 0;

    data->query_count = 0;
    data->response_count = 0;
    data->error_count = 0;

    return true;
}

static void dns_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;

    DnsDecoderData* data = (DnsDecoderData*)decoder->private_data;

    // 释放消息数据
    free_questions(data->message.questions);
    free_resource_records(data->message.answers);
    free_resource_records(data->message.authorities);
    free_resource_records(data->message.additionals);

    data->buffer_size = 0;
    data->state = DNS_STATE_HEADER;
    data->offset = 0;

    memset(&data->message, 0, sizeof(DnsMessage));
    data->questions_parsed = 0;
    data->answers_parsed = 0;
    data->authorities_parsed = 0;
    data->additionals_parsed = 0;
}

static void dns_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        DnsDecoderData* data = (DnsDecoderData*)decoder->private_data;

        // 释放消息数据
        free_questions(data->message.questions);
        free_resource_records(data->message.answers);
        free_resource_records(data->message.authorities);
        free_resource_records(data->message.additionals);

        // 释放缓冲区
        if (data->buffer) {
            DEC_FREE(decoder, data->buffer);
        }
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}

static const char* dns_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "unknown";
    DnsDecoderData* data = (DnsDecoderData*)decoder->private_data;
    return data->protocol;
}

static size_t dns_decode(Decoder* decoder, const uint8_t* input, size_t len,
                         bool is_final, uint8_t* out, size_t out_size) {
    if (!decoder || !decoder->private_data || !input) return 0;

    DnsDecoderData* data = (DnsDecoderData*)decoder->private_data;

    // 追加数据到缓冲区
    if (data->buffer_size + len > data->buffer_capacity) {
        size_t new_capacity = data->buffer_capacity * 2;
        while (new_capacity < data->buffer_size + len) {
            new_capacity *= 2;
        }
        uint8_t* new_buffer = (uint8_t*)DEC_REALLOC(decoder, data->buffer, new_capacity);
        if (!new_buffer) {
            data->state = DNS_STATE_ERROR;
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
    while (continue_processing && data->state != DNS_STATE_COMPLETE && data->state != DNS_STATE_ERROR) {
        DnsStateHandler handler = NULL;
        for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
            if (g_state_machine[i].state == data->state) {
                handler = g_state_machine[i].handler;
                break;
            }
        }

        if (handler) {
            continue_processing = handler(data);
        } else {
            data->state = DNS_STATE_ERROR;
            break;
        }
    }

    // 状态机循环在 state 变为 COMPLETE/ERROR 的当轮即退出, 不会经由映射表
    // 调用对应 handler, 因此这里显式触发完成/错误处理 (如 DNS 结果打印)。
    if (data->state == DNS_STATE_COMPLETE) {
        handle_complete(data);
        if (is_final) {
            dns_reset(decoder);
        }
    } else if (data->state == DNS_STATE_ERROR) {
        handle_error(data);
    }

    return 0;
}

// 读取16位大端整数
static uint16_t read_uint16(const uint8_t* data) {
    return (uint16_t)((data[0] << 8) | data[1]);
}

// 读取32位大端整数
static uint32_t read_uint32(const uint8_t* data) {
    return (uint32_t)((data[0] << 24) | (data[1] << 16) | (data[2] << 8) | data[3]);
}

// 解析域名（支持压缩）
static int parse_domain_name(const uint8_t* buffer, size_t buffer_size,
                             size_t* offset, char* name, size_t name_size) {
    size_t pos = *offset;
    size_t name_pos = 0;
    bool jumped = false;
    size_t jump_offset = 0;
    int labels = 0;

    while (pos < buffer_size && labels < 127) {
        uint8_t len = buffer[pos];

        // 结束标记
        if (len == 0) {
            pos++;
            /* 若发生过压缩跳转, 必须把 offset 推进到跳转指针之后 (jump_offset),
               而不是继续用 pos (那是解引用后的位置)。否则调用方会在原处继续
               解析, 导致整段 RR 字段错位 (原 bug: jumped 时提前 return 跳过了
               末尾的 offset 更新)。 */
            if (jumped) *offset = jump_offset;
            else        *offset = pos;
            name[name_pos] = '\0';
            return 0;
        }

        // 压缩指针
        if ((len & 0xC0) == 0xC0) {
            if (pos + 1 >= buffer_size) return -1;
            if (!jumped) {
                jump_offset = pos + 2;
                jumped = true;
            }
            uint16_t pointer = ((len & 0x3F) << 8) | buffer[pos + 1];
            pos = pointer;
            continue;
        }

        // 普通标签
        if (len > 63) return -1;
        pos++;
        if (pos + len > buffer_size) return -1;

        if (name_pos > 0 && name_pos < name_size - 1) {
            name[name_pos++] = '.';
        }

        for (uint8_t i = 0; i < len && name_pos < name_size - 1; i++) {
            name[name_pos++] = buffer[pos++];
        }
        labels++;
    }

    if (jumped) *offset = jump_offset;
    else *offset = pos;

    name[name_pos] = '\0';
    return 0;
}

// 处理DNS头部
static bool handle_header(DnsDecoderData* data) {
    if (data->buffer_size < 12) {
        return false; // 需要更多数据
    }

    const uint8_t* buf = data->buffer;
    data->message.header.id = read_uint16(buf);
    data->message.header.flags = read_uint16(buf + 2);
    data->message.header.qdcount = read_uint16(buf + 4);
    data->message.header.ancount = read_uint16(buf + 6);
    data->message.header.nscount = read_uint16(buf + 8);
    data->message.header.arcount = read_uint16(buf + 10);

    data->offset = 12;

    // 判断是查询还是响应
    bool is_response = (data->message.header.flags & 0x8000) != 0;
    if (is_response) {
        data->response_count++;
    } else {
        data->query_count++;
    }

    // 转到问题部分
    if (data->message.header.qdcount > 0) {
        data->state = DNS_STATE_QUESTION;
    } else if (data->message.header.ancount > 0) {
        data->state = DNS_STATE_ANSWER;
    } else if (data->message.header.nscount > 0) {
        data->state = DNS_STATE_AUTHORITY;
    } else if (data->message.header.arcount > 0) {
        data->state = DNS_STATE_ADDITIONAL;
    } else {
        data->state = DNS_STATE_COMPLETE;
    }

    return true;
}

// 处理问题部分
static bool handle_question(DnsDecoderData* data) {
    while (data->questions_parsed < data->message.header.qdcount) {
        if (data->offset >= data->buffer_size) {
            return false; // 需要更多数据
        }

        DnsQuestion* q = (DnsQuestion*)DEC_MALLOC_CAT(sizeof(DnsQuestion), MEM_CATEGORY_DNS_DECODER);
        if (!q) {
            data->state = DNS_STATE_ERROR;
            return false;
        }
        memset(q, 0, sizeof(DnsQuestion));

        // 解析域名
        char name[256];
        if (parse_domain_name(data->buffer, data->buffer_size, &data->offset, name, sizeof(name)) < 0) {
            DEC_FREE_CAT(q);
            return false;
        }

        q->qname = (char*)DEC_MALLOC_CAT(strlen(name) + 1, MEM_CATEGORY_DNS_DECODER);
        if (q->qname) {
            strcpy(q->qname, name);
        }

        // 解析类型和类
        if (data->offset + 4 > data->buffer_size) {
            DEC_FREE_CAT(q->qname);
            DEC_FREE_CAT(q);
            return false;
        }

        q->qtype = read_uint16(data->buffer + data->offset);
        q->qclass = read_uint16(data->buffer + data->offset + 2);
        data->offset += 4;

        // 添加到链表
        q->next = data->message.questions;
        data->message.questions = q;
        data->questions_parsed++;
    }

    // 转到下一个状态
    if (data->message.header.ancount > 0) {
        data->state = DNS_STATE_ANSWER;
    } else if (data->message.header.nscount > 0) {
        data->state = DNS_STATE_AUTHORITY;
    } else if (data->message.header.arcount > 0) {
        data->state = DNS_STATE_ADDITIONAL;
    } else {
        data->state = DNS_STATE_COMPLETE;
    }

    return true;
}

// 解析资源记录（通用函数）
static bool parse_resource_record(DnsDecoderData* data, DnsResourceRecord** list) {
    if (data->offset >= data->buffer_size) {
        return false;
    }

    DnsResourceRecord* rr = (DnsResourceRecord*)DEC_MALLOC_CAT(sizeof(DnsResourceRecord), MEM_CATEGORY_DNS_DECODER);
    if (!rr) {
        data->state = DNS_STATE_ERROR;
        return false;
    }
    memset(rr, 0, sizeof(DnsResourceRecord));

    // 解析域名
    char name[256];
    if (parse_domain_name(data->buffer, data->buffer_size, &data->offset, name, sizeof(name)) < 0) {
        DEC_FREE_CAT(rr);
        return false;
    }

    rr->name = (char*)DEC_MALLOC_CAT(strlen(name) + 1, MEM_CATEGORY_DNS_DECODER);
    if (rr->name) {
        strcpy(rr->name, name);
    }

    // 解析类型、类、TTL、数据长度
    if (data->offset + 10 > data->buffer_size) {
        DEC_FREE_CAT(rr->name);
        DEC_FREE_CAT(rr);
        return false;
    }

    rr->type = read_uint16(data->buffer + data->offset);
    rr->rclass = read_uint16(data->buffer + data->offset + 2);
    rr->ttl = read_uint32(data->buffer + data->offset + 4);
    rr->rdlength = read_uint16(data->buffer + data->offset + 8);
    data->offset += 10;

    // 读取资源数据
    if (data->offset + rr->rdlength > data->buffer_size) {
        DEC_FREE_CAT(rr->name);
        DEC_FREE_CAT(rr);
        return false;
    }

    if (rr->rdlength > 0) {
        rr->rdata = (uint8_t*)DEC_MALLOC_CAT(rr->rdlength, MEM_CATEGORY_DNS_DECODER);
        if (rr->rdata) {
            memcpy(rr->rdata, data->buffer + data->offset, rr->rdlength);
        }
    }
    data->offset += rr->rdlength;

    // 添加到链表
    rr->next = *list;
    *list = rr;

    return true;
}

// 处理应答部分
static bool handle_answer(DnsDecoderData* data) {
    while (data->answers_parsed < data->message.header.ancount) {
        if (!parse_resource_record(data, &data->message.answers)) {
            return false;
        }
        data->answers_parsed++;
    }

    // 转到下一个状态
    if (data->message.header.nscount > 0) {
        data->state = DNS_STATE_AUTHORITY;
    } else if (data->message.header.arcount > 0) {
        data->state = DNS_STATE_ADDITIONAL;
    } else {
        data->state = DNS_STATE_COMPLETE;
    }

    return true;
}

// 处理授权部分
static bool handle_authority(DnsDecoderData* data) {
    while (data->authorities_parsed < data->message.header.nscount) {
        if (!parse_resource_record(data, &data->message.authorities)) {
            return false;
        }
        data->authorities_parsed++;
    }

    // 转到下一个状态
    if (data->message.header.arcount > 0) {
        data->state = DNS_STATE_ADDITIONAL;
    } else {
        data->state = DNS_STATE_COMPLETE;
    }

    return true;
}

// 处理附加部分
static bool handle_additional(DnsDecoderData* data) {
    while (data->additionals_parsed < data->message.header.arcount) {
        if (!parse_resource_record(data, &data->message.additionals)) {
            return false;
        }
        data->additionals_parsed++;
    }

    data->state = DNS_STATE_COMPLETE;
    return true;
}

// 处理完成状态
// 每个 DNS 会话只打印一条信息: 仅响应方向打印 (响应消息含 question 回显 +
// 全部答案, 一条即覆盖该次查询的完整信息); 查询方向不打印, 避免刷屏。
// 打印强制带换行。
static void dns_fmt_answers(const DnsDecoderData* data, char* out, size_t out_size) {
    out[0] = '\0';
    size_t written = 0;
    int shown = 0;
    for (const DnsResourceRecord* rr = data->message.answers; rr && shown < 4;
         rr = rr->next) {
        char part[96];
        if (rr->type == DNS_QTYPE_A && rr->rdlength >= 4 && rr->rdata) {
            snprintf(part, sizeof(part), "%u.%u.%u.%u",
                     rr->rdata[0], rr->rdata[1], rr->rdata[2], rr->rdata[3]);
        } else if (rr->type == DNS_QTYPE_AAAA && rr->rdlength >= 16 && rr->rdata) {
            const uint8_t* b = rr->rdata;
            snprintf(part, sizeof(part),
                     "%02x%02x:%02x%02x:%02x%02x:%02x%02x:"
                     "%02x%02x:%02x%02x:%02x%02x:%02x%02x",
                     b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7],
                     b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
        } else if (rr->type == DNS_QTYPE_CNAME) {
            snprintf(part, sizeof(part), "(CNAME)");
        } else {
            snprintf(part, sizeof(part), "(type %u)", rr->type);
        }
        size_t plen = strlen(part);
        if (written + plen + 2 < out_size) {
            if (written > 0) { strcat(out, ", "); written += 2; }
            strcat(out, part);
            written += plen;
            shown++;
        }
    }
    if (shown == 0) {
        strncpy(out, "(no answer)", out_size - 1);
        out[out_size - 1] = '\0';
    }
}

static bool handle_complete(DnsDecoderData* data) {
    if (data->message.header.flags & 0x8000) {  /* response */
        const char* qname = "?";
        if (data->message.questions && data->message.questions->qname)
            qname = data->message.questions->qname;

        int rcode = data->message.header.flags & 0x0F;
        char answers[512];
        if (rcode == DNS_RCODE_NXDOMAIN) {
            snprintf(answers, sizeof(answers), "NXDOMAIN");
        } else if (rcode != DNS_RCODE_NOERROR) {
            snprintf(answers, sizeof(answers), "RCODE %d", rcode);
        } else {
            dns_fmt_answers(data, answers, sizeof(answers));
        }
        printf("[DNS] %s -> %s\n", qname, answers);
    }
    return false;
}

// 处理错误状态
static bool handle_error(DnsDecoderData* data) {
    data->error_count++;
    printf("[DNS] parse error\n");
    return false;
}

// 释放问题链表
static void free_questions(DnsQuestion* q) {
    while (q) {
        DnsQuestion* next = q->next;
        if (q->qname) DEC_FREE_CAT(q->qname);
        DEC_FREE_CAT(q);
        q = next;
    }
}

// 释放资源记录链表
static void free_resource_records(DnsResourceRecord* rr) {
    while (rr) {
        DnsResourceRecord* next = rr->next;
        if (rr->name) DEC_FREE_CAT(rr->name);
        if (rr->rdata) DEC_FREE_CAT(rr->rdata);
        DEC_FREE_CAT(rr);
        rr = next;
    }
}

// 从DNS解码器中提取事务ID
bool dns_get_transaction_id(Decoder* decoder, uint32_t* txn_id) {
    if (!decoder || !decoder->private_data || !txn_id) return false;

    DnsDecoderData* data = (DnsDecoderData*)decoder->private_data;

    // 只有在头部已解析后才能提取ID
    if (data->state == DNS_STATE_HEADER && data->offset == 0) {
        return false;
    }

    *txn_id = (uint32_t)data->message.header.id;
    return true;
}

// 便捷函数: 为DNS流注册事务回调
void dns_stream_setup(ProtocolStream* stream,
                      OnTransactionCompleteFunc on_complete,
                      void* user_data) {
    if (!stream) return;
    protocol_stream_set_txn_callback(stream, dns_get_transaction_id,
                                     on_complete, user_data);
}
