#include "packet_capture.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#endif

#include <pcap.h>

// 抓包引擎内部结构
struct PacketCapture {
    pcap_t* handle;
    PacketCallbackFunc callback;
    void* user_data;
    CaptureIdleFunc idle_callback;
    void* idle_user_data;
    CaptureStats stats;
    volatile bool running;
    char errbuf[PCAP_ERRBUF_SIZE];
};

// ============================================================
// 抓包引擎实现
// ============================================================

PacketCapture* packet_capture_create(void) {
    PacketCapture* cap = (PacketCapture*)calloc(1, sizeof(PacketCapture));
    return cap;
}

void packet_capture_destroy(PacketCapture* cap) {
    if (!cap) return;
    if (cap->handle) {
        pcap_close(cap->handle);
    }
    free(cap);
}

int packet_capture_list_interfaces(NetworkInterface* interfaces,
                                   int max_count) {
    pcap_if_t* alldevs = NULL;
    char errbuf[PCAP_ERRBUF_SIZE];

    if (pcap_findalldevs(&alldevs, errbuf) == -1) {
        fprintf(stderr, "pcap_findalldevs failed: %s\n", errbuf);
        return -1;
    }

    int count = 0;
    for (pcap_if_t* d = alldevs; d && count < max_count; d = d->next) {
        NetworkInterface* iface = &interfaces[count];
        memset(iface, 0, sizeof(NetworkInterface));

        strncpy(iface->name, d->name, sizeof(iface->name) - 1);
        if (d->description) {
            strncpy(iface->description, d->description,
                    sizeof(iface->description) - 1);
        }

        // 提取IPv4地址
        for (pcap_addr_t* a = d->addresses; a; a = a->next) {
            if (a->addr && a->addr->sa_family == AF_INET) {
                struct sockaddr_in* sin = (struct sockaddr_in*)a->addr;
                iface->ip_addr = sin->sin_addr.s_addr;
                break;
            }
        }
        count++;
    }

    pcap_freealldevs(alldevs);
    return count;
}

bool packet_capture_open(PacketCapture* cap, const char* device_name,
                         bool promiscuous) {
    if (!cap || !device_name) return false;

    cap->handle = pcap_open_live(device_name,
                                 65535,    // snaplen
                                 promiscuous ? 1 : 0,  // 混杂模式
                                 1000,     // 超时 1000ms
                                 cap->errbuf);
    if (!cap->handle) {
        fprintf(stderr, "pcap_open_live failed: %s\n", cap->errbuf);
        return false;
    }

    // 确认是以太网链路
    if (pcap_datalink(cap->handle) != DLT_EN10MB) {
        fprintf(stderr, "Device does not provide Ethernet headers\n");
        pcap_close(cap->handle);
        cap->handle = NULL;
        return false;
    }

    return true;
}

bool packet_capture_open_file(PacketCapture* cap, const char* file_path) {
    if (!cap || !file_path) return false;

    cap->handle = pcap_open_offline(file_path, cap->errbuf);
    if (!cap->handle) {
        fprintf(stderr, "pcap_open_offline failed: %s\n", cap->errbuf);
        return false;
    }

    return true;
}

bool packet_capture_set_filter(PacketCapture* cap, const char* filter_expr) {
    if (!cap || !cap->handle || !filter_expr) return false;

    struct bpf_program fp;
    if (pcap_compile(cap->handle, &fp, filter_expr, 1,
                     PCAP_NETMASK_UNKNOWN) == -1) {
        fprintf(stderr, "pcap_compile failed: %s\n",
                pcap_geterr(cap->handle));
        return false;
    }

    if (pcap_setfilter(cap->handle, &fp) == -1) {
        fprintf(stderr, "pcap_setfilter failed: %s\n",
                pcap_geterr(cap->handle));
        pcap_freecode(&fp);
        return false;
    }

    pcap_freecode(&fp);
    return true;
}

void packet_capture_set_callback(PacketCapture* cap,
                                 PacketCallbackFunc callback,
                                 void* user_data) {
    if (!cap) return;
    cap->callback = callback;
    cap->user_data = user_data;
}

