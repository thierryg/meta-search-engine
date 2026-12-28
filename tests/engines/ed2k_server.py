#!/usr/bin/env python3
"""Small eD2k server for the tests. It knows the files that its clients offer.

    ed2k_server.py ADDRESS PORT [HASH SIZE NAME CLIENT_ADDRESS CLIENT_PORT]

aMule only offers its files after one minute. The optional arguments declare one immediately.

It implements the login, the offers, the search on one word and the sources. Only use it on an
isolated network: it verifies nothing.
"""

import socketserver
import struct
import sys
import threading

FILES = {}  # hash -> (name, size, {(client id, port)})
LOCK = threading.Lock()


def number_of(address):
    return struct.unpack("<I", bytes(map(int, address.split("."))))[0]


def read_tag(data, at):
    """Returns (name, value, next position)."""
    kind = data[at]
    at += 1
    if kind & 0x80:
        kind &= 0x7F
        name = data[at:at + 1]
        at += 1
    else:
        size, = struct.unpack_from("<H", data, at)
        name = data[at + 2:at + 2 + size]
        at += 2 + size
    if kind == 0x02:
        size, = struct.unpack_from("<H", data, at)
        return name, data[at + 2:at + 2 + size], at + 2 + size
    if 0x11 <= kind <= 0x20:
        return name, data[at:at + kind - 0x10], at + kind - 0x10
    size = {0x03: 4, 0x04: 4, 0x08: 2, 0x09: 1, 0x0B: 8}[kind]
    return name, int.from_bytes(data[at:at + size], "little"), at + size


class Client(socketserver.BaseRequestHandler):
    port = 0

    def reply(self, opcode, payload):
        self.request.sendall(struct.pack("<BIB", 0xE3, len(payload) + 1, opcode) + payload)

    def exactly(self, size):
        data = b""
        while len(data) < size:
            part = self.request.recv(size - len(data))
            if not part:
                raise ConnectionError
            data += part
        return data

    def handle(self):
        self.id = number_of(self.client_address[0])
        try:
            while True:
                protocol, size, opcode = struct.unpack("<BIB", self.exactly(6))
                data = self.exactly(size - 1)
                print(f"{self.client_address[0]} {protocol:#x} {opcode:#x} {size}", flush=True)
                self.answer(opcode, data)
        except ConnectionError:
            pass

    def answer(self, opcode, data):
        if opcode == 0x01:  # Login
            self.port, = struct.unpack_from("<H", data, 20)
            self.reply(0x40, struct.pack("<II", self.id, 0))
            self.reply(0x34, struct.pack("<II", 2, len(FILES)))
        elif opcode == 0x15:  # Offered files
            self.offer(data)
        elif opcode == 0x16:  # Search
            self.search(data)
        elif opcode == 0x19:  # Sources of a file
            with LOCK:
                sources = FILES.get(data[:16], ("", 0, set()))[2]
                self.reply(0x42, data[:16] + bytes([len(sources)]) +
                           b"".join(struct.pack("<IH", *source) for source in sources))

    def offer(self, data):
        count, = struct.unpack_from("<I", data)
        at = 4
        for _ in range(count):
            file_hash = data[at:at + 16]
            tags, = struct.unpack_from("<I", data, at + 22)
            at += 26
            values = {}
            for _ in range(tags):
                name, value, at = read_tag(data, at)
                values[name] = value
            with LOCK:
                known = FILES.setdefault(file_hash, (values[b"\x01"], values[b"\x02"], set()))
                known[2].add((self.id, self.port))

    def search(self, data):
        with LOCK:
            found = [(key, *file) for key, file in FILES.items()
                     if any(word in data.lower() for word in file[0].lower().replace(b".", b" ").split())]
        payload = struct.pack("<I", len(found))
        for key, name, size, sources in found:
            payload += key + struct.pack("<IHI", 0, 0, 3)
            payload += struct.pack("<BHBH", 0x02, 1, 0x01, len(name)) + name
            payload += struct.pack("<BHBI", 0x03, 1, 0x02, size)
            payload += struct.pack("<BHBI", 0x03, 1, 0x15, len(sources))
        self.reply(0x33, payload)


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


if __name__ == "__main__":
    if len(sys.argv) > 3:
        file_hash, file_size, file_name, client, client_port = sys.argv[3:]
        FILES[bytes.fromhex(file_hash)] = (file_name.encode(), int(file_size), {(number_of(client), int(client_port))})
    Server((sys.argv[1], int(sys.argv[2])), Client).serve_forever()
