#!/usr/bin/env python3
"""Minimal SMTP sink for testing Beam's sending path.

Accepts every message (no auth, no TLS) and stores it as
<outdir>/<n>.eml, logging the envelope to stdout.

Usage: smtp-sink.py [--port 1025] [--outdir /tmp/beam-smtp-sink]
"""
import argparse
import asyncio
import os


class Session:
    def __init__(self, reader, writer, outdir):
        self.r, self.w, self.outdir = reader, writer, outdir
        self.mail_from, self.rcpts = None, []

    async def send(self, line):
        self.w.write((line + "\r\n").encode())
        await self.w.drain()

    async def run(self):
        await self.send("220 beam-test SMTP sink ready")
        while True:
            raw = await self.r.readline()
            if not raw:
                return
            line = raw.decode(errors="replace").rstrip("\r\n")
            verb = line.split(" ", 1)[0].upper()
            if verb in ("EHLO", "HELO"):
                await self.send("250-beam-test\r\n250-SIZE 52428800\r\n250 8BITMIME")
            elif verb == "MAIL":
                self.mail_from, self.rcpts = line[10:].strip(), []
                await self.send("250 OK")
            elif verb == "RCPT":
                self.rcpts.append(line[8:].strip())
                await self.send("250 OK")
            elif verb == "DATA":
                await self.send("354 go ahead")
                data = bytearray()
                while True:
                    chunk = await self.r.readline()
                    if chunk in (b".\r\n", b".\n") or not chunk:
                        break
                    data += chunk[1:] if chunk.startswith(b"..") else chunk
                n = len(os.listdir(self.outdir)) + 1
                path = os.path.join(self.outdir, f"{n}.eml")
                with open(path, "wb") as f:
                    f.write(data)
                print(f"stored {path}: from {self.mail_from} to {', '.join(self.rcpts)}", flush=True)
                await self.send("250 OK queued")
            elif verb == "RSET":
                self.mail_from, self.rcpts = None, []
                await self.send("250 OK")
            elif verb == "NOOP":
                await self.send("250 OK")
            elif verb == "QUIT":
                await self.send("221 bye")
                self.w.close()
                return
            else:
                await self.send("502 not implemented")


async def main():
    p = argparse.ArgumentParser()
    p.add_argument("--port", type=int, default=1025)
    p.add_argument("--outdir", default="/tmp/beam-smtp-sink")
    a = p.parse_args()
    os.makedirs(a.outdir, exist_ok=True)
    server = await asyncio.start_server(
        lambda r, w: Session(r, w, a.outdir).run(), "0.0.0.0", a.port)
    print(f"SMTP sink on port {a.port}, storing into {a.outdir}", flush=True)
    async with server:
        await server.serve_forever()


if __name__ == "__main__":
    asyncio.run(main())
