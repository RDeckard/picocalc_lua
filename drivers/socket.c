/*
 * TCP/UDP socket driver for PicoCalc
 * uses lwIP API
 */
#include "socket.h"
#include "wifi.h"
#include "interrupt.h"

#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"

#include "lwip/tcp.h"
#include "lwip/udp.h"
#include "lwip/dns.h"
#include "lwip/pbuf.h"
#include "lwip/mem.h"
#include "lwip/ip_addr.h"
#include "lwip/raw.h"
#include "lwip/icmp.h"
#include "lwip/inet_chksum.h"

#include <stdlib.h>
#include <string.h>

// func to copy data into circular buffer
static size_t recv_buf_write(socket_handle_t* sock, const uint8_t* data, size_t len) {
    size_t written = 0;
    if (sock->recv_buf == NULL) return 0;
    while (written < len && sock->recv_len < SOCKET_RECV_BUF_SIZE) {
        sock->recv_buf[sock->recv_head] = data[written];
        sock->recv_head = (sock->recv_head + 1) % SOCKET_RECV_BUF_SIZE;
        sock->recv_len++;
        written++;
    }
    return written;
}

// func to read data from circular buffer
static size_t recv_buf_read(socket_handle_t* sock, uint8_t* data, size_t maxlen) {
    size_t read = 0;
    while (read < maxlen && sock->recv_len > 0) {
        data[read] = sock->recv_buf[sock->recv_tail];
        sock->recv_tail = (sock->recv_tail + 1) % SOCKET_RECV_BUF_SIZE;
        sock->recv_len--;
        read++;
    }
    return read;
}

// how many packets from the pool a backlog may hold before they are copied out of it
#define BACKLOG_MAX_POOL_PBUFS 3

// lwIP's heap also has to hold a TLS session, so the backlogs of all sockets may take only
// what is left of it beside a session at its largest
#define TLS_HEAP_PEAK (44 * 1024)
#define BACKLOG_HEAP_MAX (MEM_SIZE - TLS_HEAP_PEAK)

typedef struct {
    struct pbuf_custom pc;
    u16_t size;
} backlog_block_t;

static size_t backlog_heap_used;

static void backlog_block_free(struct pbuf* p) {
    backlog_heap_used -= ((backlog_block_t*)p)->size;
    mem_free(p);
}

static struct pbuf* backlog_block_new(const struct pbuf* from) {
    u16_t size = from->tot_len;
    if (backlog_heap_used + size > BACKLOG_HEAP_MAX) return NULL;
    backlog_block_t* block = mem_malloc(sizeof(backlog_block_t) + size);
    if (block == NULL) return NULL;
    block->pc.custom_free_function = backlog_block_free;
    block->size = size;
    backlog_heap_used += size;
    struct pbuf* p = pbuf_alloced_custom(PBUF_RAW, size, PBUF_RAM, &block->pc, block + 1, size);
    pbuf_copy_partial(from, p->payload, size, 0);
    return p;
}

static bool pbuf_from_pool(const struct pbuf* p) {
    return (p->type_internal & PBUF_TYPE_ALLOC_SRC_MASK) == PBUF_TYPE_ALLOC_SRC_MASK_STD_MEMP_PBUF_POOL;
}

// copies the pool packets at the end of the backlog into one block from lwIP's heap, so that a
// reader that lags does not hold the pool the next packets have to come from
static void compact_pending_pbuf(socket_handle_t* sock) {
    struct pbuf* before = NULL;
    struct pbuf* p = sock->pending_pbuf;
    while (p != NULL && !pbuf_from_pool(p)) {
        before = p;
        p = p->next;
    }
    if (p == NULL || pbuf_clen(p) <= BACKLOG_MAX_POOL_PBUFS) return;

    struct pbuf* block = backlog_block_new(p);
    // without room for the copy the packets stay where they are
    if (block == NULL) return;
    if (before != NULL) before->next = block;
    else sock->pending_pbuf = block;
    pbuf_free(p);
}

// drain pending pbuf into circular buffer
// pending_pbuf holds the packets not yet copied, pending_pbuf_offset is the
// byte offset into the chain (across all segments) where uncopied data starts
static size_t drain_pending_pbuf(socket_handle_t* sock) {
    size_t total_copied = 0;
    struct pbuf* p = sock->pending_pbuf;

    while (p != NULL && sock->pending_pbuf_offset < p->tot_len) {
        u16_t seg_off;
        struct pbuf* seg = pbuf_skip(p, (u16_t)sock->pending_pbuf_offset, &seg_off);
        if (seg == NULL) break;

        uint8_t* data = (uint8_t*)seg->payload + seg_off;
        size_t avail = seg->len - seg_off;

        size_t copied = recv_buf_write(sock, data, avail);
        total_copied += copied;
        sock->pending_pbuf_offset += copied;

        if (copied < avail) {
            // buffer full again, stop
            break;
        }
    }

    // give back the packets already copied now: a reader slower than the sender may never
    // empty the chain, and holding all of it until then would use up the packet pool
    if (p != NULL) {
        sock->pending_pbuf = pbuf_free_header(p, (u16_t)sock->pending_pbuf_offset);
        sock->pending_pbuf_offset = 0;
        compact_pending_pbuf(sock);
    }

    return total_copied;
}

