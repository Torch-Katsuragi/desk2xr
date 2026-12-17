import argparse
import hashlib
import hmac
import ipaddress
import json
import re
import socket
import struct
import sys
import threading
import time
import urllib.request

from cryptography.hazmat.primitives.ciphers.aead import AESGCM

KDV1_MAGIC = 0x4B445631
KDV2_MAGIC = 0x4B445632
KDE2_MAGIC = 0x4B444532
KUE2_MAGIC = 0x4B554532
D2X_PROTO_VER_2 = 2
D2X_DIR_C2H = 0
D2X_CHAN_FEEDBACK = 1
D2X_TYPE_FEEDBACK_METRICS = 1


def is_cgnat_ip(host: str) -> bool:
    try:
        ip = ipaddress.ip_address(host)
        return isinstance(ip, ipaddress.IPv4Address) and ip in ipaddress.ip_network("100.64.0.0/10")
    except ValueError:
        return host.lower().endswith(".ts.net")


def derive_v2_channel_key(token: str, nonce_hex: str, direction: int, chan: int) -> bytes:
    salt = f"Desk2XR-v2-Salt|{nonce_hex}".encode("ascii")
    prk = hmac.new(salt, token.encode("utf-8"), hashlib.sha256).digest()
    info = f"d2x/v2|{direction % 10}|{chan % 10}".encode("ascii") + b"\x01"
    return hmac.new(prk, info, hashlib.sha256).digest()


def build_kde2_packet(key: bytes, chan: int, msg_type: int, seq: int, plain: bytes) -> bytes:
    hdr = struct.pack("<IBBHHHQ", KDE2_MAGIC, D2X_PROTO_VER_2, chan, msg_type, len(plain), 0, seq)
    iv = b"K2" + bytes([D2X_DIR_C2H, chan]) + struct.pack("<Q", seq)
    ct_and_tag = AESGCM(key).encrypt(iv, plain, hdr)
    return hdr + ct_and_tag


def build_kue2_packet(key: bytes, session_key: int, chan: int, msg_type: int, seq: int, plain: bytes) -> bytes:
    hdr = struct.pack("<IQBBHHHI", KUE2_MAGIC, session_key, D2X_PROTO_VER_2, chan, msg_type, len(plain), 0, seq)
    low_key = session_key & 0xFFFFFFFF
    iv = b"U2" + bytes([D2X_DIR_C2H, chan]) + struct.pack("<II", low_key, seq)
    ct_and_tag = AESGCM(key).encrypt(iv, plain, hdr)
    return hdr + ct_and_tag


def test_udp_discovery(host: str, tcp_port: int, udp_port: int) -> None:
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(3.0)
    sock.sendto(b"DESK2XR_DISCOVER", (host, udp_port))
    data, addr = sock.recvfrom(1024)
    sock.close()
    info = json.loads(data.decode("utf-8"))
    assert info["port"] == tcp_port
    print(f"PASS UDP discovery from {addr}: {info}")


