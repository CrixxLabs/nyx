#include "net.h"
#include "pci.h"
#include "pmm.h"
#include "vmm.h"
#include "idt.h"
#include "caps.h"
#include "privacy.h"
#include "serial.h"
#include "sched.h"

extern void *memcpy(void *restrict dest, const void *restrict src, size_t n);
extern void *memset(void *s, int c, size_t n);

/* Intel E1000 PCI ID & MMIO virtual mapping window */
#define E1000_VENDOR_ID   0x8086
#define E1000_DEVICE_ID   0x100E
#define E1000_MMIO_VIRT   0xffffffff94000000ULL
#define E1000_MMIO_PAGES  32 /* 128 KiB register space */

/* E1000 registers */
#define REG_CTRL          0x0000
#define REG_STATUS        0x0008
#define REG_EERD          0x0014
#define REG_IMC           0x00D8
#define REG_RCTL          0x0100
#define REG_TCTL          0x0400
#define REG_TIPG          0x0410
#define REG_RDBAL         0x2800
#define REG_RDBAH         0x2804
#define REG_RDLEN         0x2808
#define REG_RDH           0x2810
#define REG_RDT           0x2818
#define REG_TDBAL         0x3800
#define REG_TDBAH         0x3804
#define REG_TDLEN         0x3808
#define REG_TDH           0x3810
#define REG_TDT           0x3818
#define REG_MTA           0x5200
#define REG_RAL0          0x5400
#define REG_RAH0          0x5404

#define CTRL_SLU          (1U << 6)
#define CTRL_RST          (1U << 26)
#define RCTL_EN           (1U << 1)
#define RCTL_BAM          (1U << 15)
#define RCTL_SECRC        (1U << 26)
#define TCTL_EN           (1U << 1)
#define TCTL_PSP          (1U << 3)
#define TCTL_CT_SHIFT     4
#define TCTL_COLD_SHIFT   12

#define E1000_RX_COUNT    32
#define E1000_TX_COUNT    8
#define E1000_BUF_SIZE    2048

typedef struct {
    uint64_t addr;
    uint16_t length;
    uint16_t checksum;
    uint8_t  status;
    uint8_t  errors;
    uint16_t special;
} __attribute__((packed)) e1000_rx_desc_t;

typedef struct {
    uint64_t addr;
    uint16_t length;
    uint8_t  cso;
    uint8_t  cmd;
    uint8_t  status;
    uint8_t  css;
    uint16_t special;
} __attribute__((packed)) e1000_tx_desc_t;

/* Network protocol headers */
#define ETH_TYPE_ARP      0x0806
#define ETH_TYPE_IPV4     0x0800
#define IP_PROTO_ICMP     1
#define IP_PROTO_TCP      6
#define IP_PROTO_UDP      17

#define TCP_FIN           0x01
#define TCP_SYN           0x02
#define TCP_RST           0x04
#define TCP_PSH           0x08
#define TCP_ACK           0x10

typedef struct {
    uint8_t  dst[6];
    uint8_t  src[6];
    uint16_t ethertype;
} __attribute__((packed)) eth_hdr_t;

typedef struct {
    uint16_t htype;
    uint16_t ptype;
    uint8_t  hlen;
    uint8_t  plen;
    uint16_t oper;
    uint8_t  sha[6];
    uint32_t spa;
    uint8_t  tha[6];
    uint32_t tpa;
} __attribute__((packed)) arp_pkt_t;

typedef struct {
    uint8_t  ver_ihl;
    uint8_t  tos;
    uint16_t total_len;
    uint16_t id;
    uint16_t flags_frag;
    uint8_t  ttl;
    uint8_t  proto;
    uint16_t checksum;
    uint32_t src_ip;
    uint32_t dst_ip;
} __attribute__((packed)) ipv4_hdr_t;

typedef struct {
    uint8_t  type;
    uint8_t  code;
    uint16_t checksum;
    uint16_t id;
    uint16_t seq;
} __attribute__((packed)) icmp_hdr_t;

typedef struct {
    uint16_t src_port;
    uint16_t dst_port;
    uint16_t length;
    uint16_t checksum;
} __attribute__((packed)) udp_hdr_t;

typedef struct {
    uint16_t src_port;
    uint16_t dst_port;
    uint32_t seq;
    uint32_t ack;
    uint8_t  data_off;
    uint8_t  flags;
    uint16_t window;
    uint16_t checksum;
    uint16_t urgent;
} __attribute__((packed)) tcp_hdr_t;

typedef struct {
    uint32_t src_ip;
    uint32_t dst_ip;
    uint8_t  zero;
    uint8_t  proto;
    uint16_t tcp_len;
} __attribute__((packed)) tcp_pseudo_hdr_t;

typedef struct {
    uint16_t id;
    uint16_t flags;
    uint16_t qdcount;
    uint16_t ancount;
    uint16_t nscount;
    uint16_t arcount;
} __attribute__((packed)) dns_hdr_t;

/* QEMU SLIRP default static network config (host order) */
#define NYX_IP_ADDR       0x0A00020FU /* 10.0.2.15 */
#define NYX_GATEWAY_IP    0x0A000202U /* 10.0.2.2  */
#define NYX_NETMASK       0xFFFFFF00U /* 255.255.255.0 */
#define NYX_DNS_IP        0x0A000203U /* 10.0.2.3  */

#define ARP_CACHE_SIZE    8
#define TCP_RX_BUF_SIZE   8192
#define TCP_MSS           1200

typedef struct {
    int      valid;
    uint32_t ip_be;
    uint8_t  mac[6];
} arp_entry_t;

typedef enum {
    TCP_CLOSED = 0,
    TCP_SYN_SENT,
    TCP_ESTABLISHED,
    TCP_CLOSE_WAIT,
    TCP_FIN_WAIT,
    TCP_RESET
} tcp_state_t;

typedef struct {
    tcp_state_t state;
    uint32_t    remote_ip_host;
    uint16_t    remote_port;
    uint16_t    local_port;
    uint8_t     remote_mac[6];
    uint32_t    seq_num;
    uint32_t    ack_num;
    uint32_t    peer_acked;
    uint8_t     rx_buf[TCP_RX_BUF_SIZE];
    size_t      rx_head;
    size_t      rx_tail;
    int         peer_fin;
} tcp_conn_t;

static volatile uint8_t *g_mmio      = NULL;
static const pci_device_t *g_e1000_dev = NULL;
static int               g_net_up    = 0;
static int               g_ghost_hw  = 0;
static uint8_t           g_mac[6];

