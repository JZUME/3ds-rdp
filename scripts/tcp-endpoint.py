#!/usr/bin/env python3
"""Controlled TCP endpoint for the T02 network harness.

Accepts connections, logs each peer with a timestamp, and closes the socket.
It never reads or stores payload data. Stop it to turn the port into a
"closed endpoint" (connection refused) for the failure-stage tests.
"""
import argparse
import datetime
import socket


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--bind", default="0.0.0.0", help="address to listen on (default: 0.0.0.0)")
    parser.add_argument("--port", type=int, default=3390, help="TCP port to listen on (default: 3390)")
    args = parser.parse_args()

    count = 0
    with socket.create_server((args.bind, args.port)) as server:
        print(f"listening on {args.bind}:{args.port}, Ctrl+C to stop", flush=True)
        try:
            while True:
                conn, peer = server.accept()
                count += 1
                stamp = datetime.datetime.now().isoformat(timespec="milliseconds")
                print(f"{stamp}  #{count}  {peer[0]}:{peer[1]}  accepted and closed", flush=True)
                conn.close()
        except KeyboardInterrupt:
            print(f"\n{count} connection(s)")


if __name__ == "__main__":
    main()
