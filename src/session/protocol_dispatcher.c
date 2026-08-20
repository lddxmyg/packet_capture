#include "protocol_dispatcher.h"
#include "decoder_internal.h"
#include "decoders/decoders.h"
#include "decoders/protocol/decoder_dns.h"
#include "decoders/protocol/decoder_http.h"
#include "decoders/protocol/decoder_ftp.h"
#include "decoders/protocol/decoder_ssh.h"
#include "decoders/protocol/decoder_telnet.h"
#include "decoders/protocol/decoder_smtp.h"
#include "decoders/protocol/decoder_dhcp.h"
#include "decoders/protocol/decoder_tftp.h"
#include "decoders/protocol/decoder_pop3.h"
#include "decoders/protocol/decoder_smb.h"
#include "decoders/protocol/decoder_imap.h"
#include "decoders/protocol/decoder_snmp.h"
#include "decoders/protocol/decoder_tls.h"
#include "decoders/protocol/decoder_rdp.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// 内置知名端口表
static const struct {
    uint16_t port;
    const char* name;
} g_well_known_ports[] = {
    {  20, "ftp-data" },
    {  21, "ftp"      },
    {  22, "ssh"      },
    {  23, "telnet"   },
    {  25, "smtp"     },
    {  53, "dns"      },
    {  67, "dhcp"     },
    {  68, "dhcp"     },
    {  69, "tftp"     },
    {  80, "http"     },
    { 110, "pop3"     },
    { 139, "smb"      },
    { 143, "imap"     },
    { 161, "snmp"     },
    { 162, "snmp"     },
    { 443, "tls"      },
    { 445, "smb"      },
    { 465, "smtp"     },
    { 993, "imap"     },
    { 995, "pop3"     },
    {3389, "rdp"      },
};

static const size_t g_well_known_count =
    sizeof(g_well_known_ports) / sizeof(g_well_known_ports[0]);

// ============================================================
// 创建/销毁
// ============================================================

ProtocolDispatcher* protocol_dispatcher_create(void) {
    ProtocolDispatcher* disp = (ProtocolDispatcher*)calloc(
        1, sizeof(ProtocolDispatcher));
    if (!disp) return NULL;

    disp->session_mgr = session_manager_create();
    if (!disp->session_mgr) {
        free(disp);
        return NULL;
    }

    return disp;
}

void protocol_dispatcher_destroy(ProtocolDispatcher* disp) {
    if (!disp) return;
    if (disp->session_mgr) {
        session_manager_destroy(disp->session_mgr);
    }
    free(disp);
}

// ============================================================
// 端口-协议注册
// ============================================================

bool protocol_dispatcher_register(ProtocolDispatcher* disp,
                                  uint16_t port,
                                  const char* protocol_name,
                                  DecoderFactoryFunc factory,
                                  GetTransactionIdFunc get_txn_id) {
    if (!disp || !protocol_name || !factory) return false;
    if (disp->mapping_count >= MAX_PORT_MAPPINGS) return false;

    PortMapping* m = &disp->mappings[disp->mapping_count];
    m->port = port;
    m->protocol_name = protocol_name;
    m->factory = factory;
    m->get_txn_id = get_txn_id;
    disp->mapping_count++;

    // 注册到SessionManager (去重: 同名协议只注册一次)
    session_manager_register_protocol(disp->session_mgr,
                                      protocol_name, factory,
                                      get_txn_id,
                                      disp->on_txn_complete,
                                      disp->txn_user_data);
    return true;
}

