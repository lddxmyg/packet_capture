#include "session_manager.h"
#include "decoder_internal.h"
#include "packet_capture.h"
#include "decoders/protocol/decoder_http.h"
#include "decoders/protocol/decoder_smb.h"
#include <string.h>
#include <stdlib.h>

// 查找协议注册信息
static ProtocolRegistration* find_registration(SessionManager* mgr,
                                               const char* protocol_name) {
    ProtocolRegistration* reg = mgr->registrations;
    while (reg) {
        if (strcmp(reg->protocol_name, protocol_name) == 0) return reg;
        reg = reg->next;
    }
    return NULL;
}

// 创建会话管理器
SessionManager* session_manager_create(void) {
    DECODER_CATEGORY_BEGIN(MEM_CATEGORY_SESSION_MANAGER);

    SessionManager* mgr = (SessionManager*)DECODER_CALLOC(
        1, sizeof(SessionManager));
    if (!mgr) {
        DECODER_CATEGORY_END();
        return NULL;
    }

    mgr->session_timeout = SESSION_DEFAULT_TIMEOUT;

    DECODER_CATEGORY_END();
    return mgr;
}

// 销毁会话管理器
void session_manager_destroy(SessionManager* mgr) {
    if (!mgr) return;

    DECODER_CATEGORY_BEGIN(MEM_CATEGORY_SESSION_MANAGER);

    // 销毁所有会话
    for (size_t i = 0; i < SESSION_HASH_TABLE_SIZE; i++) {
        ProtocolSession* session = mgr->buckets[i];
        while (session) {
            ProtocolSession* next = session->next;
            protocol_session_destroy(session);
            session = next;
        }
    }

    // 销毁注册信息
    ProtocolRegistration* reg = mgr->registrations;
    while (reg) {
        ProtocolRegistration* next = reg->next;
        DECODER_FREE(reg);
        reg = next;
    }

    DECODER_FREE(mgr);

    DECODER_CATEGORY_END();
}

// 注册协议
bool session_manager_register_protocol(SessionManager* mgr,
                                       const char* protocol_name,
                                       DecoderFactoryFunc factory,
                                       GetTransactionIdFunc get_txn_id,
                                       OnTransactionCompleteFunc on_complete,
                                       void* user_data) {
    if (!mgr || !protocol_name || !factory) return false;

    // 检查是否已注册
    if (find_registration(mgr, protocol_name)) return false;

    DECODER_CATEGORY_BEGIN(MEM_CATEGORY_SESSION_MANAGER);

    ProtocolRegistration* reg = (ProtocolRegistration*)DECODER_CALLOC(
        1, sizeof(ProtocolRegistration));
    if (!reg) {
        DECODER_CATEGORY_END();
        return false;
    }

    strncpy(reg->protocol_name, protocol_name, sizeof(reg->protocol_name) - 1);
    reg->protocol_name[sizeof(reg->protocol_name) - 1] = '\0';
    reg->factory = factory;
    reg->get_txn_id = get_txn_id;
    reg->on_complete = on_complete;
    reg->user_data = user_data;

    reg->next = mgr->registrations;
    mgr->registrations = reg;

    DECODER_CATEGORY_END();
    return true;
}

// 内部: 从哈希表中移除并销毁会话
static void remove_session(SessionManager* mgr, const SessionKey* key) {
    uint32_t idx = session_key_hash(key) % SESSION_HASH_TABLE_SIZE;
    ProtocolSession** pp = &mgr->buckets[idx];
    while (*pp) {
        if (session_key_equal(&(*pp)->key, key)) {
            ProtocolSession* victim = *pp;
            *pp = victim->next;
            protocol_session_destroy(victim);
            mgr->session_count--;
            return;
        }
        pp = &(*pp)->next;
    }
}