void packet_capture_set_idle_callback(PacketCapture* cap,
                                      CaptureIdleFunc callback,
                                      void* user_data) {
    if (!cap) return;
    cap->idle_callback = callback;
    cap->idle_user_data = user_data;
}

// 轮询 pcap 统计, 填充 packets_dropped
// pcap_stats 仅在实时抓包下有效 (离线文件返回 -1)。驱动返回的 ps_drop/ps_ifdrop
// 为自打开以来的累计值, 但个别驱动会重置; 用"只增不减"记录已见的累计最大值。
static void update_drop_stats(PacketCapture* cap) {
    if (!cap || !cap->handle) return;

    struct pcap_stat ps;
    if (pcap_stats(cap->handle, &ps) != 0) return;

    uint64_t drop = (uint64_t)ps.ps_drop;
    if (ps.ps_ifdrop > 0) drop += (uint64_t)ps.ps_ifdrop;

    if (drop > cap->stats.packets_dropped) {
        cap->stats.packets_dropped = drop;
    }
}

// pcap回调 (内部使用)
static void pcap_packet_handler(u_char* user,
                                const struct pcap_pkthdr* header,
                                const u_char* data) {
    PacketCapture* cap = (PacketCapture*)user;
    if (!cap->running) return;

    cap->stats.packets_received++;
    cap->stats.bytes_received += header->caplen;

    // 解析以太网帧 (调用 packet_parser.c 中的实现)
    CapturedPacket packet;
    if (!packet_parse_ethernet(data, header->caplen, &packet)) {
        cap->stats.other_packets++;
        return;
    }

    // 设置时间戳
    packet.timestamp_us = (uint64_t)header->ts.tv_sec * 1000000ULL +
                          (uint64_t)header->ts.tv_usec;

    // 统计
    if (packet.ip_protocol == IP_PROTO_TCP) {
        cap->stats.tcp_packets++;
    } else if (packet.ip_protocol == IP_PROTO_UDP) {
        cap->stats.udp_packets++;
    }

    // 调用用户回调
    // 传递有载荷的包，或TCP FIN/RST包 (用于会话老化)
    if (cap->callback) {
        if (packet.payload_length > 0 ||
            (packet.ip_protocol == IP_PROTO_TCP &&
             (packet.tcp_flags & (TCP_FLAG_FIN | TCP_FLAG_RST)))) {
            cap->callback(&packet, cap->user_data);
        }
    }
}

bool packet_capture_start(PacketCapture* cap, int max_packets) {
    if (!cap || !cap->handle) return false;

    cap->running = true;

    /* 用 pcap_next_ex 循环代替 pcap_loop: open_live 已设 1000ms 读超时,
       无流量时每秒返回 0(超时), 使主循环能定期醒来服务 shell 的按需快照
       请求 (idle 回调), 全程单线程访问会话表, 无并发竞争。 */
    int processed = 0;
    int ret = 1;
    while (cap->running) {
        struct pcap_pkthdr* hdr;
        const u_char* data;
        ret = pcap_next_ex(cap->handle, &hdr, &data);

        if (ret > 0) {
            /* 收到一个包 */
            pcap_packet_handler((u_char*)cap, hdr, data);
            processed++;
            if (max_packets > 0 && processed >= max_packets) break;
        } else if (ret == 0) {
            /* 读超时, 无数据包 */
        } else {
            /* ret < 0: 出错或 breakloop (PCAP_ERROR_BREAK) */
            break;
        }

        /* 轮询 pcap 丢包统计 (Npcap 驱动累计值) */
        update_drop_stats(cap);

        /* 每轮迭代服务空闲回调 (按需快照等), 在抓包线程内, 无并发 */
        if (cap->idle_callback) {
            cap->idle_callback(cap->idle_user_data);
        }
    }

    cap->running = false;
    return (ret >= 0 || ret == PCAP_ERROR_BREAK);
}

void packet_capture_stop(PacketCapture* cap) {
    if (!cap) return;
    cap->running = false;
    if (cap->handle) {
        pcap_breakloop(cap->handle);
    }
}

void packet_capture_get_stats(const PacketCapture* cap, CaptureStats* stats) {
    if (!cap || !stats) return;
    *stats = cap->stats;
}