// TCP receive callback
static err_t tcp_recv_callback(void* arg, struct tcp_pcb* tpcb, struct pbuf* p, err_t err) {
    socket_handle_t* sock = (socket_handle_t*)arg;

    if (p == NULL) {
        // connection closed by remote
        sock->connected = false;
        sock->last_error = SOCKET_ERR_CLOSED;
        return ERR_OK;
    }

    if (err != ERR_OK) {
        pbuf_free(p);
        sock->last_error = SOCKET_ERR_FAILED;
        return err;
    }

    // if there's already a pending pbuf, chain the new one onto it
    if (sock->pending_pbuf != NULL) {
        pbuf_cat(sock->pending_pbuf, p);
        // try to drain what we can
        drain_pending_pbuf(sock);
        return ERR_OK;
    }

    // copy data to receive buffer
    size_t offset = 0;

    // walk the pbuf chain using pbuf_skip to handle segments
    while (offset < p->tot_len) {
        u16_t seg_off;
        struct pbuf* seg = pbuf_skip(p, (u16_t)offset, &seg_off);
        if (seg == NULL) break;

        uint8_t* data = (uint8_t*)seg->payload + seg_off;
        size_t avail = seg->len - seg_off;

        size_t copied = recv_buf_write(sock, data, avail);
        offset += copied;

        if (copied < avail) {
            // buffer full -- keep what is not yet copied
            sock->pending_pbuf = pbuf_free_header(p, (u16_t)offset);
            sock->pending_pbuf_offset = 0;
            return ERR_OK;
        }
    }

    pbuf_free(p);

    return ERR_OK;
}

// TCP error callback
static void tcp_err_callback(void* arg, err_t err) {
    socket_handle_t* sock = (socket_handle_t*)arg;

    sock->connected = false;
    sock->pcb.tcp = NULL;  // PCB is already freed by lwIP on error

    switch (err) {
        case ERR_ABRT:
            sock->last_error = SOCKET_ERR_ABORTED;
            break;
        case ERR_RST:
            sock->last_error = SOCKET_ERR_RST;
            break;
        case ERR_CONN:
            sock->last_error = SOCKET_ERR_REFUSED;
            break;
        default:
            sock->last_error = SOCKET_ERR_FAILED;
            break;
    }

    sock->op_complete = true;
}

// TCP connected callback
static err_t tcp_connected_callback(void* arg, struct tcp_pcb* tpcb, err_t err) {
    socket_handle_t* sock = (socket_handle_t*)arg;

    if (err == ERR_OK) {
        sock->connected = true;
        sock->last_error = SOCKET_OK;
    } else {
        sock->last_error = SOCKET_ERR_FAILED;
    }

    sock->op_complete = true;
    return ERR_OK;
}

// TCP accept callback for listening sockets
static err_t tcp_accept_callback(void* arg, struct tcp_pcb* newpcb, err_t err) {
    socket_handle_t* listen_sock = (socket_handle_t*)arg;

    if (err != ERR_OK || newpcb == NULL) {
        return ERR_VAL;
    }

    // this runs in an interrupt, where taking memory could wait for ever on the allocator's
    // lock, so the handle is one set aside earlier; without one lwIP drops the connection
    socket_handle_t* client = listen_sock->spares;
    if (client == NULL) {
        return ERR_MEM;
    }
    listen_sock->spares = client->next_pending;
    client->next_pending = NULL;

    client->pcb.tcp = newpcb;
    client->connected = true;

    // set up callbacks for new connection
    tcp_arg(newpcb, client);
    tcp_recv(newpcb, tcp_recv_callback);
    tcp_err(newpcb, tcp_err_callback);

    // at the end, so that accept hands connections out in the order they came
    socket_handle_t** end = &listen_sock->accept_queue;
    while (*end != NULL) {
        end = &(*end)->next_pending;
    }
    *end = client;

    return ERR_OK;
}

// sets a zeroed handle aside for a connection the accept callback will be given
static void add_spare(socket_handle_t* listen_sock) {
    socket_handle_t* spare = calloc(1, sizeof(socket_handle_t));
    if (spare == NULL) {
        return;
    }
    spare->type = SOCKET_TYPE_TCP;

    cyw43_arch_lwip_begin();
    spare->next_pending = listen_sock->spares;
    listen_sock->spares = spare;
    cyw43_arch_lwip_end();
}

// a datagram is kept in the receive buffer behind its length and its sender, so that each read
// gives one whole datagram and where that one came from
typedef struct {
    uint16_t len;
    uint16_t port;
    uint32_t ip;
} udp_header_t;

