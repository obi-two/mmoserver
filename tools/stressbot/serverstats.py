#!/usr/bin/env python3
"""Record how hard the servers work while stressbot runs.

Run this on the server machine (Linux), next to a stressbot run:

    python3 tools/stressbot/serverstats.py --csv server.csv

Every --interval seconds it prints one line per server process and writes
the same numbers to the CSV: CPU use, memory, threads, the UDP receive
queue and drops on the server's own sockets, and the machine's UDP traffic.
It also counts warnings in the servers' logs (MessageFactory heap warnings,
out-of-order packets, errors). Ctrl+C prints a summary (average and peak for
each server).

It only reads /proc and the log files, so it needs no extra packages and
doesn't slow the servers down. Run it as the user that runs the servers
(or with sudo) so it can see their sockets.
"""

import argparse
import csv
import glob
import os
import re
import signal
import sys
import time

TICKS = os.sysconf("SC_CLK_TCK")
PAGE = os.sysconf("SC_PAGE_SIZE")
REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SERVER_EXES = ("ConnectionServer", "LoginServer", "ChatServer", "PingServer", "ZoneServer")

# Log lines worth counting, by the name shown in the output.
LOG_PATTERNS = {
    "heap_warn": re.compile(r"MessageFactory Heap"),
    # zone <-> ConnectionServer sequence trouble (KNOWN_ISSUES #69)
    "out_of_order": re.compile(r"Out-Of-Order", re.I),
    "errors": re.compile(r"error|fail|exception|assert", re.I),
}


def read(path):
    try:
        with open(path) as f:
            return f.read()
    except OSError:
        return None


def exe_name(pid):
    cmdline = (read(f"/proc/{pid}/cmdline") or "").split("\0")
    return os.path.basename(cmdline[0]) if cmdline and cmdline[0] else ""


def the_server(pid):
    """The server process itself: pid, or the server started under it.

    server.sh's debug windows run the servers under gdb, so its pid file
    holds gdb's pid; the server is gdb's child."""
    if exe_name(pid) in SERVER_EXES:
        return pid
    children = {}
    for entry in os.listdir("/proc"):
        if entry.isdigit():
            stat = read(f"/proc/{entry}/stat")
            if stat:
                ppid = int(stat[stat.rindex(")") + 2:].split()[1])
                children.setdefault(ppid, []).append(int(entry))
    todo = list(children.get(pid, []))
    while todo:
        child = todo.pop(0)
        if exe_name(child) in SERVER_EXES:
            return child
        todo.extend(children.get(child, []))
    return None


def find_servers(run_dir):
    """name -> pid, from server.sh's pid files, else from the process list."""
    servers = {}
    for pid_file in sorted(glob.glob(os.path.join(run_dir, "*.pid"))):
        pid = (read(pid_file) or "").strip()
        if not pid.isdigit() or not os.path.isdir(f"/proc/{pid}"):
            continue
        server = the_server(int(pid))
        if server:
            servers[os.path.basename(pid_file)[:-4]] = server
    if servers:
        return servers
    for entry in os.listdir("/proc"):
        if not entry.isdigit():
            continue
        cmdline = (read(f"/proc/{entry}/cmdline") or "").split("\0")
        exe = os.path.basename(cmdline[0]) if cmdline else ""
        if exe not in SERVER_EXES:
            continue
        name = exe.replace("Server", "").lower()
        if exe == "ZoneServer" and "--ZoneName" in cmdline:
            name = cmdline[cmdline.index("--ZoneName") + 1]
        servers[name] = int(entry)
    return servers


def udp_sockets():
    """socket inode -> (local port, rx queue bytes, drops) for all UDP sockets."""
    sockets = {}
    for path in ("/proc/net/udp", "/proc/net/udp6"):
        for line in (read(path) or "").splitlines()[1:]:
            parts = line.split()
            if len(parts) < 13:
                continue
            port = int(parts[1].rsplit(":", 1)[1], 16)
            rx_queue = int(parts[4].split(":")[1], 16)
            sockets[parts[9]] = (port, rx_queue, int(parts[12]))
    return sockets


def socket_inodes(pid):
    inodes = []
    try:
        for fd in os.listdir(f"/proc/{pid}/fd"):
            try:
                target = os.readlink(f"/proc/{pid}/fd/{fd}")
            except OSError:
                continue
            if target.startswith("socket:["):
                inodes.append(target[8:-1])
    except OSError:
        pass
    return inodes