static e1000_rx_desc_t  *g_rx_descs  = NULL;
static uint8_t          *g_rx_bufs[E1000_RX_COUNT];
static uint32_t          g_rx_cur    = 0;

static e1000_tx_desc_t  *g_tx_descs  = NULL;
static uint8_t          *g_tx_bufs[E1000_TX_COUNT];
static uint32_t          g_tx_cur    = 0;

static arp_entry_t       g_arp_cache[ARP_CACHE_SIZE];
static net_stats_t       g_stats;
static uint16_t          g_icmp_seq  = 1;
static uint16_t          g_next_ephemeral_port = 50000;

/* Single-slot UDP capture context (DNS) */
static uint16_t          g_udp_wait_port = 0;
static uint8_t          *g_udp_wait_buf  = NULL;
static size_t            g_udp_wait_max  = 0;
static size_t            g_udp_wait_len  = 0;
static int               g_udp_wait_got  = 0;

/* Single-connection TCP state machine */
static tcp_conn_t        g_tcp;

static inline uint16_t bswap16(uint16_t v) {
    return (uint16_t)((v >> 8) | (v << 8));
}

static inline uint32_t bswap32(uint32_t v) {
    return ((v & 0x000000FFU) << 24) |
           ((v & 0x0000FF00U) << 8)  |
           ((v & 0x00FF0000U) >> 8)  |
           ((v & 0xFF000000U) >> 24);
}

static inline uint16_t htons(uint16_t v) { return bswap16(v); }
static inline uint16_t ntohs(uint16_t v) { return bswap16(v); }
static inline uint32_t htonl(uint32_t v) { return bswap32(v); }
static inline uint32_t ntohl(uint32_t v) { return bswap32(v); }

static inline uint32_t mmio_read(uint32_t reg) {
    return *(volatile uint32_t *)(g_mmio + reg);
}

static inline void mmio_write(uint32_t reg, uint32_t val) {
    *(volatile uint32_t *)(g_mmio + reg) = val;
}

static uint32_t checksum_acc(uint32_t sum, const void *data, size_t len) {
    const uint8_t *b = (const uint8_t *)data;
    while (len > 1) {
        sum += (uint32_t)(((uint16_t)b[0] << 8) | b[1]);
        b += 2;
        len -= 2;
    }
    if (len == 1) {
        sum += (uint32_t)((uint16_t)b[0] << 8);
    }
    return sum;
}

static uint16_t checksum_fin(uint32_t sum) {
    while (sum >> 16) {
        sum = (sum & 0xFFFFU) + (sum >> 16);
    }
    return htons((uint16_t)~sum);
}

static uint16_t ip_checksum(const void *data, size_t len) {
    return checksum_fin(checksum_acc(0, data, len));
}

static uint16_t tcp_checksum(uint32_t src_ip_be, uint32_t dst_ip_be,
                             const void *tcp_seg, size_t tcp_len) {
    tcp_pseudo_hdr_t pseudo;
    pseudo.src_ip  = src_ip_be;
    pseudo.dst_ip  = dst_ip_be;
    pseudo.zero    = 0;
    pseudo.proto   = IP_PROTO_TCP;
    pseudo.tcp_len = htons((uint16_t)tcp_len);

    uint32_t sum = checksum_acc(0, &pseudo, sizeof(pseudo));
    sum = checksum_acc(sum, tcp_seg, tcp_len);
    return checksum_fin(sum);
}

static int e1000_eeprom_read(uint8_t addr, uint16_t *out) {
    mmio_write(REG_EERD, 1U | ((uint32_t)addr << 8));
    for (uint32_t i = 0; i < 100000; i++) {
        uint32_t v = mmio_read(REG_EERD);
        if (v & (1U << 4)) {
            *out = (uint16_t)((v >> 16) & 0xFFFF);
            return 0;
        }
    }
    return -1;
}

static void e1000_read_mac(void) {
    uint16_t w0 = 0, w1 = 0, w2 = 0;
    if (e1000_eeprom_read(0, &w0) == 0 &&
        e1000_eeprom_read(1, &w1) == 0 &&
        e1000_eeprom_read(2, &w2) == 0) {
        g_mac[0] = (uint8_t)(w0 & 0xFF);
        g_mac[1] = (uint8_t)(w0 >> 8);
        g_mac[2] = (uint8_t)(w1 & 0xFF);
        g_mac[3] = (uint8_t)(w1 >> 8);
        g_mac[4] = (uint8_t)(w2 & 0xFF);
        g_mac[5] = (uint8_t)(w2 >> 8);
        return;
    }

    uint32_t ral = mmio_read(REG_RAL0);
    uint32_t rah = mmio_read(REG_RAH0);
    g_mac[0] = (uint8_t)(ral & 0xFF);
    g_mac[1] = (uint8_t)((ral >> 8) & 0xFF);
    g_mac[2] = (uint8_t)((ral >> 16) & 0xFF);
    g_mac[3] = (uint8_t)((ral >> 24) & 0xFF);
    g_mac[4] = (uint8_t)(rah & 0xFF);
    g_mac[5] = (uint8_t)((rah >> 8) & 0xFF);
}

static int e1000_send_raw(const void *frame, size_t len) {
    /* Layer 3 Ghost Mode: hardware driver TX kill-switch */
    if (ghost_mode_enabled() || g_ghost_hw) {
        ghost_record_drop();
        serial_print("[DENY] ghost_mode=ON e1000_send_raw dropped frame\n");
        return -1;
    }
    if (!g_net_up || !frame || len == 0 || len > E1000_BUF_SIZE) {
        return -1;
    }

    e1000_tx_desc_t *desc = &g_tx_descs[g_tx_cur];
    memcpy(g_tx_bufs[g_tx_cur], frame, len);
    desc->length = (uint16_t)len;
    desc->cmd    = (1u << 0) | (1u << 1) | (1u << 3); /* EOP | IFCS | RS */
    desc->status = 0;

    uint32_t old = g_tx_cur;
    g_tx_cur = (g_tx_cur + 1) % E1000_TX_COUNT;
    mmio_write(REG_TDT, g_tx_cur);

    for (uint32_t i = 0; i < 1000000; i++) {
        if (g_tx_descs[old].status & 0x01) {
            g_stats.tx_total++;
            return 0;
        }
    }
    return -1;
}

