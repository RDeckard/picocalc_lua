#!/usr/bin/env python3
"""Listeners for card/lua/fwnet.lua, started by net.sh.

    tools/firmware/netserver.py BASE_PORT SMALL_CERT SMALL_KEY BIG_CERT BIG_KEY

On 127.0.0.1, which the simulator's gateway address 10.0.2.2 leads to:

    BASE       plain TCP: 400,000 bytes at once
    BASE + 1   plain TCP: 40,000 bytes in writes of 100, so they arrive as many small packets
    BASE + 2   TLS with SMALL_CERT: after a request, 100,000 bytes in one write
    BASE + 3   TLS with BIG_CERT: the same
    BASE + 4   plain TCP: reads a count, makes that many connections to BASE + 5 (which net.sh has
               the simulator forward to the device), sends "hello N" on each before reading any
               answer, and reports whether each answered "HELLO N"
    BASE + 4   UDP: sends each datagram back to where it came from
    BASE + 6   plain TCP: reads an HTTP request with a body and answers with the body's length
               and the sum of its bytes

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


def callback(port):
    def serve(conn):
        line = b""
        while not line.endswith(b"\n"):
            more = conn.recv(16)
            if not more:
                return
            line += more
        peers = []
        for number in range(1, int(line) + 1):
            peer = socket.create_connection(("127.0.0.1", port), timeout=10)
            peer.sendall(b"hello %d\n" % number)
            peers.append(peer)
        problems = []
        for number, peer in enumerate(peers, 1):
            want, got = b"HELLO %d\n" % number, b""
            try:
                while len(got) < len(want):
                    more = peer.recv(100)
                    if not more:
                        break
                    got += more
            except OSError as error:
                got += repr(error).encode()
            if got != want:
                problems.append("connection %d answered %r" % (number, got))
            peer.close()
        verdict = "bad: " + "; ".join(problems) if problems else "ok %d connections answered" % len(peers)
        log("callback:", verdict)
        conn.sendall(verdict.encode() + b"\n")
        time.sleep(1)
    return serve


def http_sum(conn):
    data = b""
    while b"\r\n\r\n" not in data:
        more = conn.recv(4096)
        if not more:
            return
        data += more
    head, body = data.split(b"\r\n\r\n", 1)
    length = 0
    for line in head.split(b"\r\n")[1:]:
        field, _, value = line.partition(b":")
        if field.strip().lower() == b"content-length":
            length = int(value)
    while len(body) < length:
        more = conn.recv(4096)
        if not more:
            break
        body += more
    answer = b"%d %d" % (len(body), sum(body))
    log("http:", answer.decode())
    conn.sendall(b"HTTP/1.0 200 OK\r\nContent-Length: %d\r\nConnection: close\r\n\r\n%s"
                 % (len(answer), answer))
    time.sleep(1)


def echo_datagrams(port):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("127.0.0.1", port))

    def serve():
        while True:
            data, sender = sock.recvfrom(65535)
            sock.sendto(data, sender)

    threading.Thread(target=serve, daemon=True).start()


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
    listen(base + 4, callback(base + 5))
    echo_datagrams(base + 4)
    listen(base + 6, http_sum)
    log("listening on", base, "to", base + 4, "and", base + 6)
    while True:
        time.sleep(60)


if __name__ == "__main__":
    main()