def udp_counters():
    """The machine's UDP totals from /proc/net/snmp."""
    lines = [l.split() for l in (read("/proc/net/snmp") or "").splitlines() if l.startswith("Udp:")]
    if len(lines) < 2:
        return {}
    return dict(zip(lines[0][1:], (int(v) for v in lines[1][1:])))


class Proc:
    def __init__(self, name, pid):
        self.name, self.pid = name, pid
        self.last_cpu = None
        self.samples = []

    def sample(self, now, sockets):
        stat = read(f"/proc/{self.pid}/stat")
        if not stat:
            return None
        fields = stat[stat.rindex(")") + 2:].split()
        cpu_ticks = int(fields[11]) + int(fields[12])
        threads = int(fields[17])
        rss_mb = int(fields[21]) * PAGE / 2**20
        cpu = None
        if self.last_cpu:
            t0, c0 = self.last_cpu
            cpu = 100.0 * (cpu_ticks - c0) / TICKS / max(now - t0, 1e-6)
        self.last_cpu = (now, cpu_ticks)
        ports, rx_queue, drops = [], 0, 0
        for inode in socket_inodes(self.pid):
            if inode in sockets:
                port, rxq, d = sockets[inode]
                ports.append(port)
                rx_queue += rxq
                drops += d
        row = {"cpu": cpu, "rss_mb": rss_mb, "threads": threads,
               "udp_rx_queue": rx_queue, "udp_drops": drops, "ports": ports}
        if cpu is not None:
            self.samples.append(row)
        return row


class LogWatcher:
    """Counts matching lines added to the servers' logs since we started."""

    def __init__(self, log_dir):
        self.log_dir = log_dir
        self.offsets = {}
        self.counts = {}
        for path in self._files():
            self.offsets[path] = os.path.getsize(path)

    def _files(self):
        return glob.glob(os.path.join(self.log_dir, "*.out")) + glob.glob(os.path.join(self.log_dir, "*.log"))

    def poll(self):
        for path in self._files():
            name = os.path.basename(path).rsplit(".", 1)[0]
            try:
                size = os.path.getsize(path)
                start = self.offsets.get(path, 0)
                if size < start:  # log rotated or server restarted
                    start = 0
                with open(path, "rb") as f:
                    f.seek(start)
                    data = f.read(size - start)
                self.offsets[path] = size
            except OSError:
                continue
            for line in data.decode("utf-8", "replace").splitlines():
                for key, pattern in LOG_PATTERNS.items():
                    if pattern.search(line):
                        counts = self.counts.setdefault(name, dict.fromkeys(LOG_PATTERNS, 0))
                        counts[key] += 1
        return self.counts


