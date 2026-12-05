/* paperDS: the few libpcap types desmume's wifi code names, so it compiles
   with no libpcap at all. Nothing here is implemented: every packet goes
   through paperds_nat.cpp's WifiHandler, which never calls into pcap. */
#ifndef PAPERDS_PCAP_SHIM_H
#define PAPERDS_PCAP_SHIM_H
#include <sys/types.h>
#include <sys/time.h>

typedef unsigned int bpf_u_int32;
typedef struct pcap pcap_t;
struct pcap_pkthdr { struct timeval ts; bpf_u_int32 caplen; bpf_u_int32 len; };
typedef struct pcap_if {
    struct pcap_if *next;
    char *name;
    char *description;
    void *addresses;
    bpf_u_int32 flags;
} pcap_if_t;
typedef void (*pcap_handler)(u_char *, const struct pcap_pkthdr *, const u_char *);
#define PCAP_ERRBUF_SIZE 256

/* declared for wifi.h's UnixWifiHandler, which nothing instantiates */
int     pcap_findalldevs(pcap_if_t **, char *);
void    pcap_freealldevs(pcap_if_t *);
pcap_t *pcap_open_live(const char *, int, int, int, char *);
void    pcap_close(pcap_t *);
int     pcap_setnonblock(pcap_t *, int, char *);
int     pcap_sendpacket(pcap_t *, const u_char *, int);
int     pcap_dispatch(pcap_t *, int, pcap_handler, u_char *);
#endif