static void arp_cache_put(uint32_t ip_be, const uint8_t mac[6]) {
    for (int i = 0; i < ARP_CACHE_SIZE; i++) {
        if (g_arp_cache[i].valid && g_arp_cache[i].ip_be == ip_be) {
            memcpy(g_arp_cache[i].mac, mac, 6);
            return;
        }
    }
    for (int i = 0; i < ARP_CACHE_SIZE; i++) {
        if (!g_arp_cache[i].valid) {
            g_arp_cache[i].valid = 1;
            g_arp_cache[i].ip_be = ip_be;
            memcpy(g_arp_cache[i].mac, mac, 6);
            return;
        }
    }
    g_arp_cache[0].valid = 1;
    g_arp_cache[0].ip_be = ip_be;
    memcpy(g_arp_cache[0].mac, mac, 6);
}

static int arp_cache_get(uint32_t ip_be, uint8_t out_mac[6]) {
    for (int i = 0; i < ARP_CACHE_SIZE; i++) {
        if (g_arp_cache[i].valid && g_arp_cache[i].ip_be == ip_be) {
            memcpy(out_mac, g_arp_cache[i].mac, 6);
            return 0;
        }
    }
    return -1;
}

static void send_arp_packet(uint16_t oper, uint32_t target_ip_be, const uint8_t target_mac[6]) {
    uint8_t pkt[sizeof(eth_hdr_t) + sizeof(arp_pkt_t)];
    eth_hdr_t *eth = (eth_hdr_t *)pkt;
    arp_pkt_t *arp = (arp_pkt_t *)(pkt + sizeof(eth_hdr_t));

    if (oper == 1) {
        memset(eth->dst, 0xFF, 6);
        memset(arp->tha, 0x00, 6);
    } else {
        memcpy(eth->dst, target_mac, 6);
        memcpy(arp->tha, target_mac, 6);
    }
    memcpy(eth->src, g_mac, 6);
    eth->ethertype = htons(ETH_TYPE_ARP);

    arp->htype = htons(1);
    arp->ptype = htons(ETH_TYPE_IPV4);
    arp->hlen  = 6;
    arp->plen  = 4;
    arp->oper  = htons(oper);
    memcpy(arp->sha, g_mac, 6);
    arp->spa   = htonl(NYX_IP_ADDR);
    arp->tpa   = target_ip_be;

    if (e1000_send_raw(pkt, sizeof(pkt)) == 0) {
        g_stats.arp_tx++;
    }
}

static int tcp_send_segment(uint8_t flags, uint32_t seq, uint32_t ack,
                            const void *payload, size_t len) {
    if (!g_net_up || len > TCP_MSS) {
        return -1;
    }

    uint8_t pkt[sizeof(eth_hdr_t) + sizeof(ipv4_hdr_t) + sizeof(tcp_hdr_t) + TCP_MSS];
    size_t tcp_len = sizeof(tcp_hdr_t) + len;
    size_t total   = sizeof(eth_hdr_t) + sizeof(ipv4_hdr_t) + tcp_len;

    eth_hdr_t  *eth = (eth_hdr_t *)pkt;
    ipv4_hdr_t *ip  = (ipv4_hdr_t *)(pkt + sizeof(eth_hdr_t));
    tcp_hdr_t  *tcp = (tcp_hdr_t *)(pkt + sizeof(eth_hdr_t) + sizeof(ipv4_hdr_t));

    memcpy(eth->dst, g_tcp.remote_mac, 6);
    memcpy(eth->src, g_mac, 6);
    eth->ethertype = htons(ETH_TYPE_IPV4);

    ip->ver_ihl    = 0x45;
    ip->tos        = 0;
    ip->total_len  = htons((uint16_t)(sizeof(ipv4_hdr_t) + tcp_len));
    ip->id         = htons(0x4E5A);
    ip->flags_frag = 0;
    ip->ttl        = 64;
    ip->proto      = IP_PROTO_TCP;
    ip->checksum   = 0;
    ip->src_ip     = htonl(NYX_IP_ADDR);
    ip->dst_ip     = htonl(g_tcp.remote_ip_host);
    ip->checksum   = ip_checksum(ip, sizeof(ipv4_hdr_t));

    tcp->src_port = htons(g_tcp.local_port);
    tcp->dst_port = htons(g_tcp.remote_port);
    tcp->seq      = htonl(seq);
    tcp->ack      = htonl(ack);
    tcp->data_off = (5U << 4); /* 20-byte header */
    tcp->flags    = flags;
    tcp->window   = htons(4096);
    tcp->checksum = 0;
    tcp->urgent   = 0;

    if (len > 0 && payload) {
        memcpy(pkt + sizeof(eth_hdr_t) + sizeof(ipv4_hdr_t) + sizeof(tcp_hdr_t),
               payload, len);
    }

    tcp->checksum = tcp_checksum(ip->src_ip, ip->dst_ip, tcp, tcp_len);

    if (e1000_send_raw(pkt, total) == 0) {
        g_stats.tcp_tx++;
        return 0;
    }
    return -1;
}

static size_t tcp_rx_used(void) {
    return (g_tcp.rx_head >= g_tcp.rx_tail)
           ? (g_tcp.rx_head - g_tcp.rx_tail)
           : (TCP_RX_BUF_SIZE - g_tcp.rx_tail + g_tcp.rx_head);
}

static void tcp_rx_push(const uint8_t *data, size_t len) {
    for (size_t i = 0; i < len; i++) {
        size_t next = (g_tcp.rx_head + 1) % TCP_RX_BUF_SIZE;
        if (next == g_tcp.rx_tail) {
            break; /* Buffer full */
        }
        g_tcp.rx_buf[g_tcp.rx_head] = data[i];
        g_tcp.rx_head = next;
    }
}

static size_t tcp_rx_pop(uint8_t *out, size_t max_len) {
    size_t n = 0;
    while (n < max_len && g_tcp.rx_tail != g_tcp.rx_head) {
        out[n++] = g_tcp.rx_buf[g_tcp.rx_tail];
        g_tcp.rx_tail = (g_tcp.rx_tail + 1) % TCP_RX_BUF_SIZE;
    }
    return n;
}