// UDP receive callback
static void udp_recv_callback(void* arg, struct udp_pcb* upcb, struct pbuf* p,
                              const ip_addr_t* addr, u16_t port) {
    socket_handle_t* sock = (socket_handle_t*)arg;

    if (p == NULL) {
        return;
    }

    // one that does not fit whole is dropped, which is what a full buffer does to datagrams anywhere
    if (sizeof(udp_header_t) + p->tot_len <= SOCKET_RECV_BUF_SIZE - sock->recv_len) {
        udp_header_t header = { p->tot_len, port, ip4_addr_get_u32(ip_2_ip4(addr)) };
        recv_buf_write(sock, (const uint8_t*)&header, sizeof(header));
        for (struct pbuf* q = p; q != NULL; q = q->next) {
            recv_buf_write(sock, (uint8_t*)q->payload, q->len);
        }
    }

    pbuf_free(p);
}

socket_handle_t* socket_tcp_create(void) {
    if (!wifi_is_initialized()) {
        return NULL;
    }

    socket_handle_t* sock = calloc(1, sizeof(socket_handle_t));
    if (sock == NULL) {
        return NULL;
    }

    sock->recv_buf = malloc(SOCKET_RECV_BUF_SIZE);
    if (sock->recv_buf == NULL) {
        free(sock);
        return NULL;
    }

    cyw43_arch_lwip_begin();
    sock->pcb.tcp = tcp_new();
    cyw43_arch_lwip_end();

    if (sock->pcb.tcp == NULL) {
        free(sock->recv_buf);
        free(sock);
        return NULL;
    }

    sock->type = SOCKET_TYPE_TCP;
    sock->connected = false;
    sock->bound = false;
    sock->listening = false;
    sock->recv_head = 0;
    sock->recv_tail = 0;
    sock->recv_len = 0;
    sock->pending_pbuf = NULL;
    sock->pending_pbuf_offset = 0;
    sock->last_error = SOCKET_OK;
    sock->op_complete = false;
    sock->timeout_ms = 0;
    sock->accept_queue = NULL;
    sock->next_pending = NULL;

    // tcp callbacks
    cyw43_arch_lwip_begin();
    tcp_arg(sock->pcb.tcp, sock);
    tcp_recv(sock->pcb.tcp, tcp_recv_callback);
    tcp_err(sock->pcb.tcp, tcp_err_callback);
    cyw43_arch_lwip_end();

    return sock;
}

socket_handle_t* socket_udp_create(void) {
    if (!wifi_is_initialized()) {
        return NULL;
    }

    socket_handle_t* sock = calloc(1, sizeof(socket_handle_t));
    if (sock == NULL) {
        return NULL;
    }

    sock->recv_buf = malloc(SOCKET_RECV_BUF_SIZE);
    if (sock->recv_buf == NULL) {
        free(sock);
        return NULL;
    }

    cyw43_arch_lwip_begin();
    sock->pcb.udp = udp_new();
    cyw43_arch_lwip_end();

    if (sock->pcb.udp == NULL) {
        free(sock->recv_buf);
        free(sock);
        return NULL;
    }

    sock->type = SOCKET_TYPE_UDP;
    sock->connected = false;
    sock->bound = false;
    sock->listening = false;
    sock->recv_head = 0;
    sock->recv_tail = 0;
    sock->recv_len = 0;
    sock->last_error = SOCKET_OK;
    sock->op_complete = false;
    sock->timeout_ms = 0;
    sock->accept_queue = NULL;
    sock->next_pending = NULL;

    // udp callback
    cyw43_arch_lwip_begin();
    udp_recv(sock->pcb.udp, udp_recv_callback, sock);
    cyw43_arch_lwip_end();

    return sock;
}

void socket_close(socket_handle_t* sock) {
    if (sock == NULL) {
        return;
    }

    cyw43_arch_lwip_begin();

    if (sock->type == SOCKET_TYPE_TCP) {
        // free any pending pbuf
        if (sock->pending_pbuf != NULL) {
            pbuf_free(sock->pending_pbuf);
            sock->pending_pbuf = NULL;
        }

        // clean up accept queue for listening sockets
        while (sock->accept_queue != NULL) {
            socket_handle_t* pending = sock->accept_queue;
            sock->accept_queue = pending->next_pending;
            if (pending->pcb.tcp != NULL) {
                tcp_abort(pending->pcb.tcp);
            }
            if (pending->pending_pbuf != NULL) {
                pbuf_free(pending->pending_pbuf);
            }
            free(pending);
        }

        while (sock->spares != NULL) {
            socket_handle_t* spare = sock->spares;
            sock->spares = spare->next_pending;
            free(spare);
        }

        if (sock->pcb.tcp != NULL) {
            tcp_arg(sock->pcb.tcp, NULL);

            if (sock->listening) {
                // a listening connection has no recv or err callback, and lwIP halts on setting one
                tcp_accept(sock->pcb.tcp, NULL);
                tcp_close(sock->pcb.tcp);
            } else {
                tcp_recv(sock->pcb.tcp, NULL);
                tcp_err(sock->pcb.tcp, NULL);

                // a close that finds no memory for its last segment leaves the connection to abort
                if (!sock->connected || tcp_close(sock->pcb.tcp) != ERR_OK) {
                    tcp_abort(sock->pcb.tcp);
                }
            }
        }
    } else if (sock->type == SOCKET_TYPE_UDP) {
        if (sock->pcb.udp != NULL) {
            udp_remove(sock->pcb.udp);
        }
    }

    cyw43_arch_lwip_end();

    free(sock->recv_buf);
    free(sock);
}

