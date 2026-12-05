/* paperDS: online play without libpcap or root.

   desmume's SoftAP emulates the access point the DS associates with and hands
   every data frame it receives to a pcap device as an Ethernet frame. Bridging
   that onto the Kobo's wifi does not work (a station cannot send frames from a
   second MAC) and pcap needs root and a library the dependency ceiling bars.

   So this file stands in for the pcap device: it is a small user-space NAT,
   the same idea as the slirp stack melonDS uses, cut down to what Nintendo WFC
   traffic needs and with no dependency beyond libc sockets.

     ARP   every address the DS asks about is the gateway
     DHCP  the DS gets 10.0.2.15/24, gateway 10.0.2.2, DNS 10.0.2.3
     DNS   queries to 10.0.2.3 go to the configured revival server
           (Wiimmfi / Kaeru by default), which answers nintendowifi.net
     UDP   one host socket per DS source port, used for every destination, so
           the mapping is endpoint-independent and GameSpy NAT negotiation
           can punch through the home router the same way it would for a DS
     TCP   terminated here and proxied over a host socket

   Single-threaded: SoftAP calls PCAP_dispatch every emulated millisecond and
   that is where host sockets are polled. Nothing blocks. */

#include "types.h"
#include "wifi.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

bool paperds_wifi_enabled = false;
char paperds_wfc_dns[64]  = "172.104.88.237";   /* AltWFC */

#define NAT_NET   0x0A000200u            /* 10.0.2.0 */
#define NAT_GW    (NAT_NET | 2)
#define NAT_DNS   (NAT_NET | 3)
#define NAT_DS    (NAT_NET | 15)
static const u8 GW_MAC[6] = { 0x52, 0x54, 0x00, 0x12, 0x35, 0x02 };

#define MAX_UDP   24
#define MAX_TCP   16
#define QCAP      128                     /* frames waiting for the DS */
#define FRAME_MAX 1514
#define TCP_MSS   1360
#define TX_CAP    (32 * 1024)
#define RTO_MS    500

static u8   ds_mac[6];
static bool ds_mac_known;
static u32  dns_ip;                       /* host order */
static bool nat_up;

/* --------------------------------------------------------------- helpers */

static u64 now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * 1000u + (u64)ts.tv_nsec / 1000000u;
}

static u16 rd16(const u8 *p) { return (u16)((p[0] << 8) | p[1]); }
static u32 rd32(const u8 *p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; }
static void wr16(u8 *p, u16 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static void wr32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }

static u32 csum_add(u32 sum, const u8 *p, int len)
{
    for (; len > 1; len -= 2, p += 2) sum += (u32)((p[0] << 8) | p[1]);
    if (len) sum += (u32)(p[0] << 8);
    return sum;
}
static u16 csum_fold(u32 sum)
{
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (u16)~sum;
}

static void set_nonblock(int fd)
{
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl >= 0) fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

/* The server can change on a running game (the menu), so it is re-parsed
   whenever a query goes out -- one inet_aton per DNS packet. */
static void refresh_dns(void)
{
    struct in_addr a;
    dns_ip = inet_aton(paperds_wfc_dns, &a) ? ntohl(a.s_addr) : 0xAC6858EDu; /* 172.104.88.237 */
}

/* ------------------------------------------------------ queue to the DS */

static u8  q_buf[QCAP][FRAME_MAX];
static int q_len[QCAP];
static int q_head, q_tail;

static int q_free(void) { return QCAP - 1 - ((q_tail - q_head + QCAP) % QCAP); }

static u8 *q_reserve(void)
{
    if (q_free() <= 0) return NULL;       /* full: drop, the sender retries */
    return q_buf[q_tail];
}
static void q_commit(int len)
{
    q_len[q_tail] = len;
    q_tail = (q_tail + 1) % QCAP;
}

/* Ethernet + IPv4 header around an L4 payload already in place at f + 34.
   The L4 checksum is the caller's (it needs the pseudo-header). */