static void handle_tcp_segment(const ipv4_hdr_t *ip, const uint8_t *seg, size_t seg_len) {
    if (seg_len < sizeof(tcp_hdr_t)) {
        return;
    }
    const tcp_hdr_t *tcp = (const tcp_hdr_t *)seg;
    uint16_t src_port = ntohs(tcp->src_port);
    uint16_t dst_port = ntohs(tcp->dst_port);
    uint32_t src_ip   = ntohl(ip->src_ip);

    if (g_tcp.state == TCP_CLOSED ||
        src_ip != g_tcp.remote_ip_host ||
        src_port != g_tcp.remote_port ||
        dst_port != g_tcp.local_port) {
        return;
    }

    g_stats.tcp_rx++;

    size_t hdr_len = (size_t)((tcp->data_off >> 4) & 0x0F) * 4;
    if (hdr_len < sizeof(tcp_hdr_t) || hdr_len > seg_len) {
        return;
    }
    const uint8_t *payload = seg + hdr_len;
    size_t plen = seg_len - hdr_len;
    uint32_t seg_seq = ntohl(tcp->seq);
    uint32_t seg_ack = ntohl(tcp->ack);
    uint8_t  flags   = tcp->flags;

    if (flags & TCP_RST) {
        g_tcp.state = TCP_RESET;
        return;
    }

    if (flags & TCP_ACK) {
        if ((int32_t)(seg_ack - g_tcp.peer_acked) > 0) {
            g_tcp.peer_acked = seg_ack;
        }
    }

    if (g_tcp.state == TCP_SYN_SENT) {
        if ((flags & (TCP_SYN | TCP_ACK)) == (TCP_SYN | TCP_ACK)) {
            g_tcp.ack_num    = seg_seq + 1;
            g_tcp.seq_num    = seg_ack;
            g_tcp.peer_acked = seg_ack;
            g_tcp.state      = TCP_ESTABLISHED;
            (void)tcp_send_segment(TCP_ACK, g_tcp.seq_num, g_tcp.ack_num, NULL, 0);
        }
        return;
    }

    if (g_tcp.state == TCP_ESTABLISHED || g_tcp.state == TCP_FIN_WAIT) {
        int need_ack = 0;

        if (plen > 0) {
            if (seg_seq == g_tcp.ack_num) {
                tcp_rx_push(payload, plen);
                g_tcp.ack_num += (uint32_t)plen;
                need_ack = 1;
            } else if ((int32_t)(seg_seq - g_tcp.ack_num) < 0) {
                /* Duplicate/retransmitted segment: re-ACK current ack_num */
                need_ack = 1;
            }
        }

        if ((flags & TCP_FIN) && seg_seq + (uint32_t)plen == g_tcp.ack_num) {
            g_tcp.ack_num += 1;
            g_tcp.peer_fin = 1;
            need_ack = 1;
            if (g_tcp.state == TCP_ESTABLISHED) {
                g_tcp.state = TCP_CLOSE_WAIT;
            } else {
                g_tcp.state = TCP_CLOSED;
            }
        }

        if (need_ack) {
            (void)tcp_send_segment(TCP_ACK, g_tcp.seq_num, g_tcp.ack_num, NULL, 0);
        }
    }
}

static void handle_rx_frame(const uint8_t *frame, uint16_t len,
                            int *got_icmp_reply, uint16_t expect_seq) {
    if (len < sizeof(eth_hdr_t)) {
        return;
    }

    const eth_hdr_t *eth = (const eth_hdr_t *)frame;
    uint16_t etype = ntohs(eth->ethertype);

    if (etype == ETH_TYPE_ARP && len >= sizeof(eth_hdr_t) + sizeof(arp_pkt_t)) {
        g_stats.arp_rx++;
        const arp_pkt_t *arp = (const arp_pkt_t *)(frame + sizeof(eth_hdr_t));
        uint16_t oper = ntohs(arp->oper);
        arp_cache_put(arp->spa, arp->sha);
        if (oper == 1 && arp->tpa == htonl(NYX_IP_ADDR)) {
            send_arp_packet(2, arp->spa, arp->sha);
        }
        return;
    }

    if (etype == ETH_TYPE_IPV4 && len >= sizeof(eth_hdr_t) + sizeof(ipv4_hdr_t)) {
        const ipv4_hdr_t *ip = (const ipv4_hdr_t *)(frame + sizeof(eth_hdr_t));
        size_t ihl = (size_t)(ip->ver_ihl & 0x0F) * 4;
        if (len < sizeof(eth_hdr_t) + ihl) {
            return;
        }
        uint16_t ip_total = ntohs(ip->total_len);
        if (ip_total < ihl) {
            return;
        }
        size_t l4_avail = (size_t)len - (sizeof(eth_hdr_t) + ihl);
        size_t l4_len   = (size_t)(ip_total - ihl);
        if (l4_len > l4_avail) {
            l4_len = l4_avail;
        }
        const uint8_t *l4 = frame + sizeof(eth_hdr_t) + ihl;

        if (ip->proto == IP_PROTO_ICMP && l4_len >= sizeof(icmp_hdr_t)) {
            g_stats.icmp_rx++;
            const icmp_hdr_t *icmp = (const icmp_hdr_t *)l4;
            if (icmp->type == 0 && icmp->code == 0 &&
                ntohs(icmp->id) == 0x4E59 &&
                ntohs(icmp->seq) == expect_seq) {
                if (got_icmp_reply) *got_icmp_reply = 1;
            }
            return;
        }

        if (ip->proto == IP_PROTO_UDP && l4_len >= sizeof(udp_hdr_t)) {
            g_stats.udp_rx++;
            if (g_udp_wait_buf) {
                const udp_hdr_t *udp = (const udp_hdr_t *)l4;
                if (ntohs(udp->dst_port) == g_udp_wait_port) {
                    uint16_t ulen = ntohs(udp->length);
                    if (ulen >= sizeof(udp_hdr_t)) {
                        size_t plen = (size_t)(ulen - sizeof(udp_hdr_t));
                        size_t avail = l4_len - sizeof(udp_hdr_t);
                        if (plen > avail) plen = avail;
                        if (plen > g_udp_wait_max) plen = g_udp_wait_max;
                        memcpy(g_udp_wait_buf, l4 + sizeof(udp_hdr_t), plen);
                        g_udp_wait_len = plen;
                        g_udp_wait_got = 1;
                    }
                }
            }
            return;
        }

        if (ip->proto == IP_PROTO_TCP) {
            handle_tcp_segment(ip, l4, l4_len);
            return;
        }
    }
}

static void poll_rx_ring(int *got_icmp_reply, uint16_t expect_seq) {
    while (g_rx_descs[g_rx_cur].status & 0x01) {
        uint16_t len = g_rx_descs[g_rx_cur].length;
        g_stats.rx_total++;
        handle_rx_frame(g_rx_bufs[g_rx_cur], len, got_icmp_reply, expect_seq);

        g_rx_descs[g_rx_cur].status = 0;
        uint32_t old = g_rx_cur;
        g_rx_cur = (g_rx_cur + 1) % E1000_RX_COUNT;
        mmio_write(REG_RDT, old);
    }
}

