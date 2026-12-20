#!/usr/bin/env python3
"""
stressbot: headless SWG clients for load-testing the MMOServer.

Each bot logs in through the LoginServer like the game client does, connects
to the ConnectionServer, enters the world with its character, then walks
around near where it spawned (and, if asked, talks in spatial chat), so the
servers do the work they would do for that many real players. It prints a
summary every few seconds: how many bots are in, how long logins took,
round-trip times, and the traffic.

Python 3.8+ with the standard library only. The bots' accounts and
characters come from `mmoserverdb/setup.sh add-bots` (see README.md).

    python3 tools/stressbot/stressbot.py --count 20 --password <bot password>

Run with -h for all options.
"""

import argparse
import asyncio
import csv
import math
import os
import random
import signal
import socket
import statistics
import struct
import sys
import time
import zlib

CLIENT_VERSION = "20050408-18:00"

# Session layer operations (big-endian on the wire).
OP_SESSION_REQUEST = 0x0001
OP_SESSION_RESPONSE = 0x0002
OP_MULTI = 0x0003
OP_DISCONNECT = 0x0005
OP_PING = 0x0006
OP_NETSTAT_RESPONSE = 0x0008
OP_DATA = 0x0009
OP_FRAG = 0x000D
OP_ORDER = 0x0011
OP_ACK = 0x0015
OP_FATAL = 0x0019

# Game messages (little-endian opcodes).
MSG_LOGIN_CLIENT_ID = 0x41131F96
MSG_LOGIN_CLIENT_TOKEN = 0xAAB296C6
MSG_LOGIN_ENUM_CLUSTER = 0xC11C63B9
MSG_LOGIN_CLUSTER_STATUS = 0x3436AEB6
MSG_ENUMERATE_CHARACTER_ID = 0x65EA4574
MSG_ERROR = 0xB5ABF91A
MSG_CLIENT_ID = 0xD5899226
MSG_CLIENT_PERMISSIONS = 0xE00730E5
MSG_SELECT_CHARACTER = 0xB5098D76
MSG_CMD_START_SCENE = 0x3AE6DFAE
MSG_CMD_SCENE_READY = 0x43FD1C22
MSG_OBJ_CONTROLLER = 0x80CE5E46

OC_DATA_TRANSFORM = 0x71
OC_COMMAND_QUEUE_ENQUEUE = 0x116
CMD_SPATIAL_CHAT_INTERNAL = 0x7C8D63D4

RUN_SPEED = 5.376  # metres per second, a player running
MAX_RELIABLE_PAYLOAD = 400  # bot messages are far smaller; no fragmenting out

CHAT_LINES = [
    "Anyone selling a speeder?",
    "Need a doc buff, paying well",
    "LFG for the krayt",
    "Where is the bank?",
    "This is a stress test bot, please ignore",
    "Hello there",
    "Looking for a weaponsmith",
    "Selling bone armor, cheap",
]


class BotError(Exception):
    pass


class Abandoned(Exception):
    """The bot quit part way through logging in, on purpose (--abandon)."""


# --- Encoding helpers ------------------------------------------------------------


def astr(text):
    data = text.encode("latin-1", "replace")
    return struct.pack("<H", len(data)) + data


