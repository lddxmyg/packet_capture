#include "packet_capture.h"
#include <string.h>

#ifdef _WIN32
#include <winsock2.h>
#pragma comment(lib, "ws2_32.lib")
#else
#include <arpa/inet.h>
#endif

// ============================================================
// IP/TCP/UDP 头部结构 (内部使用)
// ============================================================

typedef struct {
    uint8_t  ver_ihl;
    uint8_t  tos;
    uint16_t total_length;
    uint16_t identification;
    uint16_t flags_offset;
    uint8_t  ttl;
    uint8_t  protocol;
    uint16_t checksum;
    uint32_t src_ip;
    uint32_t dst_ip;
} IpHeader;

typedef struct {
    uint8_t  ver_tc_fl[4];    // version(4) + traffic class(8) + flow label(20)
    uint16_t payload_length;
    uint8_t  next_header;
    uint8_t  hop_limit;
    uint8_t  src_addr[16];
    uint8_t  dst_addr[16];
} Ip6Header;

typedef struct {
    uint16_t src_port;
    uint16_t dst_port;
    uint32_t seq_num;
    uint32_t ack_num;
    uint8_t  data_offset;
    uint8_t  flags;
    uint16_t window;
    uint16_t checksum;
    uint16_t urgent_ptr;
} TcpHeader;

typedef struct {
    uint16_t src_port;
    uint16_t dst_port;
    uint16_t length;
    uint16_t checksum;
} UdpHeader;

// 从16字节IPv6地址提取低32位 (用于session key兼容)
static uint32_t ipv6_to_u32(const uint8_t addr[16]) {
    return ((uint32_t)addr[12] << 24) | ((uint32_t)addr[13] << 16) |
           ((uint32_t)addr[14] << 8)  | (uint32_t)addr[15];
}

// 解析传输层 (TCP/UDP), 共用逻辑
static bool parse_transport(const uint8_t* raw_data, size_t raw_length,
                            size_t transport_offset, uint8_t protocol,
                            CapturedPacket* out) {
    out->ip_protocol = protocol;

    if (protocol == IP_PROTO_TCP) {
        if (transport_offset + 20 > raw_length) return false;
        const TcpHeader* tcp = (const TcpHeader*)(raw_data + transport_offset);

        out->src_port = ntohs(tcp->src_port);
        out->dst_port = ntohs(tcp->dst_port);
        out->tcp_flags = tcp->flags;

        uint8_t tcp_hdr_len = ((tcp->data_offset >> 4) & 0x0F) * 4;
        if (tcp_hdr_len < 20) return false;

        size_t payload_offset = transport_offset + tcp_hdr_len;
        if (payload_offset <= raw_length) {
            out->payload = raw_data + payload_offset;
            out->payload_length = raw_length - payload_offset;
        }
    } else if (protocol == IP_PROTO_UDP) {
        if (transport_offset + 8 > raw_length) return false;
        const UdpHeader* udp = (const UdpHeader*)(raw_data + transport_offset);

        out->src_port = ntohs(udp->src_port);
        out->dst_port = ntohs(udp->dst_port);

        size_t payload_offset = transport_offset + 8;
        if (payload_offset <= raw_length) {
            out->payload = raw_data + payload_offset;
            out->payload_length = raw_length - payload_offset;
        }
    } else {
        return false;
    }

    return true;
}

// ============================================================
// 以太网帧解析 (支持IPv4和IPv6)
// ============================================================

bool packet_parse_ethernet(const uint8_t* raw_data, size_t raw_length,
                           CapturedPacket* out_packet) {
    if (!raw_data || !out_packet || raw_length < ETHER_HEADER_LEN) {
        return false;
    }

    memset(out_packet, 0, sizeof(CapturedPacket));
    out_packet->raw_data = raw_data;
    out_packet->raw_length = raw_length;

    // 以太网头部: dst_mac(6) + src_mac(6) + EtherType(2)
    size_t offset = 12;
    uint16_t ether_type = (raw_data[offset] << 8) | raw_data[offset + 1];
    offset += 2;

    // 跳过VLAN标签
    if (ether_type == ETHER_TYPE_VLAN) {
        if (offset + 4 > raw_length) return false;
        ether_type = (raw_data[offset + 2] << 8) | raw_data[offset + 3];
        offset += 4;
    }

    if (ether_type == ETHER_TYPE_IP) {
        // IPv4
        if (offset + 20 > raw_length) return false;
        const IpHeader* ip = (const IpHeader*)(raw_data + offset);

        uint8_t ip_version = (ip->ver_ihl >> 4) & 0x0F;
        if (ip_version != 4) return false;

        uint8_t ip_hdr_len = (ip->ver_ihl & 0x0F) * 4;
        if (ip_hdr_len < 20 || offset + ip_hdr_len > raw_length) return false;

        out_packet->src_ip = ntohl(ip->src_ip);
        out_packet->dst_ip = ntohl(ip->dst_ip);
        out_packet->is_ipv6 = false;

        return parse_transport(raw_data, raw_length,
                               offset + ip_hdr_len, ip->protocol, out_packet);

    } else if (ether_type == ETHER_TYPE_IPV6) {
        // IPv6 固定头部 40 字节
        if (offset + 40 > raw_length) return false;
        const Ip6Header* ip6 = (const Ip6Header*)(raw_data + offset);

        uint8_t version = (ip6->ver_tc_fl[0] >> 4) & 0x0F;
        if (version != 6) return false;

        memcpy(out_packet->src_ip6, ip6->src_addr, 16);
        memcpy(out_packet->dst_ip6, ip6->dst_addr, 16);
        out_packet->src_ip = ipv6_to_u32(ip6->src_addr);
        out_packet->dst_ip = ipv6_to_u32(ip6->dst_addr);
        out_packet->is_ipv6 = true;

        // 跳过扩展头部, 定位上层 TCP/UDP
        uint8_t next_header = ip6->next_header;
        size_t transport_offset = offset + 40;

        // 跳过已知扩展头部 (长度字段单位不同, 需分别处理)
        while (transport_offset + 2 <= raw_length) {
            if (next_header == IP_PROTO_TCP || next_header == IP_PROTO_UDP) {
                break;
            }
            if (next_header == 0 || next_header == 43 ||
                next_header == 60) {
                // Hop-by-Hop(0)/Routing(43)/Dest(60): 长度以 8 字节为单位
                uint8_t ext_next = raw_data[transport_offset];
                uint8_t ext_len = raw_data[transport_offset + 1];
                next_header = ext_next;
                transport_offset += (size_t)(ext_len + 1) * 8;
            } else if (next_header == 44) {
                // Fragment(44): 固定 8 字节
                next_header = raw_data[transport_offset];
                transport_offset += 8;
            } else if (next_header == 51) {
                // AH(51): 长度以 4 字节为单位, 总长 = (len+2)*4
                uint8_t ext_next = raw_data[transport_offset];
                uint8_t ext_len = raw_data[transport_offset + 1];
                next_header = ext_next;
                transport_offset += (size_t)(ext_len + 2) * 4;
            } else {
                // ESP(50) 等无可链接上层头: 放弃本包解析
                return false;
            }

            // 越界保护: 扩展头把偏移推过包尾, 无上层头可解析
            if (transport_offset > raw_length) return false;
        }

        return parse_transport(raw_data, raw_length,
                               transport_offset, next_header, out_packet);
    }

    return false;
}
