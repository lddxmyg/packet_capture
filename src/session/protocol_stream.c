#include "protocol_stream.h"
#include "decoder_internal.h"
#include <string.h>
#include <stdlib.h>

// 创建协议流
ProtocolStream* protocol_stream_create(const char* protocol_name,
                                       DecoderFactoryFunc factory) {
    if (!protocol_name || !factory) return NULL;

    DECODER_CATEGORY_BEGIN(MEM_CATEGORY_PROTOCOL_STREAM);

    ProtocolStream* stream = (ProtocolStream*)DECODER_CALLOC(1, sizeof(ProtocolStream));
    if (!stream) {
        DECODER_CATEGORY_END();
        return NULL;
    }

    strncpy(stream->protocol_name, protocol_name, sizeof(stream->protocol_name) - 1);
    stream->protocol_name[sizeof(stream->protocol_name) - 1] = '\0';
    stream->decoder_factory = factory;

    // 创建双向解码器
    for (int i = 0; i < 2; i++) {
        stream->decoders[i] = factory();
        if (!stream->decoders[i]) {
            // 清理已创建的
            for (int j = 0; j < i; j++) {
                decoder_destroy(stream->decoders[j]);
            }
            DECODER_FREE(stream);
            DECODER_CATEGORY_END();
            return NULL;
        }
        decoder_init(stream->decoders[i]);
    }

    DECODER_CATEGORY_END();
    return stream;
}

// 释放事务链表
static void free_transactions(ProtocolTransaction* txn) {
    while (txn) {
        ProtocolTransaction* next = txn->next;
        DECODER_FREE(txn);
        txn = next;
    }
}

// 销毁协议流
void protocol_stream_destroy(ProtocolStream* stream) {
    if (!stream) return;

    DECODER_CATEGORY_BEGIN(MEM_CATEGORY_PROTOCOL_STREAM);

    for (int i = 0; i < 2; i++) {
        if (stream->decoders[i]) {
            decoder_destroy(stream->decoders[i]);
        }
    }

    free_transactions(stream->transactions);
    DECODER_FREE(stream);

    DECODER_CATEGORY_END();
}

// 向流中送入数据
size_t protocol_stream_feed(ProtocolStream* stream, StreamDirection dir,
                            const uint8_t* data, size_t length, bool is_final) {
    if (!stream || !data || dir > STREAM_DIR_RESPONSE) return 0;

    DECODER_CATEGORY_BEGIN(MEM_CATEGORY_PROTOCOL_STREAM);

    Decoder* dec = stream->decoders[dir];
    if (!dec) {
        DECODER_CATEGORY_END();
        return 0;
    }

    // 调用解码器 (始终传is_final=false避免解码器内部自动重置导致事务ID丢失)
    uint8_t output[4096];
    size_t result = decoder_decode(dec, data, length, false, output, sizeof(output));

    // 提取事务ID (在解码器reset之前，确保解码器状态完整)
    if (stream->get_txn_id) {
        uint32_t txn_id = 0;
        if (stream->get_txn_id(dec, &txn_id)) {
            if (dir == STREAM_DIR_REQUEST) {
                // 请求方向: 创建新事务
                ProtocolTransaction* txn = (ProtocolTransaction*)DECODER_CALLOC(
                    1, sizeof(ProtocolTransaction));
                if (txn) {
                    txn->transaction_id = txn_id;
                    txn->state = TXN_STATE_PENDING;
                    txn->request_time = time(NULL);
                    txn->next = stream->transactions;
                    stream->transactions = txn;
                }
            } else {
                // 响应方向: 查找匹配事务
                ProtocolTransaction* txn = protocol_stream_find_transaction(
                    stream, txn_id);
                if (txn && txn->state == TXN_STATE_PENDING) {
                    txn->state = TXN_STATE_MATCHED;
                    txn->response_time = time(NULL);
                    if (stream->on_complete) {
                        stream->on_complete(txn, stream->user_data);
                    }
                }
            }
        }
    }

    // TCP流式协议不重置解码器 (数据跨包)，UDP每包完整后重置
    if (is_final) {
        decoder_reset(dec);
    }

    DECODER_CATEGORY_END();
    return result;
}

// 设置事务回调
void protocol_stream_set_txn_callback(ProtocolStream* stream,
                                      GetTransactionIdFunc get_txn_id,
                                      OnTransactionCompleteFunc on_complete,
                                      void* user_data) {
    if (!stream) return;
    stream->get_txn_id = get_txn_id;
    stream->on_complete = on_complete;
    stream->user_data = user_data;
}

// 查找事务
ProtocolTransaction* protocol_stream_find_transaction(ProtocolStream* stream,
                                                      uint32_t txn_id) {
    if (!stream) return NULL;
    ProtocolTransaction* txn = stream->transactions;
    while (txn) {
        if (txn->transaction_id == txn_id) return txn;
        txn = txn->next;
    }
    return NULL;
}

// 清理超时事务
void protocol_stream_cleanup_transactions(ProtocolStream* stream,
                                          time_t timeout_seconds) {
    if (!stream) return;

    DECODER_CATEGORY_BEGIN(MEM_CATEGORY_PROTOCOL_STREAM);

    time_t now = time(NULL);
    ProtocolTransaction** pp = &stream->transactions;
    while (*pp) {
        ProtocolTransaction* txn = *pp;
        bool should_remove = false;

        if (txn->state == TXN_STATE_PENDING &&
            (now - txn->request_time) >= timeout_seconds) {
            txn->state = TXN_STATE_TIMEOUT;
            // 通知超时
            if (stream->on_complete) {
                stream->on_complete(txn, stream->user_data);
            }
            should_remove = true;
        } else if (txn->state == TXN_STATE_MATCHED &&
                   (now - txn->response_time) >= timeout_seconds) {
            // 已匹配事务延迟清理 (保留timeout_seconds用于日志/展示)
            should_remove = true;
        }

        if (should_remove) {
            *pp = txn->next;
            DECODER_FREE(txn);
        } else {
            pp = &txn->next;
        }
    }

    DECODER_CATEGORY_END();
}

// 获取待处理事务数量
size_t protocol_stream_pending_count(const ProtocolStream* stream) {
    if (!stream) return 0;
    size_t count = 0;
    const ProtocolTransaction* txn = stream->transactions;
    while (txn) {
        if (txn->state == TXN_STATE_PENDING) count++;
        txn = txn->next;
    }
    return count;
}