def ustr(text):
    data = text.encode("utf-16-le")
    return struct.pack("<I", len(data) // 2) + data


def message(opcount, opcode, body=b""):
    return struct.pack("<HI", opcount, opcode) + body


class Reader:
    def __init__(self, data, pos=0):
        self.data = data
        self.pos = pos

    def take(self, fmt):
        value = struct.unpack_from(fmt, self.data, self.pos)
        self.pos += struct.calcsize(fmt)
        return value[0] if len(value) == 1 else value

    def astr(self):
        length = self.take("<H")
        value = self.data[self.pos:self.pos + length].decode("latin-1")
        self.pos += length
        return value

    def ustr(self):
        count = self.take("<I")
        value = self.data[self.pos:self.pos + count * 2].decode("utf-16-le", "replace")
        self.pos += count * 2
        return value

    def raw(self, count):
        value = self.data[self.pos:self.pos + count]
        self.pos += count
        return value


# --- Session layer ---------------------------------------------------------------


def crc16(data, seed):
    # The server's CRC (CompCryptor::GenerateCRC) is CRC-32 over the seed's
    # four bytes and then the data; the packet carries its low 16 bits.
    return zlib.crc32(struct.pack("<I", seed) + data) & 0xFFFF


def encrypt(data, seed):
    out = bytearray(data)
    blocks = len(out) // 4
    for i in range(blocks):
        value = struct.unpack_from("<I", out, i * 4)[0] ^ seed
        struct.pack_into("<I", out, i * 4, value)
        seed = value
    for i in range(blocks * 4, len(out)):
        out[i] ^= seed & 0xFF
    return bytes(out)


def decrypt(data, seed):
    # Each 4-byte block was XORed with the previous encrypted block (the seed
    # for the first), so all blocks can be undone at once.
    blocks = len(data) // 4
    split = blocks * 4
    if blocks:
        cipher = int.from_bytes(data[:split], "little")
        previous = ((cipher << 32) | seed) & ((1 << (split * 8)) - 1)
        head = (cipher ^ previous).to_bytes(split, "little")
        last = struct.unpack_from("<I", data, split - 4)[0]
    else:
        head = b""
        last = seed
    tail = bytes(b ^ (last & 0xFF) for b in data[split:])
    return head + tail


def seq_diff(a, b):
    """a - b for 16-bit sequence numbers, in -32768..32767."""
    d = (a - b) & 0xFFFF
    return d - 0x10000 if d >= 0x8000 else d


class SoeSession(asyncio.DatagramProtocol):
    """One UDP session with a server, the way the game client talks to it."""

    def __init__(self, stats, on_message, name):
        self.stats = stats
        self.on_message = on_message
        self.name = name
        self.transport = None
        self.connection_id = random.getrandbits(32)
        self.seed = 0
        self.connected = asyncio.get_event_loop().create_future()
        self.closed = asyncio.get_event_loop().create_future()
        self.out_seq = 0
        self.in_next = 0
        self.pending = {}  # seq -> [packet, time sent, sends]
        self.future = {}  # seq -> (op, body) received early
        self.frag_total = 0
        self.frag_buffer = bytearray()
        self.ack_due = False
        self.ping_sent_at = None
        self.last_received = time.monotonic()
        self.housekeeping = None

    # asyncio callbacks

    def connection_made(self, transport):
        self.transport = transport

    def datagram_received(self, data, addr):
        self.last_received = time.monotonic()
        self.stats.bytes_in += len(data)
        self.stats.packets_in += 1
        try:
            self._receive(data)
        except Exception as exc:  # a malformed packet must not kill the bot
            self.stats.note_error("bad packet from server: %s" % exc)

    def error_received(self, exc):
        self.stats.note_error("socket error: %s" % exc)

    def connection_lost(self, exc):
        self._mark_closed("socket closed")

    # public

    async def open(self, host, port, timeout):
        loop = asyncio.get_event_loop()
        await loop.create_datagram_endpoint(lambda: self, remote_addr=(host, port))
        request = struct.pack(">HIII", OP_SESSION_REQUEST, 2, self.connection_id, 496)
        for _ in range(3):
            self._send_raw(request)
            try:
                await asyncio.wait_for(asyncio.shield(self.connected), timeout / 3)
                break
            except asyncio.TimeoutError:
                continue
        if not self.connected.done():
            self.close(send_disconnect=False)
            raise BotError("no answer from %s:%d" % (host, port))
        self.housekeeping = asyncio.ensure_future(self._housekeeping())

    def send(self, payload):
        if self.closed.done():
            raise BotError("%s session is closed" % self.name)
        if len(payload) > MAX_RELIABLE_PAYLOAD:
            raise ValueError("message too large to send unfragmented")
        seq = self.out_seq
        self.out_seq = (self.out_seq + 1) & 0xFFFF
        body = struct.pack(">H", seq) + payload
        # Always compressed: the server decides by the zlib header byte.
        packet = self._seal(OP_DATA, zlib.compress(body), compressed=True)
        self.pending[seq] = [packet, time.monotonic(), 1]
        self._send_raw(packet)

    def close(self, send_disconnect=True):
        if send_disconnect and self.transport and self.connected.done() and not self.closed.done():
            body = struct.pack("<I", self.connection_id) + struct.pack(">H", 6)
            self._send_raw(self._seal(OP_DISCONNECT, body))
        self._mark_closed("closed by bot")
        if self.housekeeping:
            self.housekeeping.cancel()
        if self.transport:
            self.transport.close()

    # internals

    def _mark_closed(self, reason):
        if not self.closed.done():
            self.closed.set_result(reason)

    def _send_raw(self, packet):
        if self.transport and not self.transport.is_closing():
            self.transport.sendto(packet)
            self.stats.bytes_out += len(packet)
            self.stats.packets_out += 1

    def _seal(self, op, body, compressed=False):
        inner = body + (b"\x01" if compressed else b"\x00")
        head = struct.pack(">H", op)
        packet = head + encrypt(inner, self.seed)
        return packet + struct.pack(">H", crc16(packet, self.seed))

    def _send_ack(self):
        self.ack_due = False
        if self.closed.done():
            return
        self._send_raw(self._seal(OP_ACK, struct.pack(">H", (self.in_next - 1) & 0xFFFF)))

    def _schedule_ack(self):
        if not self.ack_due:
            self.ack_due = True
            asyncio.get_event_loop().call_soon(self._send_ack)

    def _receive(self, data):
        if len(data) < 2:
            return
        if data[0] != 0:
            # An unreliable game message on its own ("fast path").
            body = self._open(data, 1)
            self._deliver(data[:1] + body)
            return
        op = struct.unpack_from(">H", data)[0]
        if op == OP_SESSION_RESPONSE:
            _, seed = struct.unpack_from(">II", data, 2)
            self.seed = seed
            if not self.connected.done():
                self.connected.set_result(True)
            return
        if not self.connected.done():
            return
        self._session_packet(op, self._open(data, 2))

    def _open(self, data, header):
        # Strip the CRC (not checked: the bots trust the server), decrypt,
        # then decompress if the flag byte says so.
        inner = decrypt(data[header:-2], self.seed)
        if not inner:
            return b""
        flag, body = inner[-1], inner[:-1]
        if flag == 1:
            body = zlib.decompress(body)
        return body

    def _session_packet(self, op, body):
        if op == OP_MULTI:
            pos = 0
            while pos < len(body):
                size = body[pos]
                pos += 1
                if size == 0xFF:
                    size = struct.unpack_from(">H", body, pos)[0]
                    pos += 2
                sub = body[pos:pos + size]
                pos += size
                if not sub:
                    continue
                if sub[0] != 0:
                    self._deliver(sub)
                else:
                    self._session_packet(struct.unpack_from(">H", sub)[0], sub[2:])
        elif op in (OP_DATA, OP_FRAG):
            seq = struct.unpack_from(">H", body)[0]
            diff = seq_diff(seq, self.in_next)
            if diff == 0:
                self._sequenced(op, body)
                while self.in_next in self.future:
                    self._sequenced(*self.future.pop(self.in_next))
            elif diff > 0:
                self.future[seq] = (op, body)
                self.stats.out_of_order += 1
            else:
                self.stats.duplicates += 1
            self._schedule_ack()
        elif op == OP_ACK:
            acked = struct.unpack_from(">H", body)[0]
            for seq in list(self.pending):
                if seq_diff(seq, acked) <= 0:
                    del self.pending[seq]
        elif op == OP_ORDER:
            self._resend(force=True)
        elif op == OP_PING:
            if self.ping_sent_at is not None:
                self.stats.rtts.append((time.monotonic() - self.ping_sent_at) * 1000.0)
                self.ping_sent_at = None
        elif op == OP_DISCONNECT:
            self._mark_closed("server disconnected the session")
        elif op == OP_FATAL:
            self._mark_closed("server sent a fatal error")
        # Anything else (net stats) needs no answer.

    def _sequenced(self, op, body):
        self.in_next = (self.in_next + 1) & 0xFFFF
        if op == OP_DATA:
            self._data(body[2:])
            return
        if self.frag_total == 0:
            self.frag_total = struct.unpack_from(">I", body, 2)[0]
            self.frag_buffer = bytearray(body[6:])
        else:
            self.frag_buffer += body[2:]
        if len(self.frag_buffer) >= self.frag_total:
            data = bytes(self.frag_buffer[:self.frag_total])
            self.frag_total = 0
            self.frag_buffer = bytearray()
            self._data(data)

    def _data(self, data):
        if data[:2] == b"\x00\x19":
            pos = 2
            while pos < len(data):
                size = data[pos]
                pos += 1
                if size == 0xFF:
                    size = struct.unpack_from(">H", data, pos)[0]
                    pos += 2
                if size == 0:
                    break
                self._deliver(data[pos:pos + size])
                pos += size
        else:
            self._deliver(data)

    def _deliver(self, msg):
        if len(msg) < 6:
            return
        self.stats.messages_in += 1
        opcode = struct.unpack_from("<I", msg, 2)[0]
        self.on_message(opcode, msg[6:])

    def _resend(self, force=False):
        now = time.monotonic()
        for entry in self.pending.values():
            if force or now - entry[1] > 1.0:
                entry[1] = now
                entry[2] += 1
                self.stats.resends += 1
                self._send_raw(entry[0])

    async def _housekeeping(self):
        try:
            while not self.closed.done():
                await asyncio.sleep(1.0)
                self._resend()
                # The server drops a session it has heard nothing from for
                # 60 s; a ping every 10 s also measures the round trip.
                if self.ping_sent_at is None or time.monotonic() - self.ping_sent_at > 10:
                    self.ping_sent_at = time.monotonic()
                    self._send_raw(self._seal(OP_PING, b""))
                if time.monotonic() - self.last_received > 60:
                    self._mark_closed("no packets from the server for 60 s")
        except asyncio.CancelledError:
            pass


# --- Terrain height ---------------------------------------------------------------


class Heightmap:
    """Ground height from the zone's heightmap file (heightmaps/<planet>.hmpw,
    the same file the ZoneServer reads): 15361 x 15361 heights, one a metre,
    in tenths of a metre."""

    WIDTH = 15361

    def __init__(self, path):
        self.file = open(path, "rb")

    def height(self, x, z):
        half = self.WIDTH // 2
        col = min(max(int(round(x)) + half, 0), self.WIDTH - 1)
        row = min(max(half - int(round(z)), 0), self.WIDTH - 1)
        self.file.seek((row * self.WIDTH + col) * 2)
        raw = struct.unpack("<h", self.file.read(2))[0]
        return (raw if raw < 0 else raw & 0x3FFF) / 10.0


_heightmaps = {}


def heightmap_for(terrain, args):
    """The heightmap for a terrain such as terrain/tatooine.trn, or None."""
    planet = os.path.splitext(os.path.basename(terrain))[0]
    if planet not in _heightmaps:
        repo = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
        dirs = [args.heightmaps] if args.heightmaps else [
            os.path.join(repo, "data", "heightmaps"),
            os.path.join(repo, "build", "linux-release", "bin", "heightmaps"),
            os.path.join(repo, "build", "linux-debug", "bin", "heightmaps"),
            "heightmaps",
        ]
        _heightmaps[planet] = None
        for d in dirs:
            path = os.path.join(d, planet + ".hmpw")
            if os.path.isfile(path):
                _heightmaps[planet] = Heightmap(path)
                print("Using %s for the ground height" % path, flush=True)
                break
        else:
            print("problem: no heightmap for %s found (%s): the bots walk at their spawn "
                  "height and may be underground for players watching. Give the folder "
                  "with --heightmaps." % (planet, ", ".join(dirs)), flush=True)
    return _heightmaps[planet]


class WalkMap:
    """Where a bot can walk near its spawn, round the walls the client draws.

    Reads the planet's scenery (navigation/scenery_<planet>.txt, written by
    tools/client/scenery.py from the client's own files: the city's walls,
    pillars, archways and buildings' outer walls) and draws, on a grid of
    half-metre cells, the walls that stand where a walker's body is (0.3 to
    2 m above the ground), as the zone does for its creatures
    (BuildingCollision::nextStep). Bots then pick targets they can reach and
    walk the shortest way there instead of straight through walls."""

    CELL = 0.5
    FEET, HEAD = 0.3, 2.0

    def __init__(self, path, origin, radius, ground):
        self.origin = origin
        self.x0 = origin[0] - radius - 10
        self.z0 = origin[2] - radius - 10
        self.n = int(math.ceil((2 * radius + 20) / self.CELL))
        self.blocked = bytearray(self.n * self.n)
        x1, z1 = self.x0 + self.n * self.CELL, self.z0 + self.n * self.CELL
        ground_at = (lambda x, z: ground.height(x, z)) if ground else (lambda x, z: origin[1])
        heights = {}

        def ground_height(x, z):
            key = (int(x), int(z))
            if key not in heights:
                heights[key] = ground_at(key[0], key[1])
            return heights[key]

        # Pass 1: the objects near the spawn, and which shapes they use.
        # Shapes are small next to the area they can stand in: anything
        # within 60 m of the area may reach into it.
        objects = []
        with open(path) as f:
            for line in f:
                if not line.startswith("object "):
                    continue
                parts = line.split()
                x, y, z = float(parts[3]), float(parts[4]), float(parts[5])
                if self.x0 - 60 <= x <= x1 + 60 and self.z0 - 60 <= z <= z1 + 60:
                    objects.append((int(parts[2]), (x, y, z), tuple(float(v) for v in parts[6:10])))
        wanted = {shape for shape, _, _ in objects}
        # Pass 2: those shapes' triangles.
        shapes = {}
        with open(path) as f:
            index, left = None, 0
            for line in f:
                if left:
                    left -= 1
                    if index is not None:
                        v = [float(c) for c in line.split()]
                        shapes[index].append((v[0:3], v[3:6], v[6:9]))
                    continue
                if line.startswith("shape "):
                    _, i, count = line.split()
                    left = int(count)
                    index = int(i) if int(i) in wanted else None
                    if index is not None:
                        shapes[index] = []
        for shape, pos, (qx, qy, qz, qw) in objects:
            norm = math.sqrt(qx * qx + qy * qy + qz * qz + qw * qw) or 1.0
            qx, qy, qz, qw = qx / norm, qy / norm, qz / norm, qw / norm
            for tri in shapes.get(shape, ()):
                pts = [self._rotate(p, qx, qy, qz, qw, pos) for p in tri]
                self._draw(pts, ground_height)
        self._grow()
        start = self.nearest_free(origin[0], origin[2])
        self.reachable = self._flood(start) if start is not None else []
        self.walls = sum(self.blocked)

    @staticmethod
    def _rotate(p, qx, qy, qz, qw, pos):
        # v' = v + 2w (q x v) + 2 q x (q x v)
        vx, vy, vz = p
        tx = 2 * (qy * vz - qz * vy)
        ty = 2 * (qz * vx - qx * vz)
        tz = 2 * (qx * vy - qy * vx)
        return (vx + qw * tx + (qy * tz - qz * ty) + pos[0],
                vy + qw * ty + (qz * tx - qx * tz) + pos[1],
                vz + qw * tz + (qx * ty - qy * tx) + pos[2])

    def _draw(self, pts, ground_height):
        (ax, ay, az), (bx, by, bz), (cx, cy, cz) = pts
        lo, hi = min(ay, by, cy), max(ay, by, cy)
        g = ground_height((ax + bx + cx) / 3, (az + bz + cz) / 3)
        if hi < g + self.FEET or lo > g + self.HEAD:
            return
        # Upright only: floors, roofs and ramps are walked on or under.
        e1 = (bx - ax, by - ay, bz - az)
        e2 = (cx - ax, cy - ay, cz - az)
        nx = e1[1] * e2[2] - e1[2] * e2[1]
        ny = e1[2] * e2[0] - e1[0] * e2[2]
        nz = e1[0] * e2[1] - e1[1] * e2[0]
        length = math.sqrt(nx * nx + ny * ny + nz * nz)
        if length < 1e-6 or abs(ny) / length > 0.7:
            return
        self._line(ax, az, bx, bz)
        self._line(bx, bz, cx, cz)
        self._line(cx, cz, ax, az)

    def _line(self, ax, az, bx, bz):
        steps = int(math.hypot(bx - ax, bz - az) / (self.CELL / 2)) + 1
        for k in range(steps + 1):
            t = k / steps
            c = self.cell_of(ax + (bx - ax) * t, az + (bz - az) * t)
            if c is not None:
                self.blocked[c] = 1

    def _grow(self):
        """Widen the walls by a cell: a walker's clearance."""
        n, old = self.n, bytes(self.blocked)
        for c, b in enumerate(old):
            if b:
                i, j = c % n, c // n
                for dj in (-1, 0, 1):
                    for di in (-1, 0, 1):
                        if 0 <= i + di < n and 0 <= j + dj < n:
                            self.blocked[(j + dj) * n + i + di] = 1

    def cell_of(self, x, z):
        i, j = int((x - self.x0) / self.CELL), int((z - self.z0) / self.CELL)
        if 0 <= i < self.n and 0 <= j < self.n:
            return j * self.n + i
        return None

    def centre(self, c):
        return (self.x0 + (c % self.n + 0.5) * self.CELL, self.z0 + (c // self.n + 0.5) * self.CELL)

    def nearest_free(self, x, z, within=8):
        c = self.cell_of(x, z)
        if c is None:
            return None
        if not self.blocked[c]:
            return c
        n, i0, j0 = self.n, c % self.n, c // self.n
        best = None
        for r in range(1, int(within / self.CELL) + 1):
            for j in range(j0 - r, j0 + r + 1):
                for i in range(i0 - r, i0 + r + 1):
                    if 0 <= i < n and 0 <= j < n and not self.blocked[j * n + i]:
                        d = (i - i0) ** 2 + (j - j0) ** 2
                        if best is None or d < best[0]:
                            best = (d, j * n + i)
            if best:
                return best[1]
        return None

    def _neighbours(self, c):
        n, i, j = self.n, c % self.n, c // self.n
        for di, dj, cost in ((1, 0, 1.0), (-1, 0, 1.0), (0, 1, 1.0), (0, -1, 1.0),
                             (1, 1, 1.414), (1, -1, 1.414), (-1, 1, 1.414), (-1, -1, 1.414)):
            ii, jj = i + di, j + dj
            if not (0 <= ii < n and 0 <= jj < n) or self.blocked[jj * n + ii]:
                continue
            # No squeezing diagonally between two walls.
            if di and dj and (self.blocked[j * n + ii] or self.blocked[jj * n + i]):
                continue
            yield jj * n + ii, cost

    def _flood(self, start):
        seen = bytearray(self.n * self.n)
        seen[start] = 1
        todo, out = [start], []
        while todo:
            c = todo.pop()
            out.append(c)
            for d, _ in self._neighbours(c):
                if not seen[d]:
                    seen[d] = 1
                    todo.append(d)
        return out

    def random_target(self, rng, origin, radius):
        """A cell the spawn can reach, within radius of it."""
        for _ in range(20):
            c = rng.choice(self.reachable)
            x, z = self.centre(c)
            if math.hypot(x - origin[0], z - origin[2]) <= radius:
                return c
        return rng.choice(self.reachable)

    def path(self, x, z, goal):
        """Points from (x, z) to the goal cell, round the walls; [] if none."""
        import heapq
        start = self.nearest_free(x, z)
        if start is None:
            return []
        n = self.n
        gi, gj = goal % n, goal // n
        h = lambda c: math.hypot(c % n - gi, c // n - gj)
        cost = {start: 0.0}
        came = {start: None}
        heap = [(h(start), start)]
        while heap:
            _, c = heapq.heappop(heap)
            if c == goal:
                break
            for d, step in self._neighbours(c):
                g = cost[c] + step
                if g < cost.get(d, 1e18):
                    cost[d] = g
                    came[d] = c
                    heapq.heappush(heap, (g + h(d), d))
        if goal not in came:
            return []
        cells = []
        c = goal
        while c is not None:
            cells.append(c)
            c = came[c]
        cells.reverse()
        # Keep only the corners: from each point, the furthest one in sight.
        out, k = [], 0
        while k < len(cells) - 1:
            far = k + 1
            for m in range(len(cells) - 1, k + 1, -1):
                if self._clear(cells[k], cells[m]):
                    far = m
                    break
            out.append(self.centre(cells[far]))
            k = far
        return out

    def _clear(self, a, b):
        (ax, az), (bx, bz) = self.centre(a), self.centre(b)
        steps = int(math.hypot(bx - ax, bz - az) / (self.CELL / 2)) + 1
        for k in range(steps + 1):
            t = k / steps
            c = self.cell_of(ax + (bx - ax) * t, az + (bz - az) * t)
            if c is None or self.blocked[c]:
                return False
        return True


_walkmaps = {}


def walkmap_for(terrain, origin, args, ground):
    """The walk map round a spawn point, or None (walk straight)."""
    if args.through_walls or args.radius <= 0:
        return None
    # One map a planet, round the first bot's spawn: the bots all wander
    # within --radius of that (they log in where they last stopped).
    planet = os.path.splitext(os.path.basename(terrain))[0]
    key = planet
    if key not in _walkmaps:
        repo = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
        dirs = [args.navigation] if args.navigation else [
            os.path.join(repo, "data", "navigation"),
            os.path.join(repo, "build", "linux-release", "bin", "navigation"),
            os.path.join(repo, "build", "linux-debug", "bin", "navigation"),
            "navigation",
        ]
        _walkmaps[key] = None
        for d in dirs:
            path = os.path.join(d, "scenery_%s.txt" % planet)
            if os.path.isfile(path):
                started = time.monotonic()
                m = WalkMap(path, origin, args.radius, ground)
                if len(m.reachable) < 10:
                    print("problem: the bots' spawn at %.0f, %.0f is walled in on the walk map from %s; "
                          "they walk straight instead" % (origin[0], origin[2], path), flush=True)
                else:
                    _walkmaps[key] = m
                    print("Using %s to walk round walls (%d wall cells, %d reachable, %.1f s)"
                          % (path, m.walls, len(m.reachable), time.monotonic() - started), flush=True)
                break
        else:
            print("problem: no scenery_%s.txt found (%s): the bots walk straight through walls. "
                  "Make it with tools/client/scenery.py (data/navigation/README.md) or give the "
                  "folder with --navigation." % (planet, ", ".join(dirs)), flush=True)
    return _walkmaps[key]


# --- Statistics ------------------------------------------------------------------


class Stats:
    def __init__(self):
        self.started = time.monotonic()
        self.bytes_in = self.bytes_out = 0
        self.packets_in = self.packets_out = 0
        self.messages_in = 0
        self.resends = self.out_of_order = self.duplicates = 0
        self.moves = self.chats = 0
        self.logins_ok = self.logins_failed = self.drops = self.abandoned = 0
        self.login_times = []
        self.rtts = []
        self.errors = {}
        self.states = {}

    def note_error(self, text):
        if text not in self.errors:
            print("problem: %s" % text, flush=True)
        self.errors[text] = self.errors.get(text, 0) + 1

    def set_state(self, bot, state):
        self.states[bot] = state

    def count(self, state):
        return sum(1 for s in self.states.values() if s == state)


def percentile(values, p):
    if not values:
        return 0.0
    ordered = sorted(values)
    return ordered[min(len(ordered) - 1, int(len(ordered) * p))]


class Reporter:
    COLUMNS = ["time_s", "online", "logging_in", "logins_ok", "logins_failed", "drops",
               "abandoned", "login_avg_s", "login_p95_s", "rtt_avg_ms", "rtt_p95_ms", "rtt_max_ms",
               "kb_in_per_s", "kb_out_per_s", "msgs_in_per_s", "moves_per_s", "resends"]

    def __init__(self, stats, interval, csv_path):
        self.stats = stats
        self.interval = interval
        self.last = None
        self.csv_file = None
        self.csv = None
        if csv_path:
            self.csv_file = open(csv_path, "w", newline="")
            self.csv = csv.writer(self.csv_file)
            self.csv.writerow(self.COLUMNS)

    def snapshot(self):
        s = self.stats
        return dict(t=time.monotonic(), bytes_in=s.bytes_in, bytes_out=s.bytes_out,
                    msgs=s.messages_in, moves=s.moves)

    def report(self, final=False):
        s = self.stats
        now = self.snapshot()
        last = self.last or dict(t=s.started, bytes_in=0, bytes_out=0, msgs=0, moves=0)
        span = max(now["t"] - last["t"], 0.001)
        self.last = now
        logins = s.login_times[-200:]
        rtts, s.rtts = s.rtts, []
        row = [
            round(now["t"] - s.started), s.count("online"), s.count("login"),
            s.logins_ok, s.logins_failed, s.drops, s.abandoned,
            round(statistics.mean(logins), 2) if logins else 0,
            round(percentile(logins, 0.95), 2),
            round(statistics.mean(rtts), 1) if rtts else 0,
            round(percentile(rtts, 0.95), 1),
            round(max(rtts), 1) if rtts else 0,
            round((now["bytes_in"] - last["bytes_in"]) / span / 1024, 1),
            round((now["bytes_out"] - last["bytes_out"]) / span / 1024, 1),
            round((now["msgs"] - last["msgs"]) / span),
            round((now["moves"] - last["moves"]) / span, 1),
            s.resends,
        ]
        print("[%5ds] online %d  logging in %d  logins ok %d failed %d  drops %d  abandoned %d  "
              "login %.1fs (p95 %.1fs)  rtt %.0fms (p95 %.0f, max %.0f)  "
              "in %.1f KB/s  out %.1f KB/s  %d msgs/s  %.1f moves/s  resends %d"
              % tuple(row), flush=True)
        if self.csv:
            self.csv.writerow(row)
            self.csv_file.flush()
        if final:
            if s.errors:
                print("\nProblems seen (count):")
                for text, count in sorted(s.errors.items(), key=lambda kv: -kv[1]):
                    print("  %5d  %s" % (count, text))
            if self.csv_file:
                self.csv_file.close()

    async def run(self):
        while True:
            await asyncio.sleep(self.interval)
            self.report()


# --- A bot -----------------------------------------------------------------------


def bot_account(prefix, index):
    return "%s%03d" % (prefix, index)


class Bot:
    def __init__(self, index, args, stats):
        self.index = index
        self.args = args
        self.stats = stats
        self.account = bot_account(args.prefix, index)
        self.verbose = args.verbose
        self.rng = random.Random(index * 7919 + int(time.time()))
        self.inbox = None
        self.object_id = 0
        self.position = (0.0, 0.0, 0.0)
        self.move_count = 0
        self.command_seq = 0
        self.ground = None
        self.walkmap = None

    def log(self, text):
        if self.verbose:
            print("%s: %s" % (self.account, text), flush=True)

    def _collect(self, opcode, body):
        if self.inbox is not None:
            self.inbox.put_nowait((opcode, body))

    async def _expect(self, wanted, session, timeout):
        """Waits for any of the wanted opcodes; returns (opcode, body)."""
        deadline = time.monotonic() + timeout
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise BotError("timed out waiting for %s" % " / ".join("0x%08X" % w for w in wanted))
            get = asyncio.ensure_future(self.inbox.get())
            done, _ = await asyncio.wait([get, session.closed], timeout=remaining,
                                         return_when=asyncio.FIRST_COMPLETED)
            if get not in done:
                get.cancel()
                if session.closed.done():
                    raise BotError("%s: %s" % (session.name, session.closed.result()))
                continue
            opcode, body = get.result()
            if opcode == MSG_ERROR:
                r = Reader(body)
                kind, text = r.astr(), r.astr()
                raise BotError("server error: %s %s" % (kind, text))
            if opcode in wanted:
                return opcode, body

    async def login(self):
        """LoginServer: returns (session, token, character id, galaxy address, port).

        The session must stay open until the ConnectionServer has accepted
        the token: the LoginServer marks the account logged out when it
        closes, as it does for the game client."""
        a = self.args
        self.inbox = asyncio.Queue()
        session = SoeSession(self.stats, self._collect, "LoginServer")
        await session.open(a.host, a.port, a.timeout)
        try:
            session.send(message(4, MSG_LOGIN_CLIENT_ID,
                                 astr(self.account) + astr(a.password) + astr(CLIENT_VERSION)))
            token = characters = clusters = None
            while token is None or characters is None or clusters is None:
                opcode, body = await self._expect(
                    (MSG_LOGIN_CLIENT_TOKEN, MSG_ENUMERATE_CHARACTER_ID, MSG_LOGIN_CLUSTER_STATUS),
                    session, a.timeout)
                r = Reader(body)
                if opcode == MSG_LOGIN_CLIENT_TOKEN:
                    token = r.raw(r.take("<I"))
                    if a.abandon and self.rng.random() < a.abandon:
                        # Quit while the LoginServer is still fetching the
                        # server and character lists, like a player closing
                        # the client at the login screen.
                        raise Abandoned()
                elif opcode == MSG_ENUMERATE_CHARACTER_ID:
                    characters = []
                    for _ in range(r.take("<I")):
                        name = r.ustr()
                        _crc, char_id, galaxy, _ = r.take("<IQII")
                        characters.append((name, char_id, galaxy))
                else:
                    clusters = {}
                    for _ in range(r.take("<I")):
                        galaxy = r.take("<I")
                        address = r.astr()
                        port, _ping, _pop, _a, _chars, _b, status = r.take("<HHIIIII")
                        r.take("<B")
                        clusters[galaxy] = (address, port, status)
            if not characters:
                raise BotError("account %s has no character (run setup.sh add-bots)" % self.account)
            name, char_id, galaxy = characters[0]
            if galaxy not in clusters:
                raise BotError("galaxy %d of %s is not in the server list" % (galaxy, name))
            address, port, status = clusters[galaxy]
            if status != 2:
                raise BotError("galaxy is not online (status %d)" % status)
        except BaseException:
            session.close()
            raise
        if a.connection_host:
            address = a.connection_host
        account_id = struct.unpack_from("<I", token, len(token) - 4)[0]
        self.log("logged in as account %d, character %s (%d), galaxy at %s:%d"
                 % (account_id, name, char_id, address, port))
        return session, token, char_id, address, port

    async def enter_world(self, login_session, token, char_id, address, port):
        a = self.args
        self.inbox = asyncio.Queue()
        session = SoeSession(self.stats, self._collect, "ConnectionServer")
        try:
            await session.open(address, port, a.timeout)
            session.send(message(3, MSG_CLIENT_ID,
                                 struct.pack("<II", 0, len(token)) + token + astr(CLIENT_VERSION)))
            await self._expect((MSG_CLIENT_PERMISSIONS,), session, a.timeout)
            login_session.close()
            session.send(message(2, MSG_SELECT_CHARACTER, struct.pack("<Q", char_id)))
            _, body = await self._expect((MSG_CMD_START_SCENE,), session, a.zone_timeout)
            r = Reader(body)
            r.take("<B")
            self.object_id = r.take("<Q")
            terrain = r.astr()
            self.position = r.take("<fff")
            self.ground = heightmap_for(terrain, a)
            self.walkmap = walkmap_for(terrain, self.position, a, self.ground)
            session.send(message(1, MSG_CMD_SCENE_READY))
            self.log("in the world on %s at %.0f, %.0f" % (terrain, self.position[0], self.position[2]))
        except BaseException:
            login_session.close()
            session.close()
            raise
        # From here on, messages are only counted.
        self.inbox = None
        return session

    def send_move(self, session, pos, heading, speed):
        if self.ground:
            # Stand on the ground, not at the spawn point's height (the
            # client puts its player on the terrain; the bots can't see it).
            pos[1] = self.ground.height(pos[0], pos[2])
        self.move_count += 1
        half = heading / 2.0
        body = struct.pack("<IIQ", 0x23, OC_DATA_TRANSFORM, self.object_id)
        body += struct.pack("<II", int(time.monotonic() * 1000) & 0xFFFFFFFF, self.move_count)
        body += struct.pack("<ffff", 0.0, math.sin(half), 0.0, math.cos(half))
        body += struct.pack("<ffff", pos[0], pos[1], pos[2], speed)
        session.send(message(5, MSG_OBJ_CONTROLLER, body))
        self.stats.moves += 1

    def send_chat(self, session, text):
        self.command_seq += 1
        body = struct.pack("<IIQ", 0x23, OC_COMMAND_QUEUE_ENQUEUE, self.object_id)
        body += struct.pack("<IIIQ", 0, self.command_seq, CMD_SPATIAL_CHAT_INTERNAL, 0)
        body += ustr("0 0 0 0 0 " + text)
        session.send(message(5, MSG_OBJ_CONTROLLER, body))
        self.stats.chats += 1

    async def play(self, session, stop_at):
        """Walks between random points near the spawn until stop_at (0: no
        limit) or a drop. Returns True when it stopped on time."""
        a = self.args
        origin = self.position
        pos = list(origin)
        self.send_move(session, pos, 0.0, 0.0)  # onto the ground straight away
        walkmap = self.walkmap
        waypoints = []
        pause_until = 0.0
        next_chat = time.monotonic() + (self.rng.uniform(0, a.chat_every) if a.chat_every else 1e18)
        while not session.closed.done():
            now = time.monotonic()
            if stop_at and now >= stop_at:
                return True
            if now >= next_chat:
                self.send_chat(session, self.rng.choice(CHAT_LINES))
                next_chat = now + a.chat_every * self.rng.uniform(0.5, 1.5)
            if a.radius > 0 and now >= pause_until:
                if not waypoints:
                    if walkmap:
                        goal = walkmap.random_target(self.rng, walkmap.origin, a.radius)
                        waypoints = walkmap.path(pos[0], pos[2], goal)
                        if not waypoints:  # off the map or walled in: straight there
                            waypoints = [walkmap.centre(goal)]
                    else:
                        angle = self.rng.uniform(0, 2 * math.pi)
                        dist = a.radius * math.sqrt(self.rng.random())
                        waypoints = [(origin[0] + dist * math.cos(angle), origin[2] + dist * math.sin(angle))]
                step = RUN_SPEED * a.move_interval
                heading = 0.0
                # Along the way, round corners within the step.
                while waypoints and step > 0:
                    dx, dz = waypoints[0][0] - pos[0], waypoints[0][1] - pos[2]
                    dist = math.hypot(dx, dz)
                    if dist > 1e-6:
                        heading = math.atan2(dx, dz)
                    if dist <= step:
                        pos[0], pos[2] = waypoints.pop(0)
                        step -= dist
                    else:
                        pos[0] += dx / dist * step
                        pos[2] += dz / dist * step
                        step = 0
                if waypoints:
                    self.send_move(session, pos, heading, RUN_SPEED)
                else:
                    self.send_move(session, pos, heading, 0.0)
                    # Stand around for a bit now and then, like players do.
                    if self.rng.random() < 0.3:
                        pause_until = now + self.rng.uniform(2, 10)
            try:
                await asyncio.wait_for(asyncio.shield(session.closed),
                                       a.move_interval * self.rng.uniform(0.9, 1.1))
            except asyncio.TimeoutError:
                pass
        return False

    async def nap(self, stop_event, seconds):
        try:
            await asyncio.wait_for(stop_event.wait(), seconds)
        except asyncio.TimeoutError:
            pass

    async def run(self, stop_event):
        a = self.args
        while not stop_event.is_set():
            self.stats.set_state(self.index, "login")
            started = time.monotonic()
            try:
                session = await self.enter_world(*await self.login())
            except Abandoned:
                self.stats.abandoned += 1
                self.stats.set_state(self.index, "offline")
                await self.nap(stop_event, self.rng.uniform(1, 3))
                continue
            except BotError as exc:
                self.stats.logins_failed += 1
                self.stats.note_error(str(exc))
                self.stats.set_state(self.index, "failed")
                self.log("login failed: %s" % exc)
                if not a.retry:
                    return
                await self.nap(stop_event, a.retry_delay * self.rng.uniform(0.8, 1.2))
                continue
            self.stats.logins_ok += 1
            self.stats.login_times.append(time.monotonic() - started)
            self.stats.set_state(self.index, "online")

            churn_at = time.monotonic() + a.churn * self.rng.uniform(0.5, 1.5) if a.churn else 0
            play = asyncio.ensure_future(self.play(session, churn_at))
            stopper = asyncio.ensure_future(stop_event.wait())
            try:
                await asyncio.wait([play, stopper], return_when=asyncio.FIRST_COMPLETED)
            finally:
                stopper.cancel()
                if not play.done():
                    play.cancel()
                session.close()
            churned = play.done() and not play.cancelled() and play.result()
            self.stats.set_state(self.index, "offline")
            if stop_event.is_set():
                return
            if churned:
                # Logged out on purpose; come back after a short break.
                await self.nap(stop_event, self.rng.uniform(2, 10))
                continue
            reason = session.closed.result() if session.closed.done() else "?"
            self.stats.drops += 1
            self.stats.note_error("dropped: %s" % reason)
            self.log("dropped: %s" % reason)
            if not a.retry:
                return
            await self.nap(stop_event, a.retry_delay * self.rng.uniform(0.8, 1.2))


# --- Main ------------------------------------------------------------------------


async def main_async(args):
    stats = Stats()
    stop_event = asyncio.Event()
    loop = asyncio.get_event_loop()
    for sig in (signal.SIGINT, signal.SIGTERM):
        try:
            loop.add_signal_handler(sig, stop_event.set)
        except (NotImplementedError, RuntimeError):
            pass  # Windows: Ctrl-C raises KeyboardInterrupt instead

    if args.duration:
        loop.call_later(args.duration, stop_event.set)
    reporter = Reporter(stats, args.report, args.csv)
    reporter_task = asyncio.ensure_future(reporter.run())

    print("Starting %d bot(s): accounts %s..%s, %.1f logins/s, against %s:%d"
          % (args.count, bot_account(args.prefix, args.first),
             bot_account(args.prefix, args.first + args.count - 1),
             args.login_rate, args.host, args.port), flush=True)
    tasks = []
    for i in range(args.count):
        if stop_event.is_set():
            break
        bot = Bot(args.first + i, args, stats)
        tasks.append(asyncio.ensure_future(bot.run(stop_event)))
        await bot.nap(stop_event, 1.0 / args.login_rate)

    if tasks:
        waiter = asyncio.ensure_future(asyncio.gather(*tasks, return_exceptions=True))
        stopper = asyncio.ensure_future(stop_event.wait())
        await asyncio.wait([waiter, stopper], return_when=asyncio.FIRST_COMPLETED)
        stopper.cancel()
        if not waiter.done():
            print("Stopping: logging the bots out...", flush=True)
            await asyncio.wait([waiter], timeout=5)
            for task in tasks:
                task.cancel()  # bots still logging in
            await asyncio.wait([waiter], timeout=5)
        await asyncio.sleep(0.5)  # let the disconnect packets go out
        if waiter.done() and not waiter.cancelled():
            for result in waiter.result():
                if isinstance(result, BaseException) and not isinstance(result, asyncio.CancelledError):
                    stats.note_error("bot crashed: %r" % result)
    reporter_task.cancel()
    reporter.report(final=True)
    return 0 if stats.logins_ok else 1


def parse_args(argv):
    p = argparse.ArgumentParser(
        description="Log in many headless bots to load-test the MMOServer.",
        epilog="Accounts and characters: sudo ./mmoserverdb/setup.sh add-bots COUNT. "
               "Raise the LoginServer's login limits first (see tools/stressbot/README.md).")
    p.add_argument("--host", default="127.0.0.1", help="LoginServer address (default 127.0.0.1)")
    p.add_argument("--port", type=int, default=44990, help="LoginServer port (default 44990)")
    p.add_argument("--connection-host",
                   help="use this ConnectionServer address instead of the one the LoginServer gives")
    p.add_argument("-n", "--count", type=int, default=10, help="number of bots (default 10)")
    p.add_argument("--first", type=int, default=1, help="number of the first bot account (default 1)")
    p.add_argument("--prefix", default="stressbot", help="bot account name prefix (default stressbot)")
    p.add_argument("--password", default=os.environ.get("STRESSBOT_PASSWORD"),
                   help="the bots' password (or set STRESSBOT_PASSWORD)")
    p.add_argument("--login-rate", type=float, default=1.0,
                   help="new bots started per second (default 1)")
    p.add_argument("-d", "--duration", type=float, default=0,
                   help="seconds to run, then log out (default: until Ctrl-C)")
    p.add_argument("--radius", type=float, default=50,
                   help="metres bots roam from where they spawned; 0 stands still (default 50)")
    p.add_argument("--move-interval", type=float, default=1.0,
                   help="seconds between position updates while moving (default 1)")
    p.add_argument("--heightmaps",
                   help="folder with the zones' .hmpw heightmaps, so bots walk on the ground "
                        "(default: this checkout's data/heightmaps or build/*/bin/heightmaps)")
    p.add_argument("--navigation",
                   help="folder with scenery_<planet>.txt (tools/client/scenery.py), so bots walk "
                        "round walls (default: this checkout's data/navigation or build/*/bin/navigation)")
    p.add_argument("--through-walls", action="store_true",
                   help="walk in straight lines, ignoring walls (as before; no scenery needed)")
    p.add_argument("--chat-every", type=float, default=0,
                   help="each bot says something about this often, in seconds (default never)")
    p.add_argument("--churn", type=float, default=0,
                   help="each bot logs out and back in about this often, in seconds (default never)")
    p.add_argument("--abandon", type=float, default=0,
                   help="this share of logins (0-1) quit part way through, as if the player "
                        "closed the client at the login screen (default 0)")
    p.add_argument("--no-retry", dest="retry", action="store_false",
                   help="don't log a bot back in after a failed login or a drop")
    p.add_argument("--retry-delay", type=float, default=15, help="seconds before a retry (default 15)")
    p.add_argument("--timeout", type=float, default=30, help="seconds to wait for each login step")
    p.add_argument("--zone-timeout", type=float, default=60,
                   help="seconds to wait for the zone to load the character (default 60)")
    p.add_argument("--report", type=float, default=10, help="seconds between summaries (default 10)")
    p.add_argument("--csv", help="also write the summaries to this CSV file")
    p.add_argument("-v", "--verbose", action="store_true", help="log each bot's steps")
    args = p.parse_args(argv)
    if not args.password:
        p.error("give the bots' password with --password or STRESSBOT_PASSWORD")
    if not 0 <= args.abandon < 1:
        p.error("--abandon takes a share from 0 to below 1, such as 0.2")
    if args.count < 1 or args.login_rate <= 0 or args.move_interval <= 0:
        p.error("--count, --login-rate and --move-interval must be positive")
    return args


def main(argv=None):
    args = parse_args(sys.argv[1:] if argv is None else argv)
    try:
        return asyncio.run(main_async(args))
    except KeyboardInterrupt:
        return 130


if __name__ == "__main__":
    sys.exit(main())