int net_init(void) {
    g_net_up = 0;
    memset(g_arp_cache, 0, sizeof(g_arp_cache));
    memset(&g_stats, 0, sizeof(g_stats));
    memset(&g_tcp, 0, sizeof(g_tcp));

    const pci_device_t *dev = pci_find_device(E1000_VENDOR_ID, E1000_DEVICE_ID);
    if (!dev) return -1;

    g_e1000_dev = dev;
    pci_enable_bus_master(dev);
    uint64_t bar0_phys = (uint64_t)(dev->bar0 & ~0x0FU);
    if (bar0_phys == 0) return -1;

    uint64_t pml4 = vmm_get_kernel_pml4();
    for (uint64_t i = 0; i < E1000_MMIO_PAGES; i++) {
        if (vmm_map_page(pml4, E1000_MMIO_VIRT + i * PAGE_SIZE,
                         bar0_phys + i * PAGE_SIZE,
                         VMM_FLAG_PRESENT | VMM_FLAG_WRITE | VMM_FLAG_NOCACHE) != 0) {
            return -1;
        }
    }
    g_mmio = (volatile uint8_t *)E1000_MMIO_VIRT;

    mmio_write(REG_IMC, 0xFFFFFFFFU);
    mmio_write(REG_CTRL, mmio_read(REG_CTRL) | CTRL_RST);
    for (volatile uint32_t i = 0; i < 100000; i++) { }
    mmio_write(REG_CTRL, mmio_read(REG_CTRL) | CTRL_SLU);
    mmio_write(REG_IMC, 0xFFFFFFFFU);

    e1000_read_mac();
    for (uint32_t i = 0; i < 128; i++) mmio_write(REG_MTA + i * 4, 0);

    uint64_t hhdm = pmm_get_hhdm_offset();

    void *rx_desc_phys = pmm_alloc_page();
    if (!rx_desc_phys) return -1;
    g_rx_descs = (e1000_rx_desc_t *)((uint64_t)rx_desc_phys + hhdm);
    for (uint32_t i = 0; i < E1000_RX_COUNT; i++) {
        void *buf_phys = pmm_alloc_page();
        if (!buf_phys) return -1;
        g_rx_bufs[i] = (uint8_t *)((uint64_t)buf_phys + hhdm);
        g_rx_descs[i].addr   = (uint64_t)buf_phys;
        g_rx_descs[i].status = 0;
    }

    mmio_write(REG_RDBAL, (uint32_t)((uint64_t)rx_desc_phys & 0xFFFFFFFFU));
    mmio_write(REG_RDBAH, (uint32_t)((uint64_t)rx_desc_phys >> 32));
    mmio_write(REG_RDLEN, E1000_RX_COUNT * sizeof(e1000_rx_desc_t));
    mmio_write(REG_RDH, 0);
    mmio_write(REG_RDT, E1000_RX_COUNT - 1);
    mmio_write(REG_RCTL, RCTL_EN | RCTL_BAM | RCTL_SECRC);

    void *tx_desc_phys = pmm_alloc_page();
    if (!tx_desc_phys) return -1;
    g_tx_descs = (e1000_tx_desc_t *)((uint64_t)tx_desc_phys + hhdm);
    for (uint32_t i = 0; i < E1000_TX_COUNT; i++) {
        void *buf_phys = pmm_alloc_page();
        if (!buf_phys) return -1;
        g_tx_bufs[i] = (uint8_t *)((uint64_t)buf_phys + hhdm);
        g_tx_descs[i].addr   = (uint64_t)buf_phys;
        g_tx_descs[i].status = 0x01;
    }

    mmio_write(REG_TDBAL, (uint32_t)((uint64_t)tx_desc_phys & 0xFFFFFFFFU));
    mmio_write(REG_TDBAH, (uint32_t)((uint64_t)tx_desc_phys >> 32));
    mmio_write(REG_TDLEN, E1000_TX_COUNT * sizeof(e1000_tx_desc_t));
    mmio_write(REG_TDH, 0);
    mmio_write(REG_TDT, 0);
    mmio_write(REG_TCTL, TCTL_EN | TCTL_PSP |
                         (0x10U << TCTL_CT_SHIFT) |
                         (0x40U << TCTL_COLD_SHIFT));
    mmio_write(REG_TIPG, 0x0060200AU);

    g_rx_cur = 0;
    g_tx_cur = 0;
    g_ghost_hw = 0;
    g_net_up = 1;
    return 0;
}

void net_set_ghost_hw(int ghost_on) {
    if (!g_net_up || !g_mmio || !g_e1000_dev) {
        return;
    }
    if (ghost_on) {
        uint32_t rctl = mmio_read(REG_RCTL);
        uint32_t tctl = mmio_read(REG_TCTL);
        mmio_write(REG_RCTL, rctl & ~RCTL_EN);
        mmio_write(REG_TCTL, tctl & ~TCTL_EN);
        pci_set_bus_master(g_e1000_dev, 0);
        g_ghost_hw = 1;
        serial_print("[GHOST] E1000 RX/TX & PCI Bus Master DISABLED\n");
    } else {
        pci_set_bus_master(g_e1000_dev, 1);
        uint32_t rctl = mmio_read(REG_RCTL);
        uint32_t tctl = mmio_read(REG_TCTL);
        mmio_write(REG_RCTL, rctl | RCTL_EN | RCTL_BAM | RCTL_SECRC);
        mmio_write(REG_TCTL, tctl | TCTL_EN | TCTL_PSP);
        g_ghost_hw = 0;
        serial_print("[GHOST] E1000 RX/TX & PCI Bus Master RESTORED\n");
    }
}

int net_is_ghost_hw_disabled(void) { return g_ghost_hw; }
int net_is_up(void)                { return g_net_up; }
void net_get_mac(uint8_t out[6])  { memcpy(out, g_mac, 6); }
uint32_t net_get_ip(void)         { return NYX_IP_ADDR; }
uint32_t net_get_gateway(void)    { return NYX_GATEWAY_IP; }
uint32_t net_get_netmask(void)    { return NYX_NETMASK; }
uint32_t net_get_dns(void)        { return NYX_DNS_IP; }
uint64_t net_get_tx_packets(void) { return g_stats.tx_total; }
uint64_t net_get_rx_packets(void) { return g_stats.rx_total; }

void net_get_stats(net_stats_t *out) {
    if (out) {
        *out = g_stats;
    }
}