// 处理数据包 (扩展版: 额外返回是否为新会话)
// 在锁内完成全部会话表读写及 is_new 判定, 避免抓包线程与定时器线程
// (cleanup/foreach) 并发访问 buckets 链表导致 use-after-free。
bool session_manager_process_packet_ex(SessionManager* mgr,
                                        const PacketInfo* packet,
                                        bool* is_new_session) {
    if (is_new_session) *is_new_session = false;

    if (!mgr || !packet || !packet->app_protocol) {
        return false;
    }

    // FIN/RST包可以没有载荷
    bool is_fin_rst = (packet->transport_protocol == IP_PROTO_TCP) &&
                      (packet->tcp_flags & (TCP_FLAG_FIN | TCP_FLAG_RST));
    if (!is_fin_rst && (!packet->payload || packet->payload_length == 0)) {
        return false;
    }

    // 查找协议注册
    ProtocolRegistration* reg = find_registration(mgr, packet->app_protocol);
    if (!reg) return false;

    // 构建归一化会话键
    SessionKey key = session_key_build(packet->src_ip, packet->dst_ip,
                                       packet->src_port, packet->dst_port,
                                       packet->transport_protocol);

    // 查找或创建会话
    uint32_t idx = session_key_hash(&key) % SESSION_HASH_TABLE_SIZE;
    ProtocolSession* session = mgr->buckets[idx];
    while (session) {
        if (session_key_equal(&session->key, &key)) break;
        session = session->next;
    }

    bool created = false;
    if (!session) {
        session = protocol_session_create(&key, packet->src_ip,
                                          packet->src_port);
        if (!session) return false;

        session->next = mgr->buckets[idx];
        mgr->buckets[idx] = session;
        mgr->session_count++;
        created = true;
    } else if (session->state == SESSION_STATE_CLOSED) {
        /* 5元组被复用 (旧连接已关闭) : 移除旧会话, 创建新会话 */
        remove_session(mgr, &session->key);
        session = protocol_session_create(&key, packet->src_ip,
                                          packet->src_port);
        if (!session) return false;

        session->next = mgr->buckets[idx];
        mgr->buckets[idx] = session;
        mgr->session_count++;
        created = true;
    }

    // 更新活跃时间
    protocol_session_touch(session);

    // 在锁内判定 is_new (session 指针有效):
    //   新建 → 报告 new (is_new 标志由 create 置 true, 留给下一包再报告一次)
    //   已存在且 is_new 标志仍真 → 报告 new 并清除
    bool report_new = false;
    if (created) {
        report_new = true;
    } else if (session->is_new) {
        report_new = true;
        session->is_new = false;
    }

    // 查找或创建协议流
    ProtocolStream* stream = protocol_session_get_stream(
        session, packet->app_protocol, reg->factory);
    if (!stream) {
        if (is_new_session) *is_new_session = report_new;
        return false;
    }

    // 设置事务回调 (如果尚未设置)
    if (reg->get_txn_id && !stream->get_txn_id) {
        protocol_stream_set_txn_callback(stream, reg->get_txn_id,
                                         reg->on_complete, reg->user_data);
    }

    // HTTP文件提取: 首次遇到时设置会话五元组信息
    if (strcmp(packet->app_protocol, "http") == 0) {
        for (int i = 0; i < 2; i++) {
            if (stream->decoders[i]) {
                http_decoder_set_file_output(stream->decoders[i],
                    packet->src_ip, packet->src_port,
                    packet->dst_ip, packet->dst_port, NULL);
            }
        }
    }

    // SMB文件提取: 首次遇到时设置会话五元组信息并链接请求/响应解码器
    if (strcmp(packet->app_protocol, "smb") == 0) {
        for (int i = 0; i < 2; i++) {
            if (stream->decoders[i]) {
                smb_decoder_set_file_output(stream->decoders[i],
                    packet->src_ip, packet->src_port,
                    packet->dst_ip, packet->dst_port, NULL);
            }
        }
        /* 链接请求和响应解码器的共享状态 (使CREATE/READ/CLOSE跨方向工作) */
        if (stream->decoders[0] && stream->decoders[1]) {
            smb_decoder_link_shared(stream->decoders[0], stream->decoders[1]);
        }
    }

    // 判断方向并送入数据
    StreamDirection dir = protocol_session_get_direction(
        session, packet->src_ip, packet->src_port);

    // 更新流量统计
    session->packet_count++;
    session->byte_count += packet->payload_length;
    if (dir == STREAM_DIR_REQUEST) {
        session->req_packets++;
    } else {
        session->rsp_packets++;
    }

    // 仅在有载荷时才送入解码器
    if (packet->payload && packet->payload_length > 0) {
        protocol_stream_feed(stream, dir, packet->payload,
                             packet->payload_length, packet->is_final);
    }

    // TCP FIN/RST 老化: 跟踪连接关闭状态
    //   首个 FIN -> CLOSING (半关闭, 另一方向可能仍有尾部数据)
    //   RST 或双向 FIN -> CLOSED (不再送入解码器, 会话保留在表中,
    //   由周期性 cleanup 统一回收, SHM 快照可见 CLOSED 状态)
    if (packet->transport_protocol == IP_PROTO_TCP) {
        if (packet->tcp_flags & TCP_FLAG_RST) {
            session->has_rst = true;
            session->state = SESSION_STATE_CLOSED;
        } else if (packet->tcp_flags & TCP_FLAG_FIN) {
            session->fin_count++;
            session->state = (session->fin_count >= 2)
                                 ? SESSION_STATE_CLOSED
                                 : SESSION_STATE_CLOSING;
        }

        if (session->state == SESSION_STATE_CLOSED) {
            if (is_new_session) *is_new_session = report_new;
            return true;
        }
    }

    if (is_new_session) *is_new_session = report_new;
    return true;
}