def pair_and_get_sources(host: str, tcp_port: int, pin: str, existing_token: str | None = None) -> tuple[str, dict]:
    if existing_token:
        token = existing_token
        print(f"PASS using supplied bearer token (len={len(token)})")
    else:
        req = urllib.request.Request(
            f"http://{host}:{tcp_port}/api/pair",
            data=json.dumps({"pin": pin, "device_name": "test-client"}).encode("utf-8"),
            headers={"Content-Type": "application/json"},
            method="POST",
        )
        with urllib.request.urlopen(req, timeout=5) as r:
            res = json.loads(r.read().decode("utf-8"))
        assert res.get("ok") and res.get("token")
        token = res["token"]
        print(f"PASS /api/pair token={token[:8]}...")

    req2 = urllib.request.Request(
        f"http://{host}:{tcp_port}/api/sources",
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


def stream_worker(
    host: str,
    tcp_port: int,
    label: str,
    token: str,
    src_type: str,
    src_id: str,
    codec: str,
    proto_v2: bool,
    results: dict,
) -> None:
    sock = socket.create_connection((host, tcp_port), timeout=5.0)
    hdrs = [
        f"GET /stream?type={src_type}&id={src_id}&fps=60&bitrate=20000000&codec={codec}&token={token} HTTP/1.1",
        f"Host: {host}:{tcp_port}",
    ]
    if proto_v2:
        hdrs.append("X-Desk2XR-Input-Enc: aes256gcm")
        hdrs.append("X-Desk2XR-Proto: 2")
    req = ("\r\n".join(hdrs) + "\r\n\r\n").encode("ascii")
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

    hdr_size = 36 if (proto_v2 and "X-Desk2XR-Proto: 2" in http_head) else 24
    t0 = time.monotonic()
    while frames < 15 and (time.monotonic() - t0) < 5.0:
        hdr = read_n(hdr_size)
        if hdr_size == 36:
            magic, flags, w, h, codec_id, abr_tier, frame_id, _pts, _send_ts, plen = struct.unpack("<IHHHBBIQQI", hdr)
            assert magic == KDV2_MAGIC, f"{label}: bad KDV2 magic {hex(magic)}"
        else:
            magic, flags, w, h, _res, _pts, plen = struct.unpack("<IHHHHQI", hdr)
            assert magic == KDV1_MAGIC, f"{label}: bad KDV1 magic {hex(magic)}"
        payload = read_n(plen)
        assert len(payload) == plen
        frames += 1
        if flags & 1:
            keyframes += 1
        dims.add((w, h))

    if not proto_v2:
        kdi = struct.pack("<IHhff", 0x4B444931, 1, 0, 0.5, 0.5)
        sock.sendall(kdi)
    sock.close()
    results[label] = {"frames": frames, "keyframes": keyframes, "dims": list(dims)}


def run_live_abr_test(host: str, tcp_port: int, token: str, src_type: str, src_id: str, codec: str) -> None:
    sock = socket.create_connection((host, tcp_port), timeout=8.0)
    sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    sock.settimeout(6.0)
    req = (
        f"GET /stream?type={src_type}&id={src_id}&fps=60&bitrate=50000000&codec={codec}&token={token} HTTP/1.1\r\n"
        f"Host: {host}:{tcp_port}\r\n"
        f"X-Desk2XR-Input-Enc: aes256gcm\r\n"
        f"X-Desk2XR-Proto: 2\r\n\r\n"
    ).encode("ascii")
    sock.sendall(req)

    hdr_buf = bytearray()
    while b"\r\n\r\n" not in hdr_buf:
        chunk = sock.recv(2048)
        if not chunk:
            raise EOFError("no http header")
        hdr_buf.extend(chunk)
    idx = hdr_buf.find(b"\r\n\r\n")
    http_head = hdr_buf[:idx].decode("ascii", "replace")
    assert "200 OK" in http_head, f"HTTP failed: {http_head}"
    assert "X-Desk2XR-Proto: 2" in http_head, f"Host did not negotiate Proto v2: {http_head}"

    nonce_m = re.search(r"(?im)^X-Desk2XR-Input-Nonce:\s*([0-9a-fA-F]{32})", http_head)
    assert nonce_m, f"Missing X-Desk2XR-Input-Nonce header: {http_head}"
    nonce_hex = nonce_m.group(1).lower()
    fb_key = derive_v2_channel_key(token, nonce_hex, D2X_DIR_C2H, D2X_CHAN_FEEDBACK)

    udp_m = re.search(r"(?im)^X-Desk2XR-Udp-Input:\s*(\d+),([0-9a-fA-F]{1,16})", http_head)
    udp_port = int(udp_m.group(1)) if udp_m else 0
    udp_key = int(udp_m.group(2), 16) if udp_m else 0
    udp_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM) if (udp_port > 0 and udp_key > 0) else None

    extra = bytearray(hdr_buf[idx + 4 :])

    def read_n(n: int) -> bytes:
        nonlocal extra
        while len(extra) < n:
            chunk = sock.recv(max(65536, n - len(extra)))
            if not chunk:
                raise EOFError("stream closed")
            extra.extend(chunk)
        out = bytes(extra[:n])
        del extra[:n]
        return out

    tcp_seq = 1
    udp_seq = 1
    last_frame_id = 0
    observed_tiers = set()
    observed_codecs = set()
    total_frames = 0
    phase_bytes = {1: 0, 2: 0, 3: 0}
    phase_frames = {1: 0, 2: 0, 3: 0}

    t_start = time.monotonic()
    last_fb_at = t_start
    rx_bytes_since_fb = 0
    rx_frames_since_fb = 0

    while True:
        elapsed = time.monotonic() - t_start
        if elapsed >= 8.0:
            break
        phase = 1 if elapsed < 2.0 else (2 if elapsed < 4.5 else 3)

        hdr = read_n(36)
        magic, flags, w, h, codec_id, abr_tier, frame_id, _pts, _send_ts, plen = struct.unpack("<IHHHBBIQQI", hdr)
        assert magic == KDV2_MAGIC, f"Expected KDV2_MAGIC, got {hex(magic)}"
        assert frame_id > last_frame_id, f"Non-monotonic frame_id {frame_id} <= {last_frame_id}"
        last_frame_id = frame_id
        payload = read_n(plen)
        assert len(payload) == plen

        total_frames += 1
        phase_frames[phase] += 1
        phase_bytes[phase] += plen + 36
        observed_tiers.add(abr_tier)
        observed_codecs.add(codec_id)
        rx_bytes_since_fb += plen + 36
        rx_frames_since_fb += 1

        now = time.monotonic()
        if (now - last_fb_at) >= 0.2:
            interval_ms = max(1, int((now - last_fb_at) * 1000))
            if phase == 2:
                # Inject simulated WAN congestion feedback (positive OWD slope + decode queue buildup + 14Mbps rx cap)
                owd_slope = 65000
                q_depth = 5
                flags_fb = 2
                reported_rx = int(14_000_000 * interval_ms / 8000)
            else:
                owd_slope = 0
                q_depth = 1
                flags_fb = 0
                reported_rx = rx_bytes_since_fb
            fb_plain = struct.pack(
                "<IIHHihHI",
                last_frame_id,
                min(0xFFFFFFFF, reported_rx),
                min(0xFFFF, rx_frames_since_fb),
                200,
                owd_slope,
                q_depth,
                flags_fb,
                interval_ms,
            )
            pkt = build_kde2_packet(fb_key, D2X_CHAN_FEEDBACK, D2X_TYPE_FEEDBACK_METRICS, tcp_seq, fb_plain)
            sock.sendall(pkt)
            tcp_seq += 1
            if udp_sock is not None:
                upkt = build_kue2_packet(fb_key, udp_key, D2X_CHAN_FEEDBACK, D2X_TYPE_FEEDBACK_METRICS, udp_seq, fb_plain)
                udp_sock.sendto(upkt, (host, udp_port))
                udp_seq += 1
            rx_bytes_since_fb = 0
            rx_frames_since_fb = 0
            last_fb_at = now

    if udp_sock is not None:
        udp_sock.close()
    sock.close()

    assert total_frames >= 10, f"Too few frames received: {total_frames}"
    if is_cgnat_ip(host):
        assert 2 in observed_tiers, f"Expected abr_tier=2 (Tailscale) in {observed_tiers}"
    p1_mbps = (phase_bytes[1] * 8) / 2.0 / 1_000_000
    p2_mbps = (phase_bytes[2] * 8) / 2.5 / 1_000_000
    p3_mbps = (phase_bytes[3] * 8) / 3.5 / 1_000_000
    print(
        f"PASS [LiveABR]: frames={total_frames} tiers={sorted(observed_tiers)} codecs={sorted(observed_codecs)} "
        f"p1=({phase_frames[1]}f,{p1_mbps:.2f}Mbps) p2_cong=({phase_frames[2]}f,{p2_mbps:.2f}Mbps) "
        f"p3_rec=({phase_frames[3]}f,{p3_mbps:.2f}Mbps)"
    )


