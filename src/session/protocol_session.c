#include "protocol_session.h"
#include "decoder_internal.h"
#include <string.h>
#include <stdlib.h>

// 构建归一化会话键 (小IP在前)
SessionKey session_key_build(uint32_t src_ip, uint32_t dst_ip,
                             uint16_t src_port, uint16_t dst_port,
                             uint8_t protocol) {
    SessionKey key;
    memset(&key, 0, sizeof(key));
    key.protocol = protocol;

    if (src_ip < dst_ip || (src_ip == dst_ip && src_port <= dst_port)) {
        key.src_ip = src_ip;
        key.dst_ip = dst_ip;
        key.src_port = src_port;
        key.dst_port = dst_port;
    } else {
        key.src_ip = dst_ip;
        key.dst_ip = src_ip;
        key.src_port = dst_port;
        key.dst_port = src_port;
    }
    return key;
}

// 比较会话键
bool session_key_equal(const SessionKey* a, const SessionKey* b) {
    return a->src_ip == b->src_ip &&
           a->dst_ip == b->dst_ip &&
           a->src_port == b->src_port &&
           a->dst_port == b->dst_port &&
           a->protocol == b->protocol;
}

// FNV-1a 哈希
uint32_t session_key_hash(const SessionKey* key) {
    const uint8_t* data = (const uint8_t*)key;
    uint32_t hash = 2166136261u;
    size_t len = sizeof(SessionKey);
    for (size_t i = 0; i < len; i++) {
        hash ^= data[i];
        hash *= 16777619u;
    }
    return hash;
}

// 创建会话
ProtocolSession* protocol_session_create(const SessionKey* key,
                                         uint32_t initiator_ip,
                                         uint16_t initiator_port) {
    if (!key) return NULL;

    DECODER_CATEGORY_BEGIN(MEM_CATEGORY_PROTOCOL_SESSION);

    ProtocolSession* session = (ProtocolSession*)DECODER_CALLOC(
        1, sizeof(ProtocolSession));
    if (!session) {
        DECODER_CATEGORY_END();
        return NULL;
    }

    session->key = *key;
    session->state = SESSION_STATE_ACTIVE;
    session->created_time = time(NULL);
    session->last_active_time = session->created_time;
    session->initiator_ip = initiator_ip;
    session->initiator_port = initiator_port;
    session->is_new = true;

    DECODER_CATEGORY_END();
    return session;
}

// 销毁会话
void protocol_session_destroy(ProtocolSession* session) {
    if (!session) return;

    DECODER_CATEGORY_BEGIN(MEM_CATEGORY_PROTOCOL_SESSION);

    // 销毁所有流
    ProtocolStream* stream = session->streams;
    while (stream) {
        ProtocolStream* next = stream->next;
        protocol_stream_destroy(stream);
        stream = next;
    }

    DECODER_FREE(session);

    DECODER_CATEGORY_END();
}

// 查找或创建协议流
ProtocolStream* protocol_session_get_stream(ProtocolSession* session,
                                            const char* protocol_name,
                                            DecoderFactoryFunc factory) {
    if (!session || !protocol_name || !factory) return NULL;

    // 查找已有流
    ProtocolStream* stream = session->streams;
    while (stream) {
        if (strcmp(stream->protocol_name, protocol_name) == 0) {
            return stream;
        }
        stream = stream->next;
    }

    // 创建新流
    stream = protocol_stream_create(protocol_name, factory);
    if (stream) {
        stream->next = session->streams;
        session->streams = stream;
    }
    return stream;
}

// 判断数据包方向
StreamDirection protocol_session_get_direction(const ProtocolSession* session,
                                               uint32_t src_ip,
                                               uint16_t src_port) {
    if (!session) return STREAM_DIR_REQUEST;

    if (src_ip == session->initiator_ip &&
        src_port == session->initiator_port) {
        return STREAM_DIR_REQUEST;
    }
    return STREAM_DIR_RESPONSE;
}

// 更新活跃时间
void protocol_session_touch(ProtocolSession* session) {
    if (session) {
        session->last_active_time = time(NULL);
    }
}

// 检查会话是否超时
bool protocol_session_is_expired(const ProtocolSession* session,
                                 time_t timeout_seconds) {
    if (!session) return true;
    time_t now = time(NULL);
    return (now - session->last_active_time) >= timeout_seconds;
}
