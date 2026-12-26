#!/usr/bin/env python3
"""
name: ble-echo
summary: Bind an AF_BLUETOOTH/BTPROTO_L2CAP SOCK_STREAM server socket and relay bytes to 127.0.0.1:<target-port>.
params: --psm INT (default 0, 0..65535), --target-port INT (required, 1..65535)
effects: binds an L2CAP PSM until terminated; relays accepted connections to 127.0.0.1:<target-port>
example: python3 .blocks/ble-echo.py --psm 0 --target-port 47123
"""
import argparse
import json
import select
import signal
import socket
import sys
import threading

BDADDR_ANY = "00:00:00:00:00:00"
BUF_SIZE = 65536


def emit(obj):
    print(json.dumps(obj), flush=True)


def fail(message):
    emit({"error": message})
    sys.exit(1)


def send_all(dst, data, stop_event):
    view = memoryview(data)
    while view and not stop_event.is_set():
        try:
            sent = dst.send(view)
            if sent == 0:
                return False
            view = view[sent:]
        except BlockingIOError:
            _, writable, exceptional = select.select([], [dst], [dst], 0.5)
            if exceptional:
                return False
            if not writable:
                continue
    return not view


def relay(client, target_port, stop_event):
    upstream = None
    try:
        upstream = socket.create_connection(("127.0.0.1", target_port), timeout=5.0)
        client.setblocking(False)
        upstream.setblocking(False)
        sockets = [client, upstream]
        while not stop_event.is_set():
            readable, _, exceptional = select.select(sockets, [], sockets, 0.5)
            if exceptional:
                break
            for src in readable:
                dst = upstream if src is client else client
                try:
                    data = src.recv(BUF_SIZE)
                except BlockingIOError:
                    continue
                if not data or not send_all(dst, data, stop_event):
                    return
    except OSError:
        return
    finally:
        for sock in (client, upstream):
            if sock is not None:
                try:
                    sock.close()
                except OSError:
                    pass


def main():
    ap = argparse.ArgumentParser(description="Relay Bluetooth L2CAP stream connections to local TCP.")
    ap.add_argument("--psm", type=int, default=0)
    ap.add_argument("--target-port", type=int, required=True)
    args = ap.parse_args()

    if not (0 <= args.psm <= 65535):
        fail(f"invalid psm: {args.psm}")
    if not (1 <= args.target_port <= 65535):
        fail(f"invalid target-port: {args.target_port}")
    if not (hasattr(socket, "AF_BLUETOOTH") and hasattr(socket, "BTPROTO_L2CAP")):
        fail("AF_BLUETOOTH/BTPROTO_L2CAP unavailable on this platform")

    stop_event = threading.Event()

    def _stop(_signum, _frame):
        stop_event.set()

    signal.signal(signal.SIGINT, _stop)
    signal.signal(signal.SIGTERM, _stop)

    try:
        server = socket.socket(socket.AF_BLUETOOTH, socket.SOCK_STREAM, socket.BTPROTO_L2CAP)
    except OSError as exc:
        fail(f"bluetooth socket unavailable: {exc}")

    try:
        server.bind((BDADDR_ANY, args.psm))
        server.listen(4)
        bound_psm = server.getsockname()[1]
    except OSError as exc:
        server.close()
        fail(f"bluetooth l2cap bind failed: {exc}")

    server.settimeout(0.5)
    emit({"status": "listening", "psm": bound_psm})

    workers = []
    try:
        while not stop_event.is_set():
            try:
                client, _addr = server.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            t = threading.Thread(target=relay, args=(client, args.target_port, stop_event), daemon=True)
            t.start()
            workers.append(t)
    finally:
        stop_event.set()
        server.close()
        for t in workers:
            t.join(timeout=1.0)


if __name__ == "__main__":
    main()
