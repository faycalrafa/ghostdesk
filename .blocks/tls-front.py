#!/usr/bin/env python3
"""
name: tls-front
summary: Accept TLS connections on --listen and forward bytes to --to, standing for Caddy in isolated tests; prints one JSON ready line and exits 0 when stdin closes.
params: --listen IP:PORT (required), --to IP:PORT (required), --cert PEM (required), --key PEM (required)
effects: listens on --listen and opens TCP connections to --to only
example: python3 .blocks/tls-front.py --listen 127.0.0.1:8443 --to 127.0.0.1:8080 --cert cert.pem --key key.pem
"""
import argparse, asyncio, json, ssl, sys


def split_addr(raw):
    if raw.startswith("["):
        host, rest = raw[1:].split("]:", 1)
        return host, int(rest)
    host, port = raw.rsplit(":", 1)
    return host, int(port)


async def pump(reader, writer):
    try:
        while chunk := await reader.read(65536):
            writer.write(chunk)
            await writer.drain()
        if writer.can_write_eof():
            writer.write_eof()
    except (OSError, ConnectionError, asyncio.CancelledError):
        pass


async def handle(client_r, client_w, target):
    server_w = None
    tasks = []
    try:
        server_r, server_w = await asyncio.open_connection(target[0], target[1])
        tasks = [
            asyncio.create_task(pump(client_r, server_w)),
            asyncio.create_task(pump(server_r, client_w)),
        ]
        # TLS cannot close one direction alone: when either side ends, both do, as with Caddy.
        _, rest = await asyncio.wait(tasks, return_when=asyncio.FIRST_COMPLETED)
        for t in rest:
            t.cancel()
        await asyncio.gather(*rest, return_exceptions=True)
    except (OSError, ConnectionError, asyncio.CancelledError):
        for t in tasks:
            t.cancel()
        if tasks:
            await asyncio.gather(*tasks, return_exceptions=True)
    finally:
        for w in (server_w, client_w):
            if w is not None:
                w.close()
                try:
                    await w.wait_closed()
                except (OSError, ConnectionError):
                    pass


async def run(opts):
    listen_host, listen_port = split_addr(opts.listen)
    target = split_addr(opts.to)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(opts.cert, opts.key)
    active = set()

    def on_client(r, w):
        task = asyncio.create_task(handle(r, w, target))
        active.add(task)
        task.add_done_callback(active.discard)

    server = await asyncio.start_server(on_client, listen_host, listen_port, ssl=ctx)
    bound = server.sockets[0].getsockname()
    print(json.dumps({"ok": True, "listen": f"{bound[0]}:{bound[1]}", "to": f"{target[0]}:{target[1]}"}), flush=True)
    loop = asyncio.get_running_loop()
    try:
        await loop.run_in_executor(None, sys.stdin.buffer.read)
    finally:
        server.close()
        await server.wait_closed()
        for task in list(active):
            task.cancel()
        if active:
            await asyncio.gather(*active, return_exceptions=True)
    return 0


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--listen", required=True)
    p.add_argument("--to", required=True)
    p.add_argument("--cert", required=True)
    p.add_argument("--key", required=True)
    try:
        opts = p.parse_args()
        return asyncio.run(run(opts))
    except KeyboardInterrupt:
        return 0
    except (OSError, ValueError, ssl.SSLError) as exc:
        print(json.dumps({"error": str(exc)}), flush=True)
        return 1


if __name__ == "__main__":
    sys.exit(main())