static int resolve_next_hop_mac(uint32_t dst_ip_host, uint8_t out_mac[6]) {
    uint32_t next_hop_host = ((dst_ip_host & NYX_NETMASK) == (NYX_IP_ADDR & NYX_NETMASK))
                             ? dst_ip_host : NYX_GATEWAY_IP;
    uint32_t next_hop_be = htonl(next_hop_host);

    if (arp_cache_get(next_hop_be, out_mac) == 0) return 0;

    send_arp_packet(1, next_hop_be, NULL);
    uint64_t start = pit_get_ticks();
    while (pit_get_ticks() - start < 100) {
        poll_rx_ring(NULL, 0);
        if (arp_cache_get(next_hop_be, out_mac) == 0) return 0;
        __asm__ volatile ("pause");
    }
    return -1;
}

/* --------------------------------------------------------------------------
 * ICMP Ping
 * -------------------------------------------------------------------------- */

int net_ping(uint32_t ip_host_order, uint64_t *out_rtt_ticks) {
    if (ghost_mode_enabled()) {
        ghost_record_drop();
        serial_print("[DENY] ghost_mode=ON net_ping blocked\n");
        return -EPERM;
    }
    if (!g_net_up) return -1;

    uint8_t dst_mac[6];
    if (resolve_next_hop_mac(ip_host_order, dst_mac) != 0) return -1;

    uint8_t pkt[sizeof(eth_hdr_t) + sizeof(ipv4_hdr_t) + sizeof(icmp_hdr_t) + 16];
    memset(pkt, 0, sizeof(pkt));

    eth_hdr_t  *eth  = (eth_hdr_t *)pkt;
    ipv4_hdr_t *ip   = (ipv4_hdr_t *)(pkt + sizeof(eth_hdr_t));
    icmp_hdr_t *icmp = (icmp_hdr_t *)(pkt + sizeof(eth_hdr_t) + sizeof(ipv4_hdr_t));
    uint8_t    *data = pkt + sizeof(eth_hdr_t) + sizeof(ipv4_hdr_t) + sizeof(icmp_hdr_t);

    memcpy(eth->dst, dst_mac, 6);
    memcpy(eth->src, g_mac, 6);
    eth->ethertype = htons(ETH_TYPE_IPV4);

    size_t icmp_len = sizeof(icmp_hdr_t) + 16;
    ip->ver_ihl  = 0x45;
    ip->total_len = htons((uint16_t)(sizeof(ipv4_hdr_t) + icmp_len));
    ip->id       = htons(0x4E59);
    ip->ttl      = 64;
    ip->proto    = IP_PROTO_ICMP;
    ip->src_ip   = htonl(NYX_IP_ADDR);
    ip->dst_ip   = htonl(ip_host_order);
    ip->checksum = ip_checksum(ip, sizeof(ipv4_hdr_t));

    uint16_t seq = g_icmp_seq++;
    icmp->type = 8;
    icmp->id   = htons(0x4E59);
    icmp->seq  = htons(seq);
    memcpy(data, "NYX-OS-PING-TEST", 16);
    icmp->checksum = ip_checksum(icmp, icmp_len);

    uint64_t t_start = pit_get_ticks();
    if (e1000_send_raw(pkt, sizeof(pkt)) != 0) return -1;
    g_stats.icmp_tx++;

    int got_reply = 0;
    while (pit_get_ticks() - t_start < 150) {
        poll_rx_ring(&got_reply, seq);
        if (got_reply) {
            if (out_rtt_ticks) *out_rtt_ticks = pit_get_ticks() - t_start;
            return 0;
        }
        __asm__ volatile ("pause");
    }
    return -1;
}

/* --------------------------------------------------------------------------
 * UDP & Minimal DNS Client
 * -------------------------------------------------------------------------- */

int net_udp_send(uint32_t dst_ip_host, uint16_t src_port, uint16_t dst_port,
                 const void *data, size_t len) {
    if (!g_net_up || (!data && len > 0) || len > 1400) return -1;
    if (!caps_check(sched_get_current_task(), CAP_NET, "UDP_SEND")) return -EPERM;

    uint8_t dst_mac[6];
    if (resolve_next_hop_mac(dst_ip_host, dst_mac) != 0) return -1;

    uint8_t pkt[sizeof(eth_hdr_t) + sizeof(ipv4_hdr_t) + sizeof(udp_hdr_t) + 1400];
    size_t hdr_sz  = sizeof(eth_hdr_t) + sizeof(ipv4_hdr_t) + sizeof(udp_hdr_t);
    memset(pkt, 0, hdr_sz);
    size_t udp_len = sizeof(udp_hdr_t) + len;
    size_t total   = sizeof(eth_hdr_t) + sizeof(ipv4_hdr_t) + udp_len;

    eth_hdr_t  *eth = (eth_hdr_t *)pkt;
    ipv4_hdr_t *ip  = (ipv4_hdr_t *)(pkt + sizeof(eth_hdr_t));
    udp_hdr_t  *udp = (udp_hdr_t *)(pkt + sizeof(eth_hdr_t) + sizeof(ipv4_hdr_t));

    memcpy(eth->dst, dst_mac, 6);
    memcpy(eth->src, g_mac, 6);
    eth->ethertype = htons(ETH_TYPE_IPV4);

    ip->ver_ihl    = 0x45;
    ip->tos        = 0;
    ip->total_len  = htons((uint16_t)(sizeof(ipv4_hdr_t) + udp_len));
    ip->id         = htons(0x4E58);
    ip->flags_frag = 0;
    ip->ttl        = 64;
    ip->proto      = IP_PROTO_UDP;
    ip->checksum   = 0;
    ip->src_ip     = htonl(NYX_IP_ADDR);
    ip->dst_ip     = htonl(dst_ip_host);
    ip->checksum   = ip_checksum(ip, sizeof(ipv4_hdr_t));

    udp->src_port = htons(src_port);
    udp->dst_port = htons(dst_port);
    udp->length   = htons((uint16_t)udp_len);
    udp->checksum = 0;

    if (len > 0) {
        memcpy(pkt + sizeof(eth_hdr_t) + sizeof(ipv4_hdr_t) + sizeof(udp_hdr_t), data, len);
    }

    /* Compute proper RFC 768 UDP checksum over IPv4 pseudo-header + UDP segment */
    {
        tcp_pseudo_hdr_t ph;
        ph.src_ip  = ip->src_ip;
        ph.dst_ip  = ip->dst_ip;
        ph.zero    = 0;
        ph.proto   = IP_PROTO_UDP;
        ph.tcp_len = udp->length;
        uint32_t sum = checksum_acc(0, &ph, sizeof(ph));
        sum = checksum_acc(sum, udp, udp_len);
        uint16_t csum = checksum_fin(sum);
        udp->checksum = (csum == 0) ? 0xFFFFU : csum;
    }

    if (e1000_send_raw(pkt, total) == 0) {
        g_stats.udp_tx++;
        return 0;
    }
    return -1;
}

