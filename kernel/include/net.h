#ifndef NYX_NET_H
#define NYX_NET_H

#include <stdint.h>
#include <stddef.h>

typedef struct net_stats {
    uint64_t tx_total;
    uint64_t rx_total;
    uint64_t arp_tx;
    uint64_t arp_rx;
    uint64_t icmp_tx;
    uint64_t icmp_rx;
    uint64_t udp_tx;
    uint64_t udp_rx;
    uint64_t tcp_tx;
    uint64_t tcp_rx;
} net_stats_t;

/* Initializes Intel E1000 (8086:100E) + Ethernet/ARP/IPv4/ICMP/UDP/DNS/TCP stack. */
int net_init(void);
void net_set_ghost_hw(int ghost_on);
int net_is_ghost_hw_disabled(void);

int net_is_up(void);
void net_get_mac(uint8_t out[6]);
uint32_t net_get_ip(void);
uint32_t net_get_gateway(void);
uint32_t net_get_netmask(void);
uint32_t net_get_dns(void);
uint64_t net_get_tx_packets(void);
uint64_t net_get_rx_packets(void);
void net_get_stats(net_stats_t *out);

/* ICMP Echo Request/Reply */
int net_ping(uint32_t ip_host_order, uint64_t *out_rtt_ticks);

/* Lightweight UDP send/poll (CAP_NET gated) */
int net_udp_send(uint32_t dst_ip_host, uint16_t src_port, uint16_t dst_port,
                 const void *data, size_t len);
int net_udp_poll(uint16_t listen_port, void *out_buf, size_t max_len,
                 size_t *out_len, uint32_t timeout_ticks);

/* Minimal DNS A-record resolver via 10.0.2.3:53 (CAP_NET gated) */
int net_dns_resolve(const char *domain, uint32_t *out_ip_host);

/* Minimal single-connection TCP client (CAP_NET gated) */
int net_tcp_connect(uint32_t ip_host, uint16_t port, uint32_t timeout_ticks);
int net_tcp_send(const void *data, size_t len);
int net_tcp_recv(void *out_buf, size_t max_len, uint32_t timeout_ticks);
void net_tcp_close(void);

/* Parses dotted-quad IPv4 string into host-order uint32_t. */
int net_parse_ipv4(const char *str, uint32_t *out_ip);

#endif /* NYX_NET_H */