int socket_connect(socket_handle_t* sock, const char* host, uint16_t port, uint32_t timeout_ms) {
    if (sock == NULL || host == NULL) {
        return SOCKET_ERR_INVAL;
    }

    if (sock->type != SOCKET_TYPE_TCP) {
        return SOCKET_ERR_INVAL;
    }

    if (sock->pcb.tcp == NULL) {
        return SOCKET_ERR_FAILED;
    }

    // resolve hostname
    char ip_str[16];
    ip_addr_t addr;

    // check if already an IP address
    if (ip4addr_aton(host, ip_2_ip4(&addr))) {
        // valid IP 
    } else {
        // otherwise try to resolve as a hostname
        int err = socket_dns_resolve(host, ip_str, sizeof(ip_str));
        if (err != SOCKET_OK) {
            return err;
        }
        ip4addr_aton(ip_str, ip_2_ip4(&addr));
    }

    // reset operation state
    sock->op_complete = false;
    sock->last_error = SOCKET_OK;

    // initiate connection
    cyw43_arch_lwip_begin();
    err_t err = tcp_connect(sock->pcb.tcp, &addr, port, tcp_connected_callback);
    cyw43_arch_lwip_end();

    if (err != ERR_OK) {
        return SOCKET_ERR_FAILED;
    }

    // wait for connection with timeout
    uint32_t start = to_ms_since_boot(get_absolute_time());
    uint32_t effective_timeout = timeout_ms > 0 ? timeout_ms : 30000;  // default 30s

    while (!sock->op_complete) {
        cyw43_arch_poll();
        sleep_ms(1);

        bool timed_out = to_ms_since_boot(get_absolute_time()) - start > effective_timeout;
        if (timed_out || should_interrupt) {
            // abort connection attempt
            cyw43_arch_lwip_begin();
            if (sock->pcb.tcp != NULL) {
                tcp_abort(sock->pcb.tcp);
                sock->pcb.tcp = NULL;
            }
            cyw43_arch_lwip_end();
            return timed_out ? SOCKET_ERR_TIMEOUT : SOCKET_ERR_INTERRUPTED;
        }
    }

    return sock->last_error;
}

int socket_send(socket_handle_t* sock, const void* data, size_t len) {
    if (sock == NULL || data == NULL) {
        return SOCKET_ERR_INVAL;
    }

    if (sock->type != SOCKET_TYPE_TCP) {
        return SOCKET_ERR_INVAL;
    }

    if (!sock->connected || sock->pcb.tcp == NULL) {
        return SOCKET_ERR_NOTCONN;
    }

    cyw43_arch_lwip_begin();

    // check available send buffer
    u16_t available = tcp_sndbuf(sock->pcb.tcp);
    if (available == 0) {
        cyw43_arch_lwip_end();
        return SOCKET_ERR_WOULDBLOCK;
    }

    // limit to available buffer
    size_t to_send = len;
    if (to_send > available) {
        to_send = available;
    }

    // write data
    err_t err = tcp_write(sock->pcb.tcp, data, to_send, TCP_WRITE_FLAG_COPY);
    if (err != ERR_OK) {
        cyw43_arch_lwip_end();
        if (err == ERR_MEM) {
            return SOCKET_ERR_NOMEM;
        }
        return SOCKET_ERR_FAILED;
    }

    // the data is queued whatever this returns, and lwIP sends it from its timer; reporting
    // a failure would have the caller send the same bytes again
    tcp_output(sock->pcb.tcp);
    cyw43_arch_lwip_end();

    return (int)to_send;
}

static int wait_for_stream(socket_handle_t* sock, uint32_t timeout_ms) {
    // drain any pending pbuf overflow before checking buffer state
    // (the callback may have saved data here that hasn't reached the
    // circular buffer yet -- must drain before we declare "no data")
    if (sock->pending_pbuf != NULL) {
        cyw43_arch_lwip_begin();
        drain_pending_pbuf(sock);
        cyw43_arch_lwip_end();
    }

    if (!sock->connected && sock->recv_len == 0) {
        return SOCKET_ERR_NOTCONN;
    }

    uint32_t start = to_ms_since_boot(get_absolute_time());
    uint32_t effective_timeout = timeout_ms > 0 ? timeout_ms : sock->timeout_ms;

    // wait for data
    while (sock->recv_len == 0) {
        if (!sock->connected) {
            // check for error
            if (sock->last_error != SOCKET_OK) {
                return sock->last_error;
            }
            return SOCKET_ERR_CLOSED;
        }

        cyw43_arch_poll();
        sleep_ms(1);

        if (should_interrupt) {
            return SOCKET_ERR_INTERRUPTED;
        }

        if (effective_timeout > 0) {
            if (to_ms_since_boot(get_absolute_time()) - start > effective_timeout) {
                return SOCKET_ERR_TIMEOUT;
            }
        }
    }

    return SOCKET_OK;
}