int net_udp_poll(uint16_t listen_port, void *out_buf, size_t max_len,
                 size_t *out_len, uint32_t timeout_ticks) {
    if (!g_net_up || !out_buf || max_len == 0) return -1;

    g_udp_wait_port = listen_port;
    g_udp_wait_buf  = (uint8_t *)out_buf;
    g_udp_wait_max  = max_len;
    g_udp_wait_len  = 0;
    g_udp_wait_got  = 0;

    uint64_t start = pit_get_ticks();
    while (pit_get_ticks() - start < timeout_ticks) {
        poll_rx_ring(NULL, 0);
        if (g_udp_wait_got) {
            if (out_len) *out_len = g_udp_wait_len;
            g_udp_wait_buf = NULL;
            return 0;
        }
        __asm__ volatile ("pause");
    }

    g_udp_wait_buf = NULL;
    return -1;
}

static size_t dns_skip_name(const uint8_t *msg, size_t msg_len, size_t off) {
    while (off < msg_len) {
        uint8_t l = msg[off];
        if (l == 0) return off + 1;
        if ((l & 0xC0) == 0xC0) return (off + 2 <= msg_len) ? (off + 2) : msg_len;
        off += (size_t)l + 1;
    }
    return msg_len;
}

static uint16_t g_dns_tx_seq = 1;

static void dns_log_ip(uint32_t ip) {
    serial_print_dec((ip >> 24) & 0xFF); serial_print(".");
    serial_print_dec((ip >> 16) & 0xFF); serial_print(".");
    serial_print_dec((ip >> 8) & 0xFF);  serial_print(".");
    serial_print_dec(ip & 0xFF);
}

int net_dns_resolve(const char *domain, uint32_t *out_ip_host) {
    if (ghost_mode_enabled()) {
        ghost_record_drop();
        serial_print("[DENY] ghost_mode=ON net_dns_resolve blocked\n");
        return -EPERM;
    }
    if (!g_net_up || !domain || !out_ip_host || domain[0] == '\0') return -1;

    uint8_t query[256];
    memset(query, 0, sizeof(query));

    size_t pos = sizeof(dns_hdr_t);
    const char *p = domain;
    while (*p) {
        size_t len_pos = pos++;
        if (pos >= sizeof(query) - 6) return -1;
        uint8_t label_len = 0;
        while (*p && *p != '.') {
            if (pos >= sizeof(query) - 6) return -1;
            query[pos++] = (uint8_t)*p++;
            label_len++;
        }
        if (label_len == 0) continue;
        query[len_pos] = label_len;
        if (*p == '.') p++;
    }
    query[pos++] = 0;
    query[pos++] = 0; query[pos++] = 1; /* A */
    query[pos++] = 0; query[pos++] = 1; /* IN */

    /* Ensure gateway ARP entry is primed before sending UDP DNS queries */
    uint8_t gw_mac[6];
    (void)resolve_next_hop_mac(NYX_DNS_IP, gw_mac);

    for (int attempt = 0; attempt < 3; attempt++) {
        uint16_t tx_id    = (uint16_t)(0x4E50U + (g_dns_tx_seq & 0x0FFFU));
        uint16_t src_port = (uint16_t)(49200U + (g_dns_tx_seq & 0x03FFU));
        g_dns_tx_seq++;

        dns_hdr_t *hdr = (dns_hdr_t *)query;
        hdr->id      = htons(tx_id);
        hdr->flags   = htons(0x0100); /* RD=1 */
        hdr->qdcount = htons(1);
        hdr->ancount = 0;
        hdr->nscount = 0;
        hdr->arcount = 0;

        if (net_udp_send(NYX_DNS_IP, src_port, 53, query, pos) != 0) {
            continue;
        }

        uint8_t resp[512];
        size_t rlen = 0;
        if (net_udp_poll(src_port, resp, sizeof(resp), &rlen, 220) != 0) {
            continue;
        }
        if (rlen < sizeof(dns_hdr_t)) continue;

        const dns_hdr_t *rh = (const dns_hdr_t *)resp;
        uint16_t rflags = ntohs(rh->flags);
        if (ntohs(rh->id) != tx_id) continue;
        if ((rflags & 0x000FU) != 0) continue; /* NXDOMAIN / SERVFAIL */
        if (ntohs(rh->ancount) == 0) continue;

        size_t off = sizeof(dns_hdr_t);
        uint16_t qdcount = ntohs(rh->qdcount);
        uint16_t ancount = ntohs(rh->ancount);
        int parse_ok = 1;
        for (uint16_t i = 0; i < qdcount; i++) {
            off = dns_skip_name(resp, rlen, off);
            if (off + 4 > rlen) { parse_ok = 0; break; }
            off += 4;
        }
        if (!parse_ok) continue;

        for (uint16_t i = 0; i < ancount; i++) {
            off = dns_skip_name(resp, rlen, off);
            if (off + 10 > rlen) break;
            uint16_t rtype  = (uint16_t)(((uint16_t)resp[off] << 8) | resp[off + 1]);
            uint16_t rclass = (uint16_t)(((uint16_t)resp[off + 2] << 8) | resp[off + 3]);
            uint16_t rdlen  = (uint16_t)(((uint16_t)resp[off + 8] << 8) | resp[off + 9]);
            off += 10;
            if (off + rdlen > rlen) break;
            if (rtype == 1 && rclass == 1 && rdlen == 4) {
                uint32_t ip = ((uint32_t)resp[off] << 24) |
                              ((uint32_t)resp[off + 1] << 16) |
                              ((uint32_t)resp[off + 2] << 8) |
                              (uint32_t)resp[off + 3];
                *out_ip_host = ip;
                serial_print("[OK] DNS resolved ");
                serial_print(domain);
                serial_print(" -> ");
                dns_log_ip(ip);
                serial_print("\n");
                return 0;
            }
            /* Skip CNAME / AAAA / other RR cleanly to reach subsequent A records */
            off += rdlen;
        }
    }

    serial_print("[ERR] DNS failed for ");
    serial_print(domain);
    serial_print(" (10.0.2.3:53)\n");
    return -1;
}

/* --------------------------------------------------------------------------
 * Minimal Single-Connection TCP Client (CAP_NET gated)
 * -------------------------------------------------------------------------- */

