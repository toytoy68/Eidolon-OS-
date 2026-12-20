#!/usr/bin/env python3
"""Loopback-only synthetic relay. No real service, no credentials. Not deployable."""
import argparse
import socket
from protocol import ProtocolError, RelaySession, receive, send

def serve_connection(conn):
    session = RelaySession()
    conn.settimeout(5)
    try:
        while True:
            msg = receive(conn)
            if msg is None:
                return
            send(conn, session.handle(msg))
    except (ProtocolError, OSError):
        return  # malformed or incomplete frames close the lab session
    finally:
        session.close()

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=8765)
    args = parser.parse_args()
    with socket.socket() as listener:
        listener.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1)
        listener.bind(("127.0.0.1", args.port))
        listener.listen(1)
        print(f"LAB ONLY synthetic relay 127.0.0.1:{listener.getsockname()[1]}", flush=True)
        while True:
            conn,_ = listener.accept()
            with conn:
                serve_connection(conn)

if __name__ == "__main__":
    main()
