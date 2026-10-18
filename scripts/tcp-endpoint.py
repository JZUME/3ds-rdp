#!/usr/bin/env python3
"""Controlled TCP endpoint for the T02 network harness and the T04 WinPR test.

By default it accepts connections, logs each peer with a timestamp, and
closes the socket. It never reads or stores payload data. Stop it to turn the
port into a "closed endpoint" (connection refused) for the failure-stage
tests.

With --echo it instead sends every byte straight back until the peer closes,
one connection at a time, with Nagle off. The WinPR test (tests/winpr-3ds)
uses this to time round trips through WaitForMultipleObjects.
"""
import argparse
import datetime
import socket


def stamp() -> str:
    return datetime.datetime.now().isoformat(timespec="milliseconds")


def echo(conn: socket.socket) -> int:
    conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    total = 0
    while True:
        data = conn.recv(4096)
        if not data:
            return total
        conn.sendall(data)
        total += len(data)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--bind", default="0.0.0.0", help="address to listen on (default: 0.0.0.0)")
    parser.add_argument("--port", type=int, default=3390, help="TCP port to listen on (default: 3390)")
    parser.add_argument("--echo", action="store_true", help="echo received bytes instead of closing")
    args = parser.parse_args()

    count = 0
    with socket.create_server((args.bind, args.port)) as server:
        mode = "echo" if args.echo else "accept and close"
        print(f"listening on {args.bind}:{args.port} ({mode}), Ctrl+C to stop", flush=True)
        try:
            while True:
                conn, peer = server.accept()
                count += 1
                with conn:
                    if args.echo:
                        print(f"{stamp()}  #{count}  {peer[0]}:{peer[1]}  echoing", flush=True)
                        try:
                            total = echo(conn)
                        except OSError as err:
                            print(f"{stamp()}  #{count}  {err}", flush=True)
                            continue
                        print(f"{stamp()}  #{count}  closed after {total} byte(s)", flush=True)
                    else:
                        print(f"{stamp()}  #{count}  {peer[0]}:{peer[1]}  accepted and closed", flush=True)
        except KeyboardInterrupt:
            print(f"\n{count} connection(s)")


if __name__ == "__main__":
    main()
