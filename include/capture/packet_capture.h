#ifndef PACKET_CAPTURE_H
#define PACKET_CAPTURE_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// 以太网头部长度
#define ETHER_HEADER_LEN 14
#define ETHER_TYPE_IP    0x0800
#define ETHER_TYPE_IPV6  0x86DD
#define ETHER_TYPE_VLAN  0x8100

// IP协议号
#define IP_PROTO_TCP  6
#define IP_PROTO_UDP  17

// TCP标志位
#define TCP_FLAG_FIN  0x01
#define TCP_FLAG_SYN  0x02
#define TCP_FLAG_RST  0x04
#define TCP_FLAG_PSH  0x08
#define TCP_FLAG_ACK  0x10
#define TCP_FLAG_URG  0x20

// 解析后的数据包信息
typedef struct {
    // 网络层
    uint32_t src_ip;              // IPv4地址, 或IPv6地址低32位
    uint32_t dst_ip;
    uint8_t  src_ip6[16];         // 完整IPv6地址 (仅is_ipv6时有效)
    uint8_t  dst_ip6[16];
    bool     is_ipv6;             // 是否为IPv6

    // 传输层
    uint16_t src_port;
    uint16_t dst_port;
    uint8_t  ip_protocol;         // TCP=6, UDP=17
    uint8_t  tcp_flags;           // TCP标志位 (仅TCP有效)

    // 应用层载荷
    const uint8_t* payload;
    size_t payload_length;

    // 原始包信息
    const uint8_t* raw_data;
    size_t raw_length;
    uint64_t timestamp_us;        // 微秒时间戳
} CapturedPacket;

// 数据包回调函数
typedef void (*PacketCallbackFunc)(const CapturedPacket* packet, void* user_data);

// 网卡信息
typedef struct {
    char name[256];           // 设备名
    char description[256];    // 描述
    uint32_t ip_addr;         // IPv4地址 (网络字节序)
} NetworkInterface;

// 抓包引擎 (前向声明, 内部使用pcap_t)
typedef struct PacketCapture PacketCapture;

// 创建抓包引擎
PacketCapture* packet_capture_create(void);

// 销毁抓包引擎
void packet_capture_destroy(PacketCapture* cap);

// 枚举网卡, 返回网卡数量, interfaces数组由调用者提供
int packet_capture_list_interfaces(NetworkInterface* interfaces,
                                   int max_count);

// 打开网卡 (实时抓包)
// promiscuous: 是否启用混杂模式
bool packet_capture_open(PacketCapture* cap, const char* device_name,
                         bool promiscuous);

// 打开pcap文件 (离线分析)
bool packet_capture_open_file(PacketCapture* cap, const char* file_path);

// 设置BPF过滤器 (如 "tcp or udp")
bool packet_capture_set_filter(PacketCapture* cap, const char* filter_expr);

// 设置数据包回调
void packet_capture_set_callback(PacketCapture* cap,
                                 PacketCallbackFunc callback,
                                 void* user_data);

// 空闲回调: 主循环(pcap_next_ex)每轮迭代调用一次 (无论是否抓到包)。
// 用于在抓包线程内做按需工作 (如响应 shell 的快照拉取请求), 避免后台线程
// 并发访问会话表。回调应轻量、非阻塞。
typedef void (*CaptureIdleFunc)(void* user_data);
void packet_capture_set_idle_callback(PacketCapture* cap,
                                      CaptureIdleFunc callback,
                                      void* user_data);

// 开始抓包 (阻塞, 直到调用stop或达到max_packets)
// max_packets=0 表示无限抓取
bool packet_capture_start(PacketCapture* cap, int max_packets);

// 停止抓包 (可从其他线程调用)
void packet_capture_stop(PacketCapture* cap);

// 获取统计信息
typedef struct {
    uint64_t packets_received;
    uint64_t packets_dropped;
    uint64_t bytes_received;
    uint64_t tcp_packets;
    uint64_t udp_packets;
    uint64_t other_packets;
} CaptureStats;

void packet_capture_get_stats(const PacketCapture* cap, CaptureStats* stats);

// ============================================================
// 协议解析辅助函数 (从原始以太网帧解析出CapturedPacket)
// ============================================================

// 解析以太网帧, 提取IP/TCP/UDP信息
// 成功返回true, 非IP或解析失败返回false
bool packet_parse_ethernet(const uint8_t* raw_data, size_t raw_length,
                           CapturedPacket* out_packet);

#ifdef __cplusplus
}
#endif

#endif /* PACKET_CAPTURE_H */