def fmt(v, spec):
    return "-" if v is None else format(v, spec)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--preset", default=None,
                   help="build preset whose run/ and logs/ to use (default: linux-release, else linux-debug)")
    p.add_argument("--bin-dir", help="server bin directory (overrides --preset)")
    p.add_argument("--interval", type=float, default=5.0, help="seconds between samples (default 5)")
    p.add_argument("--duration", type=float, default=0, help="stop after this many seconds (default: until Ctrl+C)")
    p.add_argument("--csv", help="write one row per server per sample to this file")
    args = p.parse_args()

    if not sys.platform.startswith("linux"):
        sys.exit("serverstats only works on Linux (it reads /proc)")
    bin_dir = args.bin_dir
    if not bin_dir:
        presets = [args.preset] if args.preset else ["linux-release", "linux-debug"]
        candidates = [os.path.join(REPO, "build", pr, "bin") for pr in presets]
        bin_dir = next((c for c in candidates if glob.glob(os.path.join(c, "run", "*.pid"))), candidates[0])
    run_dir, log_dir = os.path.join(bin_dir, "run"), os.path.join(bin_dir, "logs")

    servers = find_servers(run_dir)
    if not servers:
        sys.exit("no running servers found (start them with ./server.sh start)")
    print(f"Watching {', '.join(f'{n} ({pid})' for n, pid in servers.items())}; logs in {log_dir}")
    procs = {name: Proc(name, pid) for name, pid in servers.items()}
    logs = LogWatcher(log_dir)

    writer = None
    csv_file = None
    if args.csv:
        csv_file = open(args.csv, "w", newline="")
        writer = csv.writer(csv_file)
        writer.writerow(["time", "elapsed_s", "server", "pid", "cpu_pct", "rss_mb", "threads",
                         "udp_rx_queue", "udp_drops", "heap_warn", "out_of_order", "errors",
                         "host_udp_in_per_s", "host_udp_out_per_s", "host_udp_rcvbuf_errors", "load1"])

    stop = False

    def on_signal(*_):
        nonlocal stop
        stop = True
    signal.signal(signal.SIGINT, on_signal)
    signal.signal(signal.SIGTERM, on_signal)

    start = time.monotonic()
    last_udp = (start, udp_counters())
    first_udp = last_udp[1]
    gone = set()
    while not stop:
        now = time.monotonic()
        sockets = udp_sockets()
        udp = udp_counters()
        dt = max(now - last_udp[0], 1e-6)
        udp_in = (udp.get("InDatagrams", 0) - last_udp[1].get("InDatagrams", 0)) / dt
        udp_out = (udp.get("OutDatagrams", 0) - last_udp[1].get("OutDatagrams", 0)) / dt
        rcvbuf_errors = udp.get("RcvbufErrors", 0) - first_udp.get("RcvbufErrors", 0)
        last_udp = (now, udp)
        load1 = float((read("/proc/loadavg") or "0").split()[0])
        counts = logs.poll()
        elapsed = now - start
        lines = []
        for name, proc in procs.items():
            row = proc.sample(now, sockets)
            if row is None:
                if name not in gone:
                    print(f"!! {name} (pid {proc.pid}) is no longer running")
                    gone.add(name)
                continue
            c = counts.get(name, dict.fromkeys(LOG_PATTERNS, 0))
            if row["cpu"] is not None:
                lines.append(f"{name:>10} cpu {row['cpu']:5.1f}%  mem {row['rss_mb']:7.1f} MB  "
                             f"thr {row['threads']:3d}  rxq {row['udp_rx_queue']:7d}  drops {row['udp_drops']:4d}  "
                             f"heap-warn {c['heap_warn']}  out-of-order {c['out_of_order']}  errors {c['errors']}")
                if writer:
                    writer.writerow([time.strftime("%H:%M:%S"), f"{elapsed:.0f}", name, proc.pid,
                                     f"{row['cpu']:.1f}", f"{row['rss_mb']:.1f}", row["threads"],
                                     row["udp_rx_queue"], row["udp_drops"], c["heap_warn"], c["out_of_order"],
                                     c["errors"], f"{udp_in:.0f}", f"{udp_out:.0f}", rcvbuf_errors, load1])
        if lines:
            print(f"[{time.strftime('%H:%M:%S')}] {elapsed:5.0f}s  load {load1:.2f}  "
                  f"udp in {udp_in:.0f}/s out {udp_out:.0f}/s  rcvbuf errors {rcvbuf_errors}")
            print("\n".join(lines), flush=True)
        if csv_file:
            csv_file.flush()
        if args.duration and elapsed >= args.duration:
            break
        deadline = now + args.interval
        while not stop and time.monotonic() < deadline:
            time.sleep(min(0.2, deadline - time.monotonic()) if deadline > time.monotonic() else 0)

    print("\nSummary (average / peak):")
    counts = logs.counts
    for name, proc in procs.items():
        s = proc.samples
        if not s:
            continue
        cpu = [r["cpu"] for r in s]
        rss = [r["rss_mb"] for r in s]
        rxq = [r["udp_rx_queue"] for r in s]
        c = counts.get(name, dict.fromkeys(LOG_PATTERNS, 0))
        print(f"{name:>10} cpu {sum(cpu)/len(cpu):5.1f}% / {max(cpu):5.1f}%  "
              f"mem {sum(rss)/len(rss):7.1f} / {max(rss):7.1f} MB  rxq peak {max(rxq)}  "
              f"drops {s[-1]['udp_drops']}  heap-warn {c['heap_warn']}  out-of-order {c['out_of_order']}  errors {c['errors']}"
              + ("  (STOPPED)" if name in gone else ""))
    if csv_file:
        csv_file.close()
        print(f"CSV written to {args.csv}")


if __name__ == "__main__":
    main()