static int wait_for_datagram(socket_handle_t* sock, uint32_t timeout_ms) {
    uint32_t start = to_ms_since_boot(get_absolute_time());
    uint32_t effective_timeout = timeout_ms > 0 ? timeout_ms : sock->timeout_ms;

    while (sock->recv_len == 0) {
        cyw43_arch_poll();
        sleep_ms(1);

        if (should_interrupt) {
            return SOCKET_ERR_INTERRUPTED;
        }

        if (effective_timeout > 0) {
            if (to_ms_since_boot(get_absolute_time()) - start > effective_timeout) {
                return SOCKET_ERR_TIMEOUT;
            }
        }
    }

    return SOCKET_OK;
}

int socket_wait(socket_handle_t* sock, uint32_t timeout_ms) {
    if (sock == NULL) {
        return SOCKET_ERR_INVAL;
    }

    int err = sock->type == SOCKET_TYPE_TCP ? wait_for_stream(sock, timeout_ms)
                                            : wait_for_datagram(sock, timeout_ms);
    if (err != SOCKET_OK) {
        return err;
    }
    return (int)socket_available(sock);
}

int socket_receive(socket_handle_t* sock, void* buf, size_t maxlen, uint32_t timeout_ms) {
    if (sock == NULL || buf == NULL) {
        return SOCKET_ERR_INVAL;
    }

    if (sock->type != SOCKET_TYPE_TCP) {
        return SOCKET_ERR_INVAL;
    }

    int err = wait_for_stream(sock, timeout_ms);
    if (err != SOCKET_OK) {
        return err;
    }

    // read from buffer and drain pending under the lwIP lock so that
    // recv_buf_read (decrementing recv_len) can't race with
    // recv_buf_write in the callback IRQ (incrementing recv_len)
    cyw43_arch_lwip_begin();
    size_t read = recv_buf_read(sock, (uint8_t*)buf, maxlen);
    if (sock->pending_pbuf != NULL) {
        drain_pending_pbuf(sock);
    }
    // the window reopens only for bytes the program has taken, so that what a socket holds
    // unread, in its buffer and its backlog together, stays within one window
    if (read > 0 && sock->pcb.tcp != NULL) {
        tcp_recved(sock->pcb.tcp, (u16_t)read);
    }
    cyw43_arch_lwip_end();

    return (int)read;
}

int socket_bind(socket_handle_t* sock, uint16_t port, const char* address) {
    if (sock == NULL) {
        return SOCKET_ERR_INVAL;
    }

    ip_addr_t bind_addr;
    if (address != NULL && strlen(address) > 0) {
        if (!ip4addr_aton(address, ip_2_ip4(&bind_addr))) {
            return SOCKET_ERR_INVAL;
        }
    } else {
        ip_addr_set_any(false, &bind_addr);
    }

    err_t err;
    cyw43_arch_lwip_begin();

    if (sock->type == SOCKET_TYPE_TCP) {
        if (sock->pcb.tcp == NULL) {
            cyw43_arch_lwip_end();
            return SOCKET_ERR_FAILED;
        }
        ip_set_option(sock->pcb.tcp, SOF_REUSEADDR);
        err = tcp_bind(sock->pcb.tcp, &bind_addr, port);
    } else {
        if (sock->pcb.udp == NULL) {
            cyw43_arch_lwip_end();
            return SOCKET_ERR_FAILED;
        }
        err = udp_bind(sock->pcb.udp, &bind_addr, port);
    }

    cyw43_arch_lwip_end();

    if (err != ERR_OK) {
        return SOCKET_ERR_FAILED;
    }

    sock->bound = true;
    return SOCKET_OK;
}

int socket_listen(socket_handle_t* sock, int backlog) {
    if (sock == NULL) {
        return SOCKET_ERR_INVAL;
    }

    if (sock->type != SOCKET_TYPE_TCP) {
        return SOCKET_ERR_INVAL;
    }

    if (sock->pcb.tcp == NULL) {
        return SOCKET_ERR_FAILED;
    }

    if (!sock->bound) {
        return SOCKET_ERR_INVAL;
    }

    if (backlog <= 0) {
        backlog = 4;
    }
    // lwIP has no more connections than this to give
    if (backlog > MEMP_NUM_TCP_PCB) {
        backlog = MEMP_NUM_TCP_PCB;
    }

    cyw43_arch_lwip_begin();

    // tcp_listen_with_backlog replaces the PCB
    struct tcp_pcb* listen_pcb = tcp_listen_with_backlog(sock->pcb.tcp, backlog);
    if (listen_pcb == NULL) {
        cyw43_arch_lwip_end();
        return SOCKET_ERR_NOMEM;
    }

    sock->pcb.tcp = listen_pcb;
    tcp_arg(sock->pcb.tcp, sock);
    tcp_accept(sock->pcb.tcp, tcp_accept_callback);

    cyw43_arch_lwip_end();

    // a listening socket receives no data itself
    free(sock->recv_buf);
    sock->recv_buf = NULL;
    for (int i = 0; i < backlog; i++) {
        add_spare(sock);
    }

    sock->listening = true;
    return SOCKET_OK;
}

