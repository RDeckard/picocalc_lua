/*
 * lwIP options for picocalc_lua wi-fi
 */
#ifndef _LWIPOPTS_H
#define _LWIPOPTS_H

// settings for pico_cyw43_arch 
#define NO_SYS                      1
#define LWIP_SOCKET                 0
#define LWIP_NETCONN                0

#define LWIP_TIMEVAL_PRIVATE        0

// memory config
#define MEM_LIBC_MALLOC             0
#define MEM_ALIGNMENT               4
#define MEMP_NUM_TCP_SEG            32
#define MEMP_NUM_ARP_QUEUE          10
// the heap also serves mbedtls (MBEDTLS_PLATFORM_MEMORY), whose session peaks
// around 40 KB with its 16 KB record buffer and the server's certificates
#define MEM_SIZE                    65536
// the heap is not an array held from boot: wifi.c takes it from the C heap when Wi-Fi is first started
#ifndef __ASSEMBLER__
extern unsigned char* picolua_lwip_heap;
#endif
#define LWIP_RAM_HEAP_POINTER       picolua_lwip_heap
#define PBUF_POOL_SIZE              16
// socket.c keeps a lagging reader's backlog in heap blocks that tell it when they are freed
#define LWIP_SUPPORT_CUSTOM_PBUF    1

#define MEMP_NUM_TCP_PCB            8
#define MEMP_NUM_TCP_PCB_LISTEN     4
#define MEMP_NUM_UDP_PCB            8

// lwip & tcp
#define LWIP_ARP                    1
#define LWIP_ETHERNET               1
#define LWIP_ICMP                   1
#define LWIP_RAW                    1
// a 16 KB TLS record has to fit the window before mbedtls can decrypt it,
// since the window only reopens once the record is complete; and lwIP only
// announces more window once a whole segment of it is free, so the record
// needs that much room to spare (tls.c checks the sum)
#define TCP_WND                     (13 * TCP_MSS)
// send every growth of the announced window at once: by default lwIP keeps back
// any under a quarter of the window, and a peer that needed less than that to
// finish a TLS record waited over a second for its own probe timer instead
#define TCP_WND_UPDATE_THRESHOLD    TCP_MSS
#define TCP_MSS                     1460
#define TCP_SND_BUF                 (2 * TCP_MSS)
#define TCP_SND_QUEUELEN            ((4 * (TCP_SND_BUF) + (TCP_MSS - 1)) / (TCP_MSS))
#define LWIP_NETIF_STATUS_CALLBACK  1
#define LWIP_NETIF_LINK_CALLBACK    1
#define LWIP_NETIF_HOSTNAME         1
#define LWIP_NETCONN                0
#define MEM_STATS                   0
#define SYS_STATS                   0
#define MEMP_STATS                  0
#define LINK_STATS                  0
#define LWIP_CHKSUM_ALGORITHM       3
#define LWIP_DHCP                   1
#define LWIP_IPV4                   1
#define LWIP_TCP                    1
#define LWIP_UDP                    1
#define LWIP_DNS                    1
#define LWIP_TCP_KEEPALIVE          1
// lets a server listen on its port again while connections it closed are still winding down
#define SO_REUSE                    1
#define LWIP_NETIF_TX_SINGLE_PBUF   1
#define DHCP_DOES_ARP_CHECK         0
#define LWIP_DHCP_DOES_ACD_CHECK    0

// altcp for tls support
#define LWIP_ALTCP                  1
#define LWIP_ALTCP_TLS              1
#define LWIP_ALTCP_TLS_MBEDTLS      1

// tls config- disable certificate verification 
// 0 = MBEDTLS_SSL_VERIFY_NONE
#define ALTCP_MBEDTLS_AUTHMODE      0

// altcp pcb pool
#define MEMP_NUM_ALTCP_PCB          4

// disable stats to save memory
#define LWIP_STATS                  0
#define LWIP_STATS_DISPLAY          0

// don't allow netif state to be changed from lwip thread
#define LWIP_NETIF_EXT_STATUS_CALLBACK 1

#ifndef NDEBUG
#define LWIP_DEBUG                  1
#define LWIP_STATS                  1
#define LWIP_STATS_DISPLAY          1
#endif

#define ETHARP_DEBUG                LWIP_DBG_OFF
#define NETIF_DEBUG                 LWIP_DBG_OFF
#define PBUF_DEBUG                  LWIP_DBG_OFF
#define API_LIB_DEBUG               LWIP_DBG_OFF
#define API_MSG_DEBUG               LWIP_DBG_OFF
#define SOCKETS_DEBUG               LWIP_DBG_OFF
#define ICMP_DEBUG                  LWIP_DBG_OFF
#define INET_DEBUG                  LWIP_DBG_OFF
#define IP_DEBUG                    LWIP_DBG_OFF
#define IP_REASS_DEBUG              LWIP_DBG_OFF
#define RAW_DEBUG                   LWIP_DBG_OFF
#define MEM_DEBUG                   LWIP_DBG_OFF
#define MEMP_DEBUG                  LWIP_DBG_OFF
#define SYS_DEBUG                   LWIP_DBG_OFF
#define TCP_DEBUG                   LWIP_DBG_OFF
#define TCP_INPUT_DEBUG             LWIP_DBG_OFF
#define TCP_OUTPUT_DEBUG            LWIP_DBG_OFF
#define TCP_RTO_DEBUG               LWIP_DBG_OFF
#define TCP_CWND_DEBUG              LWIP_DBG_OFF
#define TCP_WND_DEBUG               LWIP_DBG_OFF
#define TCP_FR_DEBUG                LWIP_DBG_OFF
#define TCP_QLEN_DEBUG              LWIP_DBG_OFF
#define TCP_RST_DEBUG               LWIP_DBG_OFF
#define UDP_DEBUG                   LWIP_DBG_OFF
#define TCPIP_DEBUG                 LWIP_DBG_OFF
#define PPP_DEBUG                   LWIP_DBG_OFF
#define SLIP_DEBUG                  LWIP_DBG_OFF
#define DHCP_DEBUG                  LWIP_DBG_OFF

#endif /* _LWIPOPTS_H */