static void ip_wrap(u8 *f, u8 proto, u32 src, u32 dst, int l4len, bool bcast)
{
    if (bcast || !ds_mac_known) memset(f, 0xFF, 6); else memcpy(f, ds_mac, 6);
    memcpy(f + 6, GW_MAC, 6);
    wr16(f + 12, 0x0800);
    u8 *ip = f + 14;
    static u16 ip_id;
    ip[0] = 0x45; ip[1] = 0;
    wr16(ip + 2, (u16)(20 + l4len));
    wr16(ip + 4, ip_id++);
    wr16(ip + 6, 0x4000);                 /* don't fragment */
    ip[8] = 64; ip[9] = proto;
    wr16(ip + 10, 0);
    wr32(ip + 12, src); wr32(ip + 16, dst);
    wr16(ip + 10, csum_fold(csum_add(0, ip, 20)));
}

static u16 l4_csum(u32 src, u32 dst, u8 proto, const u8 *l4, int len)
{
    u8 ph[12];
    wr32(ph, src); wr32(ph + 4, dst);
    ph[8] = 0; ph[9] = proto; wr16(ph + 10, (u16)len);
    return csum_fold(csum_add(csum_add(0, ph, 12), l4, len));
}

static void send_udp(u32 src, u16 sport, u32 dst, u16 dport, const u8 *data, int len, bool bcast)
{
    if (len < 0 || 34 + 8 + len > FRAME_MAX) return;
    u8 *f = q_reserve();
    if (!f) return;
    u8 *u = f + 34;
    wr16(u, sport); wr16(u + 2, dport); wr16(u + 4, (u16)(8 + len)); wr16(u + 6, 0);
    memcpy(u + 8, data, (size_t)len);
    u16 c = l4_csum(src, dst, 17, u, 8 + len);
    wr16(u + 6, c ? c : 0xFFFF);
    ip_wrap(f, 17, src, dst, 8 + len, bcast);
    q_commit(34 + 8 + len);
}

/* ------------------------------------------------------------------ ARP */

static void on_arp(const u8 *f, int len)
{
    if (len < 42) return;
    const u8 *a = f + 14;
    if (rd16(a + 6) != 1) return;         /* requests only */
    u32 tip = rd32(a + 24);
    if (tip == rd32(a + 14)) return;      /* gratuitous ARP for itself */
    u8 *o = q_reserve();
    if (!o) return;
    memcpy(o, a + 8, 6); memcpy(o + 6, GW_MAC, 6); wr16(o + 12, 0x0806);
    u8 *r = o + 14;
    wr16(r, 1); wr16(r + 2, 0x0800); r[4] = 6; r[5] = 4; wr16(r + 6, 2);
    memcpy(r + 8, GW_MAC, 6); wr32(r + 14, tip);      /* "that's me" */
    memcpy(r + 18, a + 8, 6); memcpy(r + 24, a + 14, 4);
    memset(o + 42, 0, 18);
    q_commit(60);
}

/* ----------------------------------------------------------------- DHCP */

static void on_dhcp(const u8 *b, int len)
{
    if (len < 240 || b[0] != 1) return;
    if (rd32(b + 236) != 0x63825363) return;          /* magic cookie */
    int type = 0;
    for (int i = 240; i + 1 < len && b[i] != 255; ) {
        if (b[i] == 0) { i++; continue; }
        if (b[i] == 53 && b[i + 1] >= 1 && i + 2 < len) type = b[i + 2];
        i += 2 + b[i + 1];
    }
    if (type != 1 && type != 3) return;   /* DISCOVER -> OFFER, REQUEST -> ACK */

    u8 r[300];
    memset(r, 0, sizeof r);
    r[0] = 2; r[1] = 1; r[2] = 6;
    memcpy(r + 4, b + 4, 4);              /* xid */
    memcpy(r + 10, b + 10, 2);            /* flags */
    wr32(r + 16, NAT_DS); wr32(r + 20, NAT_GW);
    memcpy(r + 28, b + 28, 16);           /* chaddr */
    wr32(r + 236, 0x63825363);
    u8 *o = r + 240;
    *o++ = 53; *o++ = 1; *o++ = (u8)(type == 1 ? 2 : 5);
    *o++ = 54; *o++ = 4; wr32(o, NAT_GW); o += 4;
    *o++ = 51; *o++ = 4; wr32(o, 86400); o += 4;
    *o++ = 1;  *o++ = 4; wr32(o, 0xFFFFFF00u); o += 4;
    *o++ = 3;  *o++ = 4; wr32(o, NAT_GW); o += 4;
    *o++ = 6;  *o++ = 4; wr32(o, NAT_DNS); o += 4;
    *o++ = 255;
    send_udp(NAT_GW, 67, 0xFFFFFFFFu, 68, r, (int)(o - r), true);
    if (type == 3) fprintf(stderr, "paperds: online: DS got 10.0.2.15 by DHCP\n");
}

