#!/usr/bin/env python3
"""Listeners for card/lua/fwnet.lua, started by net.sh.

    tools/firmware/netserver.py BASE_PORT SMALL_CERT SMALL_KEY BIG_CERT BIG_KEY

On 127.0.0.1, which the simulator's gateway address 10.0.2.2 leads to:

    BASE       plain TCP: 400,000 bytes at once
    BASE + 1   plain TCP: 40,000 bytes in writes of 100, so they arrive as many small packets
    BASE + 2   TLS with SMALL_CERT: after a request, 100,000 bytes in one write
    BASE + 3   TLS with BIG_CERT: the same

A TLS write that size goes out as full 16 KB records, which is what a release download looks like
to the firmware. Each TLS connection's handshake size is printed, as it decides whether a firmware
with too small a TCP window stalls on the first record.
"""
import socket
import ssl
import sys
import threading
import time

START = time.time()


def log(*words):
    print("%7.2f" % (time.time() - START), *words, flush=True)


def plain(conn):
    began = time.time()
    conn.sendall(b"p" * 400000)
    log("plain: 400000 bytes taken by the network in %.2f s" % (time.time() - began))
    time.sleep(1)


def drip(conn):
    conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    for _ in range(400):
        conn.sendall(b"d" * 100)
        time.sleep(0.002)
    log("drip: 40000 bytes sent")
    time.sleep(1)


def tls(context):
    def serve(conn):
        # by hand rather than with wrap_socket, to see how many bytes each handshake flight is
        incoming, outgoing = ssl.MemoryBIO(), ssl.MemoryBIO()
        session = context.wrap_bio(incoming, outgoing, server_side=True)
        flights = []

        def flush():
            data = outgoing.read()
            if data:
                conn.sendall(data)
            return len(data)

        def until_done(step):
            while True:
                try:
                    return step()
                except ssl.SSLWantReadError:
                    sent = flush()
                    if sent:
                        flights.append(sent)
                    data = conn.recv(8192)
                    if not data:
                        raise EOFError("closed by the client")
                    incoming.write(data)

        until_done(session.do_handshake)
        sent = flush()
        if sent:
            flights.append(sent)
        log("tls: handshake sent in flights of", flights, "bytes, total", sum(flights))
        until_done(lambda: session.read(1024))
        session.write(b"t" * 100000)
        flush()
        time.sleep(2)
    return serve


def listen(port, serve):
    listener = socket.socket()
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(("127.0.0.1", port))
    listener.listen(4)

    def handle(conn):
        conn.settimeout(60)
        try:
            serve(conn)
        except Exception as error:
            log("port", port, "ended:", repr(error))
        finally:
            conn.close()

    def accept():
        while True:
            conn, _ = listener.accept()
            threading.Thread(target=handle, args=(conn,), daemon=True).start()

    threading.Thread(target=accept, daemon=True).start()


def main():
    if len(sys.argv) != 6:
        sys.exit(__doc__)
    base = int(sys.argv[1])
    contexts = []
    for cert, key in ((sys.argv[2], sys.argv[3]), (sys.argv[4], sys.argv[5])):
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(cert, key)
        contexts.append(context)
    listen(base, plain)
    listen(base + 1, drip)
    listen(base + 2, tls(contexts[0]))
    listen(base + 3, tls(contexts[1]))
    log("listening on", base, "to", base + 3)
    while True:
        time.sleep(60)


if __name__ == "__main__":
    main()
