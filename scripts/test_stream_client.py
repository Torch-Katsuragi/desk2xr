import json
import socket
import struct
import sys
import threading
import time
import urllib.request

HOST = "127.0.0.1"
TCP_PORT = 49152
UDP_PORT = 49153
PIN = "246810"


def test_udp_discovery() -> None:
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(3.0)
    sock.sendto(b"KOKAGE_DESK_DISCOVER", (HOST, UDP_PORT))
    data, addr = sock.recvfrom(1024)
    sock.close()
    info = json.loads(data.decode("utf-8"))
    assert info["port"] == TCP_PORT
    print(f"PASS UDP discovery from {addr}: {info}")


def pair_and_get_sources() -> tuple[str, dict]:
    req = urllib.request.Request(
        f"http://{HOST}:{TCP_PORT}/api/pair",
        data=json.dumps({"pin": PIN, "device_name": "test-client"}).encode("utf-8"),
        headers={"Content-Type": "application/json"},
        method="POST",
    )
    with urllib.request.urlopen(req, timeout=5) as r:
        res = json.loads(r.read().decode("utf-8"))
    assert res.get("ok") and res.get("token")
    token = res["token"]
    print(f"PASS /api/pair token={token[:8]}...")

    req2 = urllib.request.Request(
        f"http://{HOST}:{TCP_PORT}/api/sources",
        headers={"Authorization": f"Bearer {token}"},
    )
    with urllib.request.urlopen(req2, timeout=5) as r:
        sources = json.loads(r.read().decode("utf-8"))
    print(f"PASS /api/sources: {len(sources['monitors'])} monitors, {len(sources['windows'])} windows")
    return token, sources


def recv_exact(sock: socket.socket, n: int) -> bytes:
    buf = bytearray()
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            raise EOFError("stream closed")
        buf.extend(chunk)
    return bytes(buf)


def stream_worker(label: str, token: str, src_type: str, src_id: str, results: dict) -> None:
    sock = socket.create_connection((HOST, TCP_PORT), timeout=5.0)
    req = (
        f"GET /stream?type={src_type}&id={src_id}&fps=60&bitrate=20000000&token={token} HTTP/1.1\r\n"
        f"Host: {HOST}:{TCP_PORT}\r\n\r\n"
    ).encode("ascii")
    sock.sendall(req)

    hdr_buf = bytearray()
    while b"\r\n\r\n" not in hdr_buf:
        chunk = sock.recv(1024)
        if not chunk:
            raise EOFError("no http header")
        hdr_buf.extend(chunk)
    idx = hdr_buf.find(b"\r\n\r\n")
    http_head = hdr_buf[:idx].decode("ascii", "replace")
    assert "200 OK" in http_head, f"{label}: {http_head}"

    extra = bytes(hdr_buf[idx + 4 :])
    frames = 0
    keyframes = 0
    dims = set()

    def read_n(n: int) -> bytes:
        nonlocal extra
        if len(extra) >= n:
            out = extra[:n]
            extra = extra[n:]
            return out
        out = bytearray(extra)
        extra = b""
        out.extend(recv_exact(sock, n - len(out)))
        return bytes(out)

    t0 = time.monotonic()
    while frames < 15 and (time.monotonic() - t0) < 5.0:
        hdr = read_n(24)
        magic, flags, w, h, _res, _pts, plen = struct.unpack("<IHHHHQI", hdr)
        assert magic == 0x4B445631, f"{label}: bad magic {hex(magic)}"
        payload = read_n(plen)
        assert len(payload) == plen
        frames += 1
        if flags & 1:
            keyframes += 1
        dims.add((w, h))

    # Test sending REQUEST_IDR packet
    kdi = struct.pack("<IHhff", 0x4B444931, 1, 0, 0.5, 0.5)
    sock.sendall(kdi)
    sock.close()
    results[label] = {"frames": frames, "keyframes": keyframes, "dims": list(dims)}


def main() -> int:
    test_udp_discovery()
    token, sources = pair_and_get_sources()
    mons = sources["monitors"]
    wins = sources["windows"]
    assert len(mons) >= 1

    targets = [("Monitor0", "monitor", mons[0]["id"])]
    if len(mons) >= 2:
        targets.append(("Monitor1", "monitor", mons[1]["id"]))
    if len(wins) >= 1:
        targets.append(("Window0", "window", wins[0]["id"]))

    results = {}
    threads = [
        threading.Thread(target=stream_worker, args=(lbl, token, t, i, results))
        for (lbl, t, i) in targets
    ]
    for th in threads:
        th.start()
    for th in threads:
        th.join()

    for lbl, info in results.items():
        print(f"PASS stream {lbl}: {info}")
        assert info["frames"] >= 10 and info["keyframes"] >= 1
    print("ALL INTEGRATION TESTS PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