socket_handle_t* socket_accept(socket_handle_t* sock, uint32_t timeout_ms) {
    if (sock == NULL) {
        return NULL;
    }

    if (sock->type != SOCKET_TYPE_TCP || !sock->listening) {
        return NULL;
    }

    uint32_t start = to_ms_since_boot(get_absolute_time());
    uint32_t effective_timeout = timeout_ms > 0 ? timeout_ms : sock->timeout_ms;

    // wait for connection
    while (sock->accept_queue == NULL) {
        cyw43_arch_poll();
        sleep_ms(1);

        if (should_interrupt) {
            return NULL;
        }

        if (effective_timeout > 0) {
            if (to_ms_since_boot(get_absolute_time()) - start > effective_timeout) {
                return NULL;
            }
        }
    }

    // pop from accept queue
    cyw43_arch_lwip_begin();
    socket_handle_t* client = sock->accept_queue;
    sock->accept_queue = client->next_pending;
    client->next_pending = NULL;
    cyw43_arch_lwip_end();

    add_spare(sock);

    uint8_t* recv_buf = malloc(SOCKET_RECV_BUF_SIZE);
    if (recv_buf == NULL) {
        socket_close(client);
        return NULL;
    }

    // what the peer sent before now has been waiting in the connection's backlog
    cyw43_arch_lwip_begin();
    client->recv_buf = recv_buf;
    drain_pending_pbuf(client);
    cyw43_arch_lwip_end();

    return client;
}

int socket_sendto(socket_handle_t* sock, const void* data, size_t len,
                  const char* host, uint16_t port) {
    if (sock == NULL || data == NULL || host == NULL) {
        return SOCKET_ERR_INVAL;
    }

    if (sock->type != SOCKET_TYPE_UDP) {
        return SOCKET_ERR_INVAL;
    }

    if (sock->pcb.udp == NULL) {
        return SOCKET_ERR_FAILED;
    }

    // resolve hostname
    char ip_str[16];
    ip_addr_t addr;

    if (ip4addr_aton(host, ip_2_ip4(&addr))) {
        // valid IP
    } else {
	// try to resolve as a hostname
        int err = socket_dns_resolve(host, ip_str, sizeof(ip_str));
        if (err != SOCKET_OK) {
            return err;
        }
        ip4addr_aton(ip_str, ip_2_ip4(&addr));
    }

    // the most a datagram can carry
    if (len > 65507) {
        return SOCKET_ERR_INVAL;
    }

    // create pbuf
    cyw43_arch_lwip_begin();

    struct pbuf* p = pbuf_alloc(PBUF_TRANSPORT, (u16_t)len, PBUF_RAM);
    if (p == NULL) {
        cyw43_arch_lwip_end();
        return SOCKET_ERR_NOMEM;
    }

    memcpy(p->payload, data, len);

    err_t err = udp_sendto(sock->pcb.udp, p, &addr, port);
    pbuf_free(p);

    cyw43_arch_lwip_end();

    if (err != ERR_OK) {
        return SOCKET_ERR_FAILED;
    }

    return (int)len;
}

int socket_receivefrom(socket_handle_t* sock, void* buf, size_t maxlen, char* from_ip, size_t from_ip_len, uint16_t* from_port, uint32_t timeout_ms) {
    if (sock == NULL || buf == NULL) {
        return SOCKET_ERR_INVAL;
    }

    if (sock->type != SOCKET_TYPE_UDP) {
        return SOCKET_ERR_INVAL;
    }

    int err = wait_for_datagram(sock, timeout_ms);
    if (err != SOCKET_OK) {
        return err;
    }

    // under the lwIP lock, so that the callback cannot add a datagram while this one is taken out
    cyw43_arch_lwip_begin();
    udp_header_t header;
    recv_buf_read(sock, (uint8_t*)&header, sizeof(header));
    size_t read = recv_buf_read(sock, (uint8_t*)buf, header.len < maxlen ? header.len : maxlen);
    // what the caller had no room for goes, as it does in any recvfrom
    size_t rest = header.len - read;
    sock->recv_tail = (sock->recv_tail + rest) % SOCKET_RECV_BUF_SIZE;
    sock->recv_len -= rest;
    cyw43_arch_lwip_end();

    // return sender info
    if (from_ip != NULL && from_ip_len > 0) {
        ip_addr_t addr;
        ip4_addr_set_u32(ip_2_ip4(&addr), header.ip);
        const char* addr_str = ip4addr_ntoa(ip_2_ip4(&addr));
        strncpy(from_ip, addr_str, from_ip_len - 1);
        from_ip[from_ip_len - 1] = '\0';
    }

    if (from_port != NULL) {
        *from_port = header.port;
    }

    return (int)read;
}

void socket_settimeout(socket_handle_t* sock, uint32_t timeout_ms) {
    if (sock == NULL) {
        return;
    }
    sock->timeout_ms = timeout_ms;
}