// 2 参包装: 兼容旧调用方与测试 (不关心 is_new)
bool session_manager_process_packet(SessionManager* mgr,
                                    const PacketInfo* packet) {
    return session_manager_process_packet_ex(mgr, packet, NULL);
}

// 查找会话
ProtocolSession* session_manager_find_session(SessionManager* mgr,
                                              const SessionKey* key) {
    if (!mgr || !key) return NULL;

    uint32_t idx = session_key_hash(key) % SESSION_HASH_TABLE_SIZE;
    ProtocolSession* session = mgr->buckets[idx];
    while (session) {
        if (session_key_equal(&session->key, key)) return session;
        session = session->next;
    }
    return NULL;
}

// 清理超时会话
size_t session_manager_cleanup(SessionManager* mgr) {
    if (!mgr) return 0;

    DECODER_CATEGORY_BEGIN(MEM_CATEGORY_SESSION_MANAGER);

    size_t cleaned = 0;
    for (size_t i = 0; i < SESSION_HASH_TABLE_SIZE; i++) {
        ProtocolSession** pp = &mgr->buckets[i];
        while (*pp) {
            ProtocolSession* session = *pp;
            /* CLOSED 会话 (RST/双向 FIN 已标记) 或超时会话一并回收。
               CLOSING 会话不在此回收, 仍可能接收另一方向的尾部数据, 依赖超时。 */
            bool closed = (session->state == SESSION_STATE_CLOSED);
            if (closed || protocol_session_is_expired(session, mgr->session_timeout)) {
                *pp = session->next;
                protocol_session_destroy(session);
                mgr->session_count--;
                cleaned++;
            } else {
                // 活跃会话: 清理流中的过期事务
                ProtocolStream* stream = session->streams;
                while (stream) {
                    protocol_stream_cleanup_transactions(stream, mgr->session_timeout);
                    stream = stream->next;
                }
                pp = &session->next;
            }
        }
    }

    DECODER_CATEGORY_END();
    return cleaned;
}

// 设置超时
void session_manager_set_timeout(SessionManager* mgr, time_t timeout_seconds) {
    if (mgr) mgr->session_timeout = timeout_seconds;
}

// 获取活跃会话数
size_t session_manager_session_count(const SessionManager* mgr) {
    return mgr ? mgr->session_count : 0;
}

// 遍历所有活跃会话
// 注意: 遍历期间调用方须保证无其它线程并发修改 buckets (本抓包架构下,
// 抓包线程是会话表的唯一访问者, shm 快照也在抓包线程内按需触发, 故无竞争)。
void session_manager_foreach(const SessionManager* mgr,
                             SessionForeachFunc callback,
                             void* user_data) {
    if (!mgr || !callback) return;

    for (size_t i = 0; i < SESSION_HASH_TABLE_SIZE; i++) {
        const ProtocolSession* session = mgr->buckets[i];
        while (session) {
            callback(session, user_data);
            session = session->next;
        }
    }
}
