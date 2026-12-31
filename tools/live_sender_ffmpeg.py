#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Stream a local media file or RTSP/HLS/RTMP URL into YiBan 3.0 ControlledLiveWindow (YLV1 TCP).

Usage:
    python tools/live_sender_ffmpeg.py sample.mp4 --port 18435 --duration 10
"""
import argparse
import socket
import struct
import subprocess
import threading
import time


def send_packet(sock: socket.socket, lock: threading.Lock, kind: int, pts_ms: int, payload: bytes) -> None:
    hdr = struct.pack("<4sIqI", b"YLV1", kind, int(pts_ms), len(payload))
    with lock:
        sock.sendall(hdr + payload)


def pump_audio(proc: subprocess.Popen, sock: socket.socket, lock: threading.Lock, stop: threading.Event) -> None:
    chunk_samples = 800  # 50 ms at 16 kHz mono float32
    chunk_bytes = chunk_samples * 4
    pts_ms = 0
    while not stop.is_set():
        data = proc.stdout.read(chunk_bytes)
        if not data or len(data) < 4:
            break
        usable = len(data) - (len(data) % 4)
        try:
            send_packet(sock, lock, 1, pts_ms, data[:usable])
        except (BrokenPipeError, ConnectionResetError, OSError):
            stop.set()
            break
        pts_ms += int((usable // 4) * 1000 / 16000)


def pump_video(proc: subprocess.Popen, sock: socket.socket, lock: threading.Lock, width: int, height: int, fps: int, stop: threading.Event) -> None:
    frame_bytes = width * height * 4
    wh = struct.pack("<II", width, height)
    pts_ms = 0
    frame_step_ms = 1000.0 / max(1, fps)
    idx = 0
    while not stop.is_set():
        data = proc.stdout.read(frame_bytes)
        if not data or len(data) < frame_bytes:
            break
        pts_ms = int(idx * frame_step_ms)
        try:
            send_packet(sock, lock, 2, pts_ms, wh + data)
        except (BrokenPipeError, ConnectionResetError, OSError):
            stop.set()
            break
        idx += 1


def main() -> int:
    ap = argparse.ArgumentParser(description="Send real-time media via ffmpeg to YiBan 3.0 YLV1 receiver.")
    ap.add_argument("source", help="Local video file or stream URL supported by ffmpeg")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=18435)
    ap.add_argument("--width", type=int, default=640)
    ap.add_argument("--height", type=int, default=360)
    ap.add_argument("--fps", type=int, default=15)
    ap.add_argument("--duration", type=float, default=0.0, help="Optional limit in seconds (0 = full stream)")
    args = ap.parse_args()

    sock = socket.create_connection((args.host, args.port), timeout=5.0)
    lock = threading.Lock()
    stop = threading.Event()
    dur_args = ["-t", str(args.duration)] if args.duration > 0 else []

    a_cmd = [
        "ffmpeg", "-hide_banner", "-loglevel", "error", "-re", *dur_args,
        "-i", args.source, "-vn", "-ac", "1", "-ar", "16000", "-f", "f32le", "pipe:1"
    ]
    v_cmd = [
        "ffmpeg", "-hide_banner", "-loglevel", "error", "-re", *dur_args,
        "-i", args.source, "-an", "-vf", f"scale={args.width}:{args.height},fps={args.fps}",
        "-pix_fmt", "bgra", "-f", "rawvideo", "pipe:1"
    ]
    # Note: on little-endian x64, Qt QImage::Format_ARGB32 byte order in memory is B,G,R,A (bgra).
    a_proc = subprocess.Popen(a_cmd, stdout=subprocess.PIPE)
    v_proc = subprocess.Popen(v_cmd, stdout=subprocess.PIPE)
    t_a = threading.Thread(target=pump_audio, args=(a_proc, sock, lock, stop), daemon=True)
    t_v = threading.Thread(target=pump_video, args=(v_proc, sock, lock, args.width, args.height, args.fps, stop), daemon=True)
    start = time.monotonic()
    t_a.start()
    t_v.start()
    try:
        while t_a.is_alive() or t_v.is_alive():
            if args.duration > 0 and (time.monotonic() - start) > args.duration + 3.0:
                break
            time.sleep(0.1)
    except KeyboardInterrupt:
        pass
    finally:
        stop.set()
        for p in (a_proc, v_proc):
            if p.poll() is None:
                p.terminate()
                try:
                    p.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    p.kill()
        sock.close()
    print(f"YLV1 send finished in {time.monotonic() - start:.1f}s")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