// 注册所有内置协议
void protocol_dispatcher_register_defaults(ProtocolDispatcher* disp) {
    if (!disp) return;

    // DNS (有事务ID支持)
    protocol_dispatcher_register(disp, 53, "dns",
                                 dns_decoder_create,
                                 dns_get_transaction_id);

    // HTTP
    protocol_dispatcher_register(disp, 80, "http",
                                 http_decoder_create, NULL);

    // FTP
    protocol_dispatcher_register(disp, 21, "ftp",
                                 ftp_decoder_create, NULL);
    protocol_dispatcher_register(disp, 20, "ftp",
                                 ftp_decoder_create, NULL);

    // SSH
    protocol_dispatcher_register(disp, 22, "ssh",
                                 ssh_decoder_create, NULL);

    // Telnet
    protocol_dispatcher_register(disp, 23, "telnet",
                                 telnet_decoder_create, NULL);

    // SMTP
    protocol_dispatcher_register(disp, 25, "smtp",
                                 smtp_decoder_create, NULL);
    protocol_dispatcher_register(disp, 465, "smtp",
                                 smtp_decoder_create, NULL);

    // DHCP
    protocol_dispatcher_register(disp, 67, "dhcp",
                                 dhcp_decoder_create, NULL);
    protocol_dispatcher_register(disp, 68, "dhcp",
                                 dhcp_decoder_create, NULL);

    // TFTP
    protocol_dispatcher_register(disp, 69, "tftp",
                                 tftp_decoder_create, NULL);

    // POP3
    protocol_dispatcher_register(disp, 110, "pop3",
                                 pop3_decoder_create, NULL);
    protocol_dispatcher_register(disp, 995, "pop3",
                                 pop3_decoder_create, NULL);

    // SMB
    protocol_dispatcher_register(disp, 139, "smb",
                                 smb_decoder_create, NULL);
    protocol_dispatcher_register(disp, 445, "smb",
                                 smb_decoder_create, NULL);

    // IMAP
    protocol_dispatcher_register(disp, 143, "imap",
                                 imap_decoder_create, NULL);
    protocol_dispatcher_register(disp, 993, "imap",
                                 imap_decoder_create, NULL);

    // SNMP
    protocol_dispatcher_register(disp, 161, "snmp",
                                 snmp_decoder_create, NULL);
    protocol_dispatcher_register(disp, 162, "snmp",
                                 snmp_decoder_create, NULL);

    // TLS/HTTPS
    protocol_dispatcher_register(disp, 443, "tls",
                                 tls_decoder_create, NULL);

    // RDP
    protocol_dispatcher_register(disp, 3389, "rdp",
                                 rdp_decoder_create, NULL);
}

// ============================================================
// 事务回调
// ============================================================

void protocol_dispatcher_set_txn_callback(ProtocolDispatcher* disp,
                                          OnTransactionCompleteFunc callback,
                                          void* user_data) {
    if (!disp) return;
    disp->on_txn_complete = callback;
    disp->txn_user_data = user_data;
}

// ============================================================
// 端口查找
// ============================================================

const char* protocol_dispatcher_lookup(const ProtocolDispatcher* disp,
                                       uint16_t port) {
    if (!disp) return NULL;

    // 先查用户注册的映射
    for (size_t i = 0; i < disp->mapping_count; i++) {
        if (disp->mappings[i].port == port) {
            return disp->mappings[i].protocol_name;
        }
    }
    return NULL;
}

// ============================================================
// 核心分发逻辑
// ============================================================