// One lookup runs at a time, and its state is not on the stack because lwIP can still call back
// after the wait for it was given up; the serial tells such a late reply from the current one.
static struct {
    volatile bool done;
    volatile bool success;
    ip_addr_t resolved_addr;
    uintptr_t serial;
} dns_state;

static void dns_callback(const char* name, const ip_addr_t* ipaddr, void* arg) {
    if ((uintptr_t)arg != dns_state.serial) {
        return;
    }
    if (ipaddr != NULL) {
        dns_state.resolved_addr = *ipaddr;
        dns_state.success = true;
    } else {
        dns_state.success = false;
    }
    dns_state.done = true;
}

int socket_dns_resolve(const char* hostname, char* ip_out, size_t ip_len) {
    if (hostname == NULL || ip_out == NULL || ip_len == 0) {
        return SOCKET_ERR_INVAL;
    }

    if (!wifi_is_initialized()) {
        return SOCKET_ERR_FAILED;
    }

    // check if already an IP address
    ip_addr_t addr;
    if (ip4addr_aton(hostname, ip_2_ip4(&addr))) {
        strncpy(ip_out, hostname, ip_len - 1);
        ip_out[ip_len - 1] = '\0';
        return SOCKET_OK;
    }

    ip_addr_t cached_addr;
    err_t err;

    cyw43_arch_lwip_begin();
    dns_state.serial++;
    dns_state.done = false;
    dns_state.success = false;
    err = dns_gethostbyname(hostname, &cached_addr, dns_callback, (void*)dns_state.serial);
    cyw43_arch_lwip_end();

    if (err == ERR_OK) {
        // result was cached
        const char* addr_str = ip4addr_ntoa(ip_2_ip4(&cached_addr));
        strncpy(ip_out, addr_str, ip_len - 1);
        ip_out[ip_len - 1] = '\0';
        return SOCKET_OK;
    } else if (err == ERR_INPROGRESS) {
        // wait for callback with timeout
        uint32_t start = to_ms_since_boot(get_absolute_time());
        while (!dns_state.done) {
            cyw43_arch_poll();
            sleep_ms(10);

            if (should_interrupt) {
                return SOCKET_ERR_INTERRUPTED;
            }

            // 10 second timeout
            if (to_ms_since_boot(get_absolute_time()) - start > 10000) {
                return SOCKET_ERR_TIMEOUT;
            }
        }

        if (dns_state.success) {
            const char* addr_str = ip4addr_ntoa(ip_2_ip4(&dns_state.resolved_addr));
            strncpy(ip_out, addr_str, ip_len - 1);
            ip_out[ip_len - 1] = '\0';
            return SOCKET_OK;
        } else {
            return SOCKET_ERR_DNS;
        }
    }

    return SOCKET_ERR_DNS;
}

size_t socket_available(socket_handle_t* sock) {
    if (sock == NULL) {
        return 0;
    }
    if (sock->type == SOCKET_TYPE_UDP) {
        // the length of the next datagram, which is what a read would give
        size_t len = 0;
        cyw43_arch_lwip_begin();
        if (sock->recv_len >= sizeof(udp_header_t)) {
            len = sock->recv_buf[sock->recv_tail]
                | sock->recv_buf[(sock->recv_tail + 1) % SOCKET_RECV_BUF_SIZE] << 8;
        }
        cyw43_arch_lwip_end();
        return len;
    }
    return sock->recv_len;
}

const char* socket_strerror(int err) {
    switch (err) {
        case SOCKET_OK:           return "success";
        case SOCKET_ERR_FAILED:   return "operation failed";
        case SOCKET_ERR_TIMEOUT:  return "timeout";
        case SOCKET_ERR_CLOSED:   return "connection closed";
        case SOCKET_ERR_REFUSED:  return "connection refused";
        case SOCKET_ERR_NOMEM:    return "out of memory";
        case SOCKET_ERR_INVAL:    return "invalid argument";
        case SOCKET_ERR_NOTCONN:  return "not connected";
        case SOCKET_ERR_DNS:      return "DNS resolution failed";
        case SOCKET_ERR_ABORTED:  return "connection aborted";
        case SOCKET_ERR_RST:      return "connection reset";
        case SOCKET_ERR_WOULDBLOCK: return "would block";
        case SOCKET_ERR_INTERRUPTED: return "interrupted";
        default:                  return "unknown error";
    }
}

// ICMP ping implementation

// ICMP echo request/reply type codes
#define ICMP_ECHO_REQUEST   8
#define ICMP_ECHO_REPLY     0

// ping state for async callback
typedef struct {
    volatile bool done;
    volatile bool success;
    uint32_t start_time;
    uint32_t time_ms;
    int ttl;
    uint16_t seq;
    uint16_t id;
} ping_state_t;