/* ------------------------------------------------------------------ UDP */

struct udp_map { int fd; u16 ds_port; u64 last; };
static udp_map udp[MAX_UDP];

static udp_map *udp_get(u16 ds_port)
{
    udp_map *freeslot = NULL, *oldest = NULL;
    for (int i = 0; i < MAX_UDP; i++) {
        if (udp[i].fd > 0 && udp[i].ds_port == ds_port) return &udp[i];
        if (udp[i].fd <= 0 && !freeslot) freeslot = &udp[i];
        if (udp[i].fd > 0 && (!oldest || udp[i].last < oldest->last)) oldest = &udp[i];
    }
    if (!freeslot) { close(oldest->fd); oldest->fd = 0; freeslot = oldest; }
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return NULL;
    set_nonblock(fd);
    /* try the DS's own port first: some games tell peers their port */
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(ds_port);
    if (bind(fd, (struct sockaddr *)&sa, sizeof sa) != 0) {
        sa.sin_port = 0;
        bind(fd, (struct sockaddr *)&sa, sizeof sa);
    }
    freeslot->fd = fd; freeslot->ds_port = ds_port; freeslot->last = now_ms();
    return freeslot;
}

static void on_udp(const u8 *ip, int iplen, int ihl)
{
    const u8 *u = ip + ihl;
    if (iplen < ihl + 8) return;
    u16 sport = rd16(u), dport = rd16(u + 2);
    int dlen = rd16(u + 4) - 8;
    if (dlen < 0 || ihl + 8 + dlen > iplen) return;
    u32 dst = rd32(ip + 16);
    if (dport == 67) { on_dhcp(u + 8, dlen); return; }

    if (dst == NAT_DNS && dport == 53) {
        refresh_dns();
        dst = dns_ip;
        /* the first question's name, for the log: what the game looks up
           is the quickest way to see how far a connection got */
        char name[128]; int ni = 0;
        for (int i = 8 + 12; i < 8 + dlen && u[i] && ni < 120; ) {
            int l = u[i++];
            if (ni) name[ni++] = '.';
            for (int k = 0; k < l && i < 8 + dlen && ni < 126; k++) name[ni++] = (char)u[i++];
        }
        name[ni] = 0;
        fprintf(stderr, "paperds: online: DNS %s via %s\n", name, paperds_wfc_dns);
    }
    if (dst == 0xFFFFFFFFu || (dst & 0xFFFFFF00u) == NAT_NET) return;

    udp_map *m = udp_get(sport);
    if (!m) return;
    m->last = now_ms();
    struct sockaddr_in to;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = htonl(dst);
    to.sin_port = htons(dport);
    sendto(m->fd, u + 8, (size_t)dlen, 0, (struct sockaddr *)&to, sizeof to);
}