const char* protocol_dispatcher_dispatch(ProtocolDispatcher* disp,
                                         const CapturedPacket* packet) {
    if (!disp || !packet) return NULL;

    // 允许FIN/RST包通过 (即使无载荷，用于会话老化)
    bool is_fin_rst = (packet->ip_protocol == IP_PROTO_TCP) &&
                      (packet->tcp_flags & (TCP_FLAG_FIN | TCP_FLAG_RST));
    if (!is_fin_rst && (!packet->payload || packet->payload_length == 0)) {
        return NULL;
    }

    // 先按目的端口查找
    const char* protocol = protocol_dispatcher_lookup(disp, packet->dst_port);

    // 如果目的端口未匹配, 尝试源端口 (响应包场景)
    if (!protocol) {
        protocol = protocol_dispatcher_lookup(disp, packet->src_port);
    }

    if (!protocol) {
        disp->unknown_count++;
        return NULL;
    }

    // 构建PacketInfo并送入SessionManager
    PacketInfo pkt_info;
    memset(&pkt_info, 0, sizeof(pkt_info));
    pkt_info.src_ip = packet->src_ip;
    pkt_info.dst_ip = packet->dst_ip;
    pkt_info.src_port = packet->src_port;
    pkt_info.dst_port = packet->dst_port;
    pkt_info.transport_protocol = packet->ip_protocol;
    pkt_info.tcp_flags = packet->tcp_flags;
    pkt_info.app_protocol = protocol;
    pkt_info.payload = packet->payload;
    pkt_info.payload_length = packet->payload_length;
    // TCP是流式协议，数据可能跨包；UDP每个包独立完整
    pkt_info.is_final = (packet->ip_protocol != IP_PROTO_TCP);

    session_manager_process_packet(disp->session_mgr, &pkt_info);
    disp->dispatched_count++;

    return protocol;
}

// 扩展分发: 额外返回是否为新会话
const char* protocol_dispatcher_dispatch_ex(ProtocolDispatcher* disp,
                                            const CapturedPacket* packet,
                                            bool* is_new_session) {
    if (is_new_session) *is_new_session = false;

    if (!disp || !packet) return NULL;

    bool is_fin_rst = (packet->ip_protocol == IP_PROTO_TCP) &&
                      (packet->tcp_flags & (TCP_FLAG_FIN | TCP_FLAG_RST));
    if (!is_fin_rst && (!packet->payload || packet->payload_length == 0)) {
        return NULL;
    }

    const char* protocol = protocol_dispatcher_lookup(disp, packet->dst_port);
    if (!protocol) {
        protocol = protocol_dispatcher_lookup(disp, packet->src_port);
    }

    if (!protocol) {
        disp->unknown_count++;
        return NULL;
    }

    // 在process之前查找会话是否已存在 -- 已移除: 原实现单独 find_session 拿
    // 裸指针 existing, 再 process_packet 后无锁访问 existing->is_new, 与定时器
    // 线程的 cleanup 并发时会 use-after-free。现在改由 process_packet_ex 在
    // 会话锁内一并判定 is_new 返回, 不让裸指针外泄。

    PacketInfo pkt_info;
    memset(&pkt_info, 0, sizeof(pkt_info));
    pkt_info.src_ip = packet->src_ip;
    pkt_info.dst_ip = packet->dst_ip;
    pkt_info.src_port = packet->src_port;
    pkt_info.dst_port = packet->dst_port;
    pkt_info.transport_protocol = packet->ip_protocol;
    pkt_info.tcp_flags = packet->tcp_flags;
    pkt_info.app_protocol = protocol;
    pkt_info.payload = packet->payload;
    pkt_info.payload_length = packet->payload_length;
    pkt_info.is_final = (packet->ip_protocol != IP_PROTO_TCP);

    session_manager_process_packet_ex(disp->session_mgr, &pkt_info,
                                      is_new_session);
    disp->dispatched_count++;

    return protocol;
}

// 便捷回调函数
void protocol_dispatcher_packet_callback(const CapturedPacket* packet,
                                         void* user_data) {
    ProtocolDispatcher* disp = (ProtocolDispatcher*)user_data;
    protocol_dispatcher_dispatch(disp, packet);
}

// 清理超时会话
size_t protocol_dispatcher_cleanup(ProtocolDispatcher* disp) {
    if (!disp || !disp->session_mgr) return 0;
    return session_manager_cleanup(disp->session_mgr);
}

// 获取内部SessionManager
SessionManager* protocol_dispatcher_get_session_manager(
    ProtocolDispatcher* disp) {
    return disp ? disp->session_mgr : NULL;
}
