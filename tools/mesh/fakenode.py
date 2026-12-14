#!/usr/bin/env python3
# A stand-in for a MeshCore companion radio: speaks enough of its TCP protocol for the PicoCalc's mesh
# client (sd_files/lua/apps/mesh/main.lua) to connect, sync the time and load contacts, channels and queued messages.
#
#   tools/mesh/fakenode.py PORT CONTACTS [MESSAGES]
#
# It serves CONTACTS contacts and MESSAGES queued messages (channel messages and direct messages by turns,
# the direct ones from its contacts). Once the contacts have gone out it pushes one advert from its first
# contact and one from a node the client has not seen, then a path update and a received radio packet, which
# the client shows only with -v or a log file. It prints each command it is sent. Point the client at it
# from picocalc-sim with "mesh <this machine's address> PORT" after tools/sim/run.sh with WIFI=1.
import hashlib, socket, struct, sys, time

port, ncontacts = int(sys.argv[1]), int(sys.argv[2])
nmsgs = int(sys.argv[3]) if len(sys.argv) > 3 else 0
NAMES = ['Ridge Repeater', 'N0CALL mobile', 'Basecamp', 'Hilltop R1', 'Solar Node East', 'KD7 handheld',
         'Rooftop', 'Valley Relay', 'Field unit', 'Garage node']

def frame(payload):
    return b'>' + struct.pack('<H', len(payload)) + payload

def pubkey(i):
    return hashlib.sha256(b'contact %d' % i).digest()

def contact(i, code=0x03):
    now = int(time.time())
    name = ('%s %d' % (NAMES[i % len(NAMES)], i + 1)).encode()[:31]
    body = bytes([code]) + pubkey(i) + bytes([1 + i % 2, 0, 0xFF]) + bytes(64) + name.ljust(32, b'\0')
    body += struct.pack('<I', now - i * 60) + bytes(8) + struct.pack('<I', now - i * 30)
    assert len(body) == 148
    return body

def queued(n):
    now = int(time.time())
    if n % 2 and ncontacts:
        who = pubkey(n % ncontacts)[:6]
        return bytes([0x10, 40, 0, 0]) + who + bytes([1, 0]) + struct.pack('<I', now - n * 90) + b'direct message %d :)' % n
    text = b'Node %d: queued message number %d, long enough to wrap around the screen' % (n % 7, n)
    return bytes([0x11, 40, 0, 0, 0, 2, 0]) + struct.pack('<I', now - n * 90) + text

def serve(conn):
    buf = b''
    left = nmsgs
    while True:
        data = conn.recv(4096)
        if not data:
            return
        buf += data
        while len(buf) >= 3 and buf[0] == 0x3C:
            size = struct.unpack('<H', buf[1:3])[0]
            if len(buf) < 3 + size:
                break
            p, buf = buf[3:3 + size], buf[3 + size:]
            cmd = p[0]
            print('cmd 0x%02X (%d bytes) %s' % (cmd, len(p), p[1:].hex()), flush=True)
            if cmd == 0x01:
                info = bytes([0x05, 1, 20, 22]) + bytes(32) + bytes(8) + bytes(4) + struct.pack('<II', 910525, 62500) + bytes([7, 5])
                conn.sendall(frame(info + b'FakeNode\0'))
            elif cmd == 0x05:
                conn.sendall(frame(b'\x09' + struct.pack('<I', int(time.time()))))
            elif cmd == 0x04:
                out = frame(b'\x02' + struct.pack('<I', ncontacts))
                for i in range(ncontacts):
                    out += frame(contact(i))
                out += frame(b'\x04' + struct.pack('<I', int(time.time())))
                if ncontacts:
                    out += frame(b'\x80' + pubkey(0))
                out += frame(contact(ncontacts, 0x8A))
                if ncontacts > 1:
                    out += frame(b'\x81' + pubkey(1))
                out += frame(bytes([0x88, 0xF0, 0xB0, 0x11, 2, 0x1A, 0x2B]) + bytes(12) + b'\xFAHilltop R1\0')
                conn.sendall(out)
            elif cmd == 0x14:
                conn.sendall(frame(b'\x0C' + struct.pack('<HII', 3987, 100, 4096)))
            elif cmd == 0x1F:
                name = b'Public' if p[1] == 0 else b''
                conn.sendall(frame(b'\x12' + bytes([p[1]]) + name.ljust(32, b'\0') + bytes(16)))
            elif cmd == 0x0A:
                if left > 0:
                    left -= 1
                    conn.sendall(frame(queued(left)))
                else:
                    conn.sendall(frame(b'\x0A'))
            elif cmd == 0x02:
                conn.sendall(frame(bytes([0x06, 0]) + struct.pack('<II', 0x1234, 4000)))
            else:
                conn.sendall(frame(b'\x00'))

srv = socket.socket()
srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(('0.0.0.0', port))
srv.listen(1)
print('listening on', port, flush=True)
while True:
    conn, addr = srv.accept()
    print('client', addr, flush=True)
    try:
        serve(conn)
    except OSError as e:
        print('closed:', e, flush=True)
    conn.close()
    print('client gone', flush=True)