static void udp_poll(udp_map *m)
{
    u8 buf[1472];
    for (int n = 0; n < 8 && q_free() > 0; n++) {
        struct sockaddr_in from;
        socklen_t fl = sizeof from;
        ssize_t r = recvfrom(m->fd, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
        if (r < 0) break;
        u32 src = ntohl(from.sin_addr.s_addr);
        u16 sp = ntohs(from.sin_port);
        if (src == dns_ip && sp == 53) src = NAT_DNS;   /* answer "from" 10.0.2.3 */
        m->last = now_ms();
        send_udp(src, sp, NAT_DS, m->ds_port, buf, (int)r, false);
    }
}

/* ------------------------------------------------------------------ TCP */

enum { T_FREE = 0, T_CONNECTING, T_OPEN };
enum { F_FIN = 1, F_SYN = 2, F_RST = 4, F_PSH = 8, F_ACK = 16 };

struct tcp_conn {
    int  state, fd;
    u32  rip; u16 rport, ds_port;
    u32  rcv_nxt;            /* next byte expected from the DS */
    u32  iss;                /* our initial sequence number */
    bool syn_acked;          /* the DS has ACKed our SYN */
    u32  tx_seq;             /* seq of tx[0], the oldest byte the DS has not ACKed */
    u8  *tx; int tx_len, tx_sent;
    u16  ds_win, ds_mss;
    bool host_eof, fin_sent, fin_acked, ds_fin;
    u64  rto_at, last;
};
static tcp_conn tcp[MAX_TCP];

static void tcp_seg(tcp_conn *c, u32 seq, u8 flags, const u8 *data, int len)
{
    if (34 + 20 + 4 + len > FRAME_MAX) return;
    u8 *f = q_reserve();
    if (!f) return;
    u8 *t = f + 34;
    int hl = (flags & F_SYN) ? 24 : 20;
    wr16(t, c->rport); wr16(t + 2, c->ds_port);
    wr32(t + 4, seq); wr32(t + 8, (flags & F_ACK) ? c->rcv_nxt : 0);
    t[12] = (u8)((hl / 4) << 4); t[13] = flags;
    wr16(t + 14, 16384);                  /* our window */
    wr16(t + 16, 0); wr16(t + 18, 0);
    if (flags & F_SYN) { t[20] = 2; t[21] = 4; wr16(t + 22, TCP_MSS); }
    if (len) memcpy(t + hl, data, (size_t)len);
    wr16(t + 16, l4_csum(c->rip, NAT_DS, 6, t, hl + len));
    ip_wrap(f, 6, c->rip, NAT_DS, hl + len, false);
    q_commit(34 + hl + len);
}

static void tcp_rst_reply(u32 rip, u16 rport, u16 dport, u32 seq, u32 ack)
{
    tcp_conn tmp;
    memset(&tmp, 0, sizeof tmp);
    tmp.rip = rip; tmp.rport = rport; tmp.ds_port = dport; tmp.rcv_nxt = ack;
    tcp_seg(&tmp, seq, F_RST | F_ACK, NULL, 0);
}

static void tcp_free(tcp_conn *c)
{
    if (c->fd > 0) close(c->fd);
    free(c->tx);
    memset(c, 0, sizeof *c);
}

static tcp_conn *tcp_find(u32 rip, u16 rport, u16 ds_port)
{
    for (int i = 0; i < MAX_TCP; i++)
        if (tcp[i].state != T_FREE && tcp[i].rip == rip && tcp[i].rport == rport &&
            tcp[i].ds_port == ds_port)
            return &tcp[i];
    return NULL;
}

/* Send what the DS's window allows, from tx_sent on. */
static void tcp_push(tcp_conn *c)
{
    if (c->state != T_OPEN || !c->syn_acked) return;
    int mss = c->ds_mss ? (c->ds_mss < TCP_MSS ? c->ds_mss : TCP_MSS) : 536;
    int win = c->ds_win ? c->ds_win : mss;
    while (c->tx_sent < c->tx_len && c->tx_sent < win && q_free() > 2) {
        int n = c->tx_len - c->tx_sent;
        if (n > mss) n = mss;
        if (n > win - c->tx_sent) n = win - c->tx_sent;
        tcp_seg(c, c->tx_seq + (u32)c->tx_sent, F_ACK | F_PSH, c->tx + c->tx_sent, n);
        c->tx_sent += n;
        c->rto_at = now_ms() + RTO_MS;
    }
    if (c->host_eof && !c->fin_sent && c->tx_sent == c->tx_len) {
        tcp_seg(c, c->tx_seq + (u32)c->tx_len, F_FIN | F_ACK, NULL, 0);
        c->fin_sent = true;
        c->rto_at = now_ms() + RTO_MS;
    }
}

static void on_tcp(const u8 *ip, int iplen, int ihl)
{
    const u8 *t = ip + ihl;
    if (iplen < ihl + 20) return;
    u32 rip = rd32(ip + 16);
    u16 sport = rd16(t), dport = rd16(t + 2);
    u32 seq = rd32(t + 4), ack = rd32(t + 8);
    int hl = (t[12] >> 4) * 4;
    u8  fl = t[13];
    if (hl < 20 || ihl + hl > iplen) return;
    const u8 *data = t + hl;
    int dlen = iplen - ihl - hl;
    if (rip == NAT_DNS) rip = dns_ip;     /* DNS over TCP */

    tcp_conn *c = tcp_find(rip, dport, sport);

    if (fl & F_RST) { if (c) tcp_free(c); return; }

    if (!c) {
        if (!(fl & F_SYN) || (fl & F_ACK)) {
            if (!(fl & F_RST)) tcp_rst_reply(rip, dport, sport, ack, seq + (u32)dlen + ((fl & F_FIN) ? 1 : 0));
            return;
        }
        for (int i = 0; i < MAX_TCP && !c; i++) if (tcp[i].state == T_FREE) c = &tcp[i];
        if (!c) { tcp_rst_reply(rip, dport, sport, 0, seq + 1); return; }
        memset(c, 0, sizeof *c);
        c->tx = (u8 *)malloc(TX_CAP);
        c->fd = socket(AF_INET, SOCK_STREAM, 0);
        if (!c->tx || c->fd < 0) { tcp_free(c); tcp_rst_reply(rip, dport, sport, 0, seq + 1); return; }
        set_nonblock(c->fd);
        c->rip = rip; c->rport = dport; c->ds_port = sport;
        c->rcv_nxt = seq + 1;
        c->iss = (u32)rand() << 8;
        c->tx_seq = c->iss + 1;
        c->ds_win = rd16(t + 14);
        for (int i = 20; i + 1 < hl; ) {  /* MSS option */
            u8 k = t[i];
            if (k == 0) break;
            if (k == 1) { i++; continue; }
            if (k == 2 && i + 3 < hl) c->ds_mss = rd16(t + i + 2);
            if (t[i + 1] < 2) break;
            i += t[i + 1];
        }
        c->last = now_ms();
        struct sockaddr_in to;
        memset(&to, 0, sizeof to);
        to.sin_family = AF_INET;
        to.sin_addr.s_addr = htonl(rip);
        to.sin_port = htons(dport);
        int r = connect(c->fd, (struct sockaddr *)&to, sizeof to);
        if (r != 0 && errno != EINPROGRESS) {
            tcp_rst_reply(rip, dport, sport, 0, seq + 1);
            tcp_free(c);
            return;
        }
        c->state = T_CONNECTING;
        fprintf(stderr, "paperds: online: TCP to %u.%u.%u.%u:%u\n",
                rip >> 24, (rip >> 16) & 255, (rip >> 8) & 255, rip & 255, dport);
        return;                           /* SYN-ACK once the host connect lands */
    }

    c->last = now_ms();
    if (fl & F_SYN) {                     /* retransmitted SYN */
        if (c->state == T_OPEN && !c->syn_acked) tcp_seg(c, c->iss, F_SYN | F_ACK, NULL, 0);
        return;
    }
    if (c->state != T_OPEN) return;
    c->ds_win = rd16(t + 14);

    if (fl & F_ACK) {
        if (!c->syn_acked && ack == c->iss + 1) c->syn_acked = true;
        s32 adv = (s32)(ack - c->tx_seq);
        if (adv > 0 && adv <= c->tx_sent) {
            memmove(c->tx, c->tx + adv, (size_t)(c->tx_len - adv));
            c->tx_len -= adv; c->tx_sent -= adv; c->tx_seq = ack;
            c->rto_at = now_ms() + RTO_MS;
        }
        if (c->fin_sent && ack == c->tx_seq + 1 && c->tx_len == 0) c->fin_acked = true;
    }

    if (dlen > 0 || (fl & F_FIN)) {
        if (seq == c->rcv_nxt) {
            int sent = 0;
            if (dlen > 0) {
                ssize_t w = send(c->fd, data, (size_t)dlen, MSG_NOSIGNAL);
                sent = w > 0 ? (int)w : 0;  /* the rest: the DS retransmits */
                c->rcv_nxt += (u32)sent;
            }
            if ((fl & F_FIN) && sent == dlen && !c->ds_fin) {
                c->ds_fin = true;
                c->rcv_nxt++;
                shutdown(c->fd, SHUT_WR);
            }
        }
        tcp_seg(c, c->tx_seq + (u32)c->tx_sent + (c->fin_sent ? 1 : 0), F_ACK, NULL, 0);
    }
    if (c->ds_fin && c->fin_acked) { tcp_free(c); return; }
    tcp_push(c);
}

static void tcp_service(tcp_conn *c, short rev, u64 now)
{
    if (c->state == T_CONNECTING) {
        if (!(rev & (POLLOUT | POLLERR | POLLHUP))) {
            if (now - c->last > 15000) { tcp_rst_reply(c->rip, c->rport, c->ds_port, 0, c->rcv_nxt); tcp_free(c); }
            return;
        }
        int err = 0; socklen_t el = sizeof err;
        getsockopt(c->fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) {
            fprintf(stderr, "paperds: online: TCP to port %u failed: %s\n", c->rport, strerror(err));
            tcp_rst_reply(c->rip, c->rport, c->ds_port, 0, c->rcv_nxt);
            tcp_free(c);
            return;
        }
        c->state = T_OPEN;
        tcp_seg(c, c->iss, F_SYN | F_ACK, NULL, 0);
        c->rto_at = now + RTO_MS;
        return;
    }
    if ((rev & (POLLIN | POLLHUP | POLLERR)) && !c->host_eof && c->tx_len < TX_CAP) {
        ssize_t r = recv(c->fd, c->tx + c->tx_len, (size_t)(TX_CAP - c->tx_len), 0);
        if (r > 0) { c->tx_len += (int)r; c->last = now; }
        else if (r == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) c->host_eof = true;
    }
    /* go-back-N on timeout: rewind and resend from the oldest unACKed byte */
    if (now >= c->rto_at && c->rto_at) {
        if (!c->syn_acked) tcp_seg(c, c->iss, F_SYN | F_ACK, NULL, 0);
        else if (c->tx_sent > 0) c->tx_sent = 0;
        else if (c->fin_sent && !c->fin_acked) c->fin_sent = false;
        c->rto_at = now + RTO_MS;
    }
    tcp_push(c);
    if (now - c->last > 300000) {          /* five idle minutes */
        tcp_rst_reply(c->rip, c->rport, c->ds_port, c->tx_seq, c->rcv_nxt);
        tcp_free(c);
    }
}

/* ----------------------------------------------------------- frame entry */

/* PAPERDS_NAT_TRACE=1: one line per frame each way, for debugging a game
   that will not connect. */
static void trace_frame(const char *dir, const u8 *f, int len)
{
    static int on = -1;
    if (on < 0) on = getenv("PAPERDS_NAT_TRACE") != NULL;
    if (!on || len < 14) return;
    u16 et = rd16(f + 12);
    if (et == 0x0800 && len >= 38) {
        const u8 *ip = f + 14; int ihl = (ip[0] & 15) * 4;
        fprintf(stderr, "paperds: nat %s ip p%u %u.%u.%u.%u:%u > %u.%u.%u.%u:%u len %d dst %02x:%02x:%02x:%02x:%02x:%02x\n",
                dir, ip[9], ip[12], ip[13], ip[14], ip[15], rd16(ip + ihl),
                ip[16], ip[17], ip[18], ip[19], rd16(ip + ihl + 2), len,
                f[0], f[1], f[2], f[3], f[4], f[5]);
        if (ip[9] == 17 && (rd16(ip + ihl) == 53 || rd16(ip + ihl + 2) == 53)) {
            fprintf(stderr, "paperds: nat   dns");
            for (int i = 14 + ihl + 8; i < len && i < 14 + ihl + 8 + 64; i++) fprintf(stderr, " %02x", f[i]);
            fprintf(stderr, "\n");
        }
    } else {
        fprintf(stderr, "paperds: nat %s ethertype %04x len %d\n", dir, et, len);
    }
}

static void nat_from_ds(const u8 *f, int len)
{
    if (len < 14) return;
    trace_frame("in ", f, len);
    if (!ds_mac_known || memcmp(ds_mac, f + 6, 6)) { memcpy(ds_mac, f + 6, 6); ds_mac_known = true; }
    u16 et = rd16(f + 12);
    if (et == 0x0806) { on_arp(f, len); return; }
    if (et != 0x0800 || len < 34) return;
    const u8 *ip = f + 14;
    int ihl = (ip[0] & 0x0F) * 4;
    int iplen = rd16(ip + 2);
    if ((ip[0] >> 4) != 4 || ihl < 20 || iplen < ihl || 14 + iplen > len) return;
    if (rd16(ip + 6) & 0x3FFF) return;    /* fragments: WFC never sends them */
    if (ip[9] == 17) on_udp(ip, iplen, ihl);
    else if (ip[9] == 6) on_tcp(ip, iplen, ihl);
}

static void nat_poll(void)
{
    struct pollfd pf[MAX_UDP + MAX_TCP];
    void *who[MAX_UDP + MAX_TCP];
    int n = 0;
    u64 now = now_ms();
    for (int i = 0; i < MAX_UDP; i++) {
        if (udp[i].fd <= 0) continue;
        if (now - udp[i].last > 120000) { close(udp[i].fd); udp[i].fd = 0; continue; }
        pf[n].fd = udp[i].fd; pf[n].events = POLLIN; pf[n].revents = 0; who[n++] = &udp[i];
    }
    int first_tcp = n;
    for (int i = 0; i < MAX_TCP; i++) {
        if (tcp[i].state == T_FREE) continue;
        pf[n].fd = tcp[i].fd;
        pf[n].events = (short)(tcp[i].state == T_CONNECTING ? POLLOUT : POLLIN);
        pf[n].revents = 0; who[n++] = &tcp[i];
    }
    if (n == 0) return;
    if (poll(pf, (nfds_t)n, 0) < 0) return;
    for (int i = 0; i < n; i++) {
        if (i < first_tcp) { if (pf[i].revents & POLLIN) udp_poll((udp_map *)who[i]); }
        else tcp_service((tcp_conn *)who[i], pf[i].revents, now);
    }
}

static void nat_open(void)
{
    refresh_dns();
    q_head = q_tail = 0;
    ds_mac_known = false;
    srand((unsigned)now_ms());
    nat_up = true;
}

static void nat_close(void)
{
    for (int i = 0; i < MAX_UDP; i++) if (udp[i].fd > 0) { close(udp[i].fd); udp[i].fd = 0; }
    for (int i = 0; i < MAX_TCP; i++) if (tcp[i].state != T_FREE) tcp_free(&tcp[i]);
    nat_up = false;
}

/* ------------------------------------------- WFC identity across launches

   Without a firmware dump the core builds a dummy firmware on every reset, so
   the WFC user ID a game writes there (and the friend code derived from it)
   would be new each launch, and games then wipe their friend rosters. The
   three connection slots and the ID live in 0x3FA00..0x3FCFF; that block is
   written to the save directory whenever the game writes firmware, and laid
   back over the dummy on reset. */

char paperds_fw_path[512];
#define FW_WFC_OFF 0x3FA00
#define FW_WFC_LEN 0x300

void paperds_fw_save(const u8 *fw)
{
    static u8 last[FW_WFC_LEN];
    static bool have_last;
    if (!paperds_fw_path[0] || !fw) return;
    if (have_last && !memcmp(last, fw + FW_WFC_OFF, FW_WFC_LEN)) return;
    char tmp[540];
    snprintf(tmp, sizeof tmp, "%s.tmp", paperds_fw_path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    bool ok = fwrite(fw + FW_WFC_OFF, 1, FW_WFC_LEN, f) == FW_WFC_LEN;
    ok = (fflush(f) == 0) && ok;
    fsync(fileno(f));
    fclose(f);
    if (ok && rename(tmp, paperds_fw_path) == 0) {
        memcpy(last, fw + FW_WFC_OFF, FW_WFC_LEN);
        have_last = true;
    } else {
        remove(tmp);
    }
}

/* Every desmume install shares the MAC 00:09:BF:12:34:56, and WFC servers
   key accounts on it, so one shared address means collisions and refusals.
   Each Kobo gets its own, in Nintendo's OUI, made once and kept beside the
   WFC block. Called before the dummy firmware is built, so its CRC covers
   the address. */
void paperds_fw_mac(u8 *mac)
{
    if (!paperds_fw_path[0] || !mac) return;
    char p[540];
    snprintf(p, sizeof p, "%s", paperds_fw_path);
    char *slash = strrchr(p, '/');
    snprintf(slash ? slash + 1 : p, sizeof p - (size_t)(slash ? slash + 1 - p : 0), "paperds-mac.bin");
    u8 m[6];
    FILE *f = fopen(p, "rb");
    bool ok = f && fread(m, 1, 6, f) == 6 && m[0] == 0x00 && m[1] == 0x09 && m[2] == 0xBF;
    if (f) fclose(f);
    if (!ok) {
        m[0] = 0x00; m[1] = 0x09; m[2] = 0xBF;
        FILE *r = fopen("/dev/urandom", "rb");
        if (!r || fread(m + 3, 1, 3, r) != 3) {
            u64 t = now_ms();
            m[3] = (u8)(t >> 3); m[4] = (u8)(t >> 11); m[5] = (u8)(t >> 19);
        }
        if (r) fclose(r);
        f = fopen(p, "wb");
        if (f) { fwrite(m, 1, 6, f); fclose(f); }
    }
    memcpy(mac, m, 6);
}

void paperds_fw_restore(u8 *fw)
{
    if (!paperds_fw_path[0] || !fw) return;
    FILE *f = fopen(paperds_fw_path, "rb");
    if (!f) return;
    u8 buf[FW_WFC_LEN];
    /* all or nothing: a short file leaves the dummy firmware untouched */
    if (fread(buf, 1, FW_WFC_LEN, f) == FW_WFC_LEN) memcpy(fw + FW_WFC_OFF, buf, FW_WFC_LEN);
    fclose(f);
}

/* --------------------------------------------------- the pcap stand-in */

static int nat_token;

class PaperdsWifiHandler : public WifiHandler
{
public:
    virtual bool WIFI_SocketsAvailable() { return true; }
    virtual bool WIFI_PCapAvailable() { return true; }
    virtual bool WIFI_WFCWarning() { return false; }

    virtual int PCAP_findalldevs(pcap_if_t **all, char *errbuf)
    {
        static pcap_if_t dev = { NULL, (char *)"paperds-nat", (char *)"paperDS NAT", NULL, 0 };
        (void)errbuf;
        *all = &dev;
        return 0;
    }
    virtual void PCAP_freealldevs(pcap_if_t *all) { (void)all; }
    virtual pcap_t *PCAP_open(const char *src, int snaplen, int flags, int to, char *errbuf)
    {
        (void)src; (void)snaplen; (void)flags; (void)to; (void)errbuf;
        nat_open();                       /* no socket opens until traffic */
        return (pcap_t *)&nat_token;
    }
    virtual void PCAP_close(pcap_t *dev) { (void)dev; nat_close(); }
    virtual int PCAP_setnonblock(pcap_t *dev, int nb, char *errbuf) { (void)dev; (void)nb; (void)errbuf; return 0; }
    virtual int PCAP_sendpacket(pcap_t *dev, const u_char *data, int len)
    {
        (void)dev;
        if (nat_up && paperds_wifi_enabled) nat_from_ds(data, len);
        return 0;
    }
    virtual int PCAP_dispatch(pcap_t *dev, int num, pcap_handler cb, u_char *user)
    {
        (void)dev;
        if (!nat_up || !paperds_wifi_enabled) return 0;
        nat_poll();
        int n = 0;
        while (q_head != q_tail && n < num) {
            struct pcap_pkthdr h;
            memset(&h, 0, sizeof h);
            h.caplen = h.len = (bpf_u_int32)q_len[q_head];
            trace_frame("out", q_buf[q_head], q_len[q_head]);
            cb(user, &h, q_buf[q_head]);
            q_head = (q_head + 1) % QCAP;
            n++;
        }
        return n;
    }
};

WifiHandler *paperds_wifi_handler(void)
{
    static PaperdsWifiHandler h;
    return &h;
}