int net_tcp_connect(uint32_t ip_host, uint16_t port, uint32_t timeout_ticks) {
    if (!g_net_up || port == 0) return -1;
    if (!caps_check(sched_get_current_task(), CAP_NET, "TCP_CONNECT")) return -EPERM;

    uint8_t dst_mac[6];
    if (resolve_next_hop_mac(ip_host, dst_mac) != 0) return -1;

    memset(&g_tcp, 0, sizeof(g_tcp));
    g_tcp.remote_ip_host = ip_host;
    g_tcp.remote_port    = port;
    g_tcp.local_port     = g_next_ephemeral_port++;
    if (g_next_ephemeral_port > 60000) g_next_ephemeral_port = 50000;
    memcpy(g_tcp.remote_mac, dst_mac, 6);
    g_tcp.seq_num    = 0x4E590000U + (uint32_t)(pit_get_ticks() * 2654435761U);
    g_tcp.peer_acked = g_tcp.seq_num;
    g_tcp.state      = TCP_SYN_SENT;

    uint32_t half_to = (timeout_ticks > 20) ? (timeout_ticks / 2) : timeout_ticks;
    for (int attempt = 0; attempt < 2; attempt++) {
        if (tcp_send_segment(TCP_SYN, g_tcp.seq_num, 0, NULL, 0) != 0) {
            g_tcp.state = TCP_CLOSED;
            return -1;
        }

        uint64_t start = pit_get_ticks();
        while (pit_get_ticks() - start < half_to) {
            poll_rx_ring(NULL, 0);
            if (g_tcp.state == TCP_ESTABLISHED) return 0;
            if (g_tcp.state == TCP_RESET) {
                g_tcp.state = TCP_CLOSED;
                return -1;
            }
            __asm__ volatile ("pause");
        }
    }

    g_tcp.state = TCP_CLOSED;
    return -1;
}

int net_tcp_send(const void *data, size_t len) {
    if (!g_net_up || g_tcp.state != TCP_ESTABLISHED || (!data && len > 0)) return -1;
    if (!caps_check(sched_get_current_task(), CAP_NET, "TCP_SEND")) return -EPERM;

    const uint8_t *p = (const uint8_t *)data;
    size_t sent = 0;
    while (sent < len) {
        size_t chunk = (len - sent > TCP_MSS) ? TCP_MSS : (len - sent);
        uint32_t seq = g_tcp.seq_num;
        uint32_t expected_ack = seq + (uint32_t)chunk;
        int acked = 0;

        for (int attempt = 0; attempt < 2; attempt++) {
            if (tcp_send_segment(TCP_PSH | TCP_ACK, seq, g_tcp.ack_num, p + sent, chunk) != 0) {
                return -1;
            }
            uint64_t start = pit_get_ticks();
            while (pit_get_ticks() - start < 100) {
                poll_rx_ring(NULL, 0);
                if (g_tcp.state == TCP_RESET) {
                    g_tcp.state = TCP_CLOSED;
                    return -1;
                }
                if ((int32_t)(g_tcp.peer_acked - expected_ack) >= 0) {
                    acked = 1;
                    break;
                }
                __asm__ volatile ("pause");
            }
            if (acked) break;
        }

        if (!acked) return -1;
        g_tcp.seq_num = expected_ack;
        sent += chunk;
    }

    return (int)sent;
}

int net_tcp_recv(void *out_buf, size_t max_len, uint32_t timeout_ticks) {
    if (!g_net_up || !out_buf || max_len == 0) return -1;
    if (!caps_check(sched_get_current_task(), CAP_NET, "TCP_RECV")) return -EPERM;

    /* Drain buffered data first */
    if (tcp_rx_used() > 0) {
        return (int)tcp_rx_pop((uint8_t *)out_buf, max_len);
    }
    if (g_tcp.state == TCP_CLOSE_WAIT || g_tcp.state == TCP_CLOSED || g_tcp.peer_fin) {
        return 0; /* Clean EOF */
    }
    if (g_tcp.state == TCP_RESET) {
        return -1;
    }

    uint64_t start = pit_get_ticks();
    while (pit_get_ticks() - start < timeout_ticks) {
        poll_rx_ring(NULL, 0);
        if (tcp_rx_used() > 0) {
            return (int)tcp_rx_pop((uint8_t *)out_buf, max_len);
        }
        if (g_tcp.state == TCP_CLOSE_WAIT || g_tcp.state == TCP_CLOSED || g_tcp.peer_fin) {
            return 0;
        }
        if (g_tcp.state == TCP_RESET) {
            return -1;
        }
        __asm__ volatile ("pause");
    }

    return -1;
}

void net_tcp_close(void) {
    if (g_tcp.state == TCP_CLOSED) return;
    if (g_tcp.state == TCP_RESET) {
        g_tcp.state = TCP_CLOSED;
        return;
    }
    if (!caps_check(sched_get_current_task(), CAP_NET, "TCP_CLOSE")) {
        g_tcp.state = TCP_CLOSED;
        return;
    }

    if (g_tcp.state == TCP_ESTABLISHED || g_tcp.state == TCP_CLOSE_WAIT) {
        tcp_state_t prev = g_tcp.state;
        g_tcp.state = TCP_FIN_WAIT;
        (void)tcp_send_segment(TCP_FIN | TCP_ACK, g_tcp.seq_num, g_tcp.ack_num, NULL, 0);
        g_tcp.seq_num++;

        if (prev == TCP_ESTABLISHED) {
            uint64_t start = pit_get_ticks();
            while (pit_get_ticks() - start < 50 &&
                   g_tcp.state != TCP_CLOSED &&
                   g_tcp.state != TCP_RESET) {
                poll_rx_ring(NULL, 0);
                __asm__ volatile ("pause");
            }
        }
    }

    g_tcp.state = TCP_CLOSED;
}

int net_parse_ipv4(const char *str, uint32_t *out_ip) {
    if (!str || !out_ip) return -1;

    uint32_t octets[4] = { 0, 0, 0, 0 };
    int idx = 0, digits = 0;

    while (*str) {
        if (*str >= '0' && *str <= '9') {
            octets[idx] = octets[idx] * 10 + (uint32_t)(*str - '0');
            if (octets[idx] > 255) return -1;
            digits++;
        } else if (*str == '.') {
            if (digits == 0 || idx == 3) return -1;
            idx++;
            digits = 0;
        } else {
            return -1;
        }
        str++;
    }

    if (idx != 3 || digits == 0) return -1;
    *out_ip = (octets[0] << 24) | (octets[1] << 16) | (octets[2] << 8) | octets[3];
    return 0;
}