// ICMP receive callback 
static uint8_t ping_recv_callback(void* arg, struct raw_pcb* pcb,
                                   struct pbuf* p, const ip_addr_t* addr) {
    ping_state_t* state = (ping_state_t*)arg;

    if (p == NULL || state->done) {
        return 0;  // don't consume packet
    }

    // check if packet is large enough for IP + ICMP headers
    if (p->tot_len < sizeof(struct ip_hdr) + sizeof(struct icmp_echo_hdr)) {
        return 0;
    }

    // get IP header to extract TTL
    struct ip_hdr* iphdr = (struct ip_hdr*)p->payload;
    int ttl = IPH_TTL(iphdr);

    // skip IP header to get to ICMP
    uint16_t ip_hdr_len = IPH_HL(iphdr) * 4;
    if (p->tot_len < ip_hdr_len + sizeof(struct icmp_echo_hdr)) {
        return 0;
    }

    // get ICMP header
    struct icmp_echo_hdr* icmphdr = (struct icmp_echo_hdr*)((uint8_t*)p->payload + ip_hdr_len);

    // check if this is an echo reply matching our request
    if (icmphdr->type == ICMP_ECHO_REPLY &&
        icmphdr->id == state->id &&
        icmphdr->seqno == state->seq) {

        state->time_ms = to_ms_since_boot(get_absolute_time()) - state->start_time;
        state->ttl = ttl;
        state->success = true;
        state->done = true;

        // a packet this callback takes is its own to free
        pbuf_free(p);
        return 1;
    }

    return 0;  // not our packet, don't consume
}

int socket_ping(const char* host, uint32_t timeout_ms, ping_result_t* result) {
    if (host == NULL || result == NULL) {
        return SOCKET_ERR_INVAL;
    }

    if (!wifi_is_initialized()) {
        return SOCKET_ERR_FAILED;
    }

    // initialize result
    memset(result, 0, sizeof(ping_result_t));

    // resolve hostname
    ip_addr_t dest_addr;
    if (ip4addr_aton(host, ip_2_ip4(&dest_addr))) {
        // valid IP address, copy to result
        strncpy(result->ip, host, sizeof(result->ip) - 1);
    } else {
        // if not an IP, try to resolve hostname
        char ip_str[16];
        int err = socket_dns_resolve(host, ip_str, sizeof(ip_str));
        if (err != SOCKET_OK) {
            return err;
        }
        ip4addr_aton(ip_str, ip_2_ip4(&dest_addr));
        strncpy(result->ip, ip_str, sizeof(result->ip) - 1);
    }

    // set up ping state
    static uint16_t ping_seq = 0;
    ping_state_t state = {
        .done = false,
        .success = false,
        .start_time = 0,
        .time_ms = 0,
        .ttl = 0,
        .seq = PP_HTONS(ping_seq++),
        .id = PP_HTONS(0x31337)  // arbitrary identifier ;)
    };

    // create raw PCB for ICMP
    cyw43_arch_lwip_begin();

    struct raw_pcb* pcb = raw_new(IP_PROTO_ICMP);
    if (pcb == NULL) {
        cyw43_arch_lwip_end();
        return SOCKET_ERR_NOMEM;
    }

    // set receive callback
    raw_recv(pcb, ping_recv_callback, &state);

    // bind to any local address
    raw_bind(pcb, IP_ADDR_ANY);

    // allocate pbuf for ICMP echo request
    struct pbuf* p = pbuf_alloc(PBUF_IP, sizeof(struct icmp_echo_hdr), PBUF_RAM);
    if (p == NULL) {
        raw_remove(pcb);
        cyw43_arch_lwip_end();
        return SOCKET_ERR_NOMEM;
    }

    // fill in ICMP echo request header
    struct icmp_echo_hdr* icmphdr = (struct icmp_echo_hdr*)p->payload;
    icmphdr->type = ICMP_ECHO_REQUEST;
    icmphdr->code = 0;
    icmphdr->chksum = 0;
    icmphdr->id = state.id;
    icmphdr->seqno = state.seq;

    // calculate checksum
    icmphdr->chksum = inet_chksum(icmphdr, sizeof(struct icmp_echo_hdr));

    // record start time and send
    state.start_time = to_ms_since_boot(get_absolute_time());

    err_t err = raw_sendto(pcb, p, &dest_addr);
    pbuf_free(p);

    if (err != ERR_OK) {
        raw_remove(pcb);
        cyw43_arch_lwip_end();
        return SOCKET_ERR_FAILED;
    }

    cyw43_arch_lwip_end();

    // wait for reply with timeout (5 sec)
    uint32_t effective_timeout = timeout_ms > 0 ? timeout_ms : 5000;

    while (!state.done) {
        cyw43_arch_poll();
        sleep_ms(1);

        bool timed_out = to_ms_since_boot(get_absolute_time()) - state.start_time > effective_timeout;
        if (timed_out || should_interrupt) {
            cyw43_arch_lwip_begin();
            raw_remove(pcb);
            cyw43_arch_lwip_end();

            result->success = false;
            return timed_out ? SOCKET_ERR_TIMEOUT : SOCKET_ERR_INTERRUPTED;
        }
    }

    // cleanup
    cyw43_arch_lwip_begin();
    raw_remove(pcb);
    cyw43_arch_lwip_end();

    // fill result
    result->success = state.success;
    result->time_ms = state.time_ms;
    result->ttl = state.ttl;

    return SOCKET_OK;
}