def main() -> int:
    parser = argparse.ArgumentParser(description="Desk2XR integration and live KDV2 ABR test client")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--tcp-port", type=int, default=49152)
    parser.add_argument("--udp-port", type=int, default=49153)
    parser.add_argument("--pin", default="246810")
    parser.add_argument("--token", default="")
    parser.add_argument("--codec", default="hevc10")
    parser.add_argument("--proto-v2", action="store_true")
    parser.add_argument("--test-abr", action="store_true")
    parser.add_argument("--skip-udp-discover", action="store_true")
    args = parser.parse_args()

    if not args.skip_udp_discover and not is_cgnat_ip(args.host):
        test_udp_discovery(args.host, args.tcp_port, args.udp_port)

    token, sources = pair_and_get_sources(args.host, args.tcp_port, args.pin, args.token or None)
    mons = sources["monitors"]
    wins = sources["windows"]
    assert len(mons) >= 1

    if args.test_abr:
        run_live_abr_test(args.host, args.tcp_port, token, "monitor", mons[0]["id"], args.codec)
        print("ALL INTEGRATION TESTS PASSED")
        return 0

    targets = [("Monitor0", "monitor", mons[0]["id"])]
    if len(mons) >= 2:
        targets.append(("Monitor1", "monitor", mons[1]["id"]))
    if len(wins) >= 1:
        targets.append(("Window0", "window", wins[0]["id"]))

    results = {}
    threads = [
        threading.Thread(
            target=stream_worker,
            args=(args.host, args.tcp_port, lbl, token, t, i, args.codec, args.proto_v2, results),
        )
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
