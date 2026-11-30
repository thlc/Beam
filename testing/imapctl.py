#!/usr/bin/env python3
"""Inspect and manipulate the Dovecot test server from the dev box.

Usage:
  imapctl.py [-u USER] tree                       folders: subscribed, special-use, counts
  imapctl.py [-u USER] ls FOLDER                  uid, flags, subject per message
  imapctl.py [-u USER] flags FOLDER UID +|-FLAGS  e.g. flags INBOX 2 +\\Seen,\\Flagged
  imapctl.py [-u USER] move FOLDER UID DEST
  imapctl.py [-u USER] append FOLDER SUBJECT [BODY]
  imapctl.py [-u USER] expunge FOLDER UID         \\Deleted + UID EXPUNGE
  imapctl.py [-u USER] mkdir|rmdir|sub|unsub FOLDER
  imapctl.py [-u USER] rename OLD NEW
  imapctl.py [-u USER] count FOLDER [EXPECTED]    exit 1 if count differs
  imapctl.py [-u USER] has FOLDER SUBJECT [FLAG]  exit 1 unless a message matches

Folder names are UTF-8 with "/" as separator; they are encoded to modified
UTF-7 on the wire. Env: IMAP_HOST (localhost), IMAP_PORT (1143), IMAP_PASS.
"""
import base64
import email.header
import imaplib
import os
import re
import sys
import time

HOST = os.environ.get("IMAP_HOST", "localhost")
PORT = int(os.environ.get("IMAP_PORT", "1143"))
PASSWORD = os.environ.get("IMAP_PASS", "testpass")


def utf7_encode(name):
    out, buf = [], []

    def flush():
        if buf:
            b64 = base64.b64encode("".join(buf).encode("utf-16-be")).decode().rstrip("=")
            out.append("&" + b64.replace("/", ",") + "-")
            buf.clear()

    for ch in name:
        if 0x20 <= ord(ch) <= 0x7E:
            flush()
            out.append("&-" if ch == "&" else ch)
        else:
            buf.append(ch)
    flush()
    return "".join(out)


def utf7_decode(name):
    def repl(m):
        if m.group(1) == "":
            return "&"
        b64 = m.group(1).replace(",", "/")
        b64 += "=" * (-len(b64) % 4)
        return base64.b64decode(b64).decode("utf-16-be")
    return re.sub(r"&([^-]*)-", repl, name)


def q(name):
    return '"' + utf7_encode(name).replace("\\", "\\\\").replace('"', '\\"') + '"'


def connect(user):
    c = imaplib.IMAP4(HOST, PORT)
    c.login(user, PASSWORD)
    return c


def check(typ, data):
    if typ != "OK":
        sys.exit(f"IMAP error: {typ} {data}")
    return data


LIST_RE = re.compile(rb'\((?P<flags>[^)]*)\) (?:"(?P<sep>[^"]*)"|NIL) (?P<name>.+)')


def parse_list(data):
    for line in data:
        if not line:
            continue
        if isinstance(line, tuple):
            line = line[0] + b'"' + line[1] + b'"'
        m = LIST_RE.match(line)
        name = m.group("name").decode()
        if name.startswith('"'):
            name = name[1:-1].replace('\\"', '"').replace("\\\\", "\\")
        yield m.group("flags").decode().split(), utf7_decode(name)


def subject_of(raw):
    for line in raw.decode(errors="replace").splitlines():
        if line.lower().startswith("subject:"):
            return str(email.header.make_header(email.header.decode_header(line[8:].strip())))
    return ""


def messages(c, folder):
    check(*c.select(q(folder), readonly=True))
    typ, data = c.uid("FETCH", "1:*", "(FLAGS BODY.PEEK[HEADER.FIELDS (SUBJECT)])")
    out = []
    for item in data:
        if not isinstance(item, tuple):
            continue
        meta = item[0].decode()
        uid = int(re.search(r"UID (\d+)", meta).group(1))
        flags = re.search(r"FLAGS \(([^)]*)\)", meta).group(1).split()
        out.append((uid, flags, subject_of(item[1])))
    return sorted(out)


def cmd_tree(c):
    subscribed = {n for _, n in parse_list(check(*c.lsub('""', "*")))}
    for flags, name in sorted(parse_list(check(*c.list('""', "*"))), key=lambda x: x[1]):
        typ, data = c.status(q(name), "(MESSAGES UNSEEN)")
        counts = re.search(rb"MESSAGES (\d+) UNSEEN (\d+)", data[0]) if typ == "OK" else None
        special = " ".join(f for f in flags if f not in ("\\HasNoChildren", "\\HasChildren"))
        print(f"{'S' if name in subscribed else '-'} {name:<20} "
              f"{counts.group(1).decode() + '/' + counts.group(2).decode() if counts else '?':>7} {special}")


def main(argv):
    user = "testuser"
    if len(argv) >= 2 and argv[0] == "-u":
        user, argv = argv[1], argv[2:]
    if not argv or argv[0] in ("-h", "--help"):
        print(__doc__)
        return 0
    cmd, args = argv[0], argv[1:]
    c = connect(user)
    try:
        if cmd == "tree":
            cmd_tree(c)
        elif cmd == "ls":
            for uid, flags, subj in messages(c, args[0]):
                print(f"{uid:>5} {' '.join(flags):<30} {subj}")
        elif cmd == "flags":
            check(*c.select(q(args[0])))
            op = "+FLAGS" if args[2][0] == "+" else "-FLAGS"
            check(*c.uid("STORE", args[1], op, "(" + args[2][1:].replace(",", " ") + ")"))
        elif cmd == "move":
            check(*c.select(q(args[0])))
            check(*c.uid("MOVE", args[1], q(args[2])))
        elif cmd == "append":
            body = args[2] if len(args) > 2 else "Appended by imapctl."
            raw = (f"From: imapctl@example.com\r\nTo: {user}@example.com\r\n"
                   f"Subject: {args[1]}\r\nMessage-ID: <{time.time_ns()}@imapctl>\r\n"
                   f"Date: {email.utils.formatdate()}\r\n\r\n{body}\r\n").encode()
            check(*c.append(q(args[0]), None, None, raw))
        elif cmd == "expunge":
            check(*c.select(q(args[0])))
            check(*c.uid("STORE", args[1], "+FLAGS.SILENT", r"(\Deleted)"))
            check(*c.uid("EXPUNGE", args[1]))
        elif cmd in ("mkdir", "rmdir", "sub", "unsub"):
            fn = {"mkdir": c.create, "rmdir": c.delete, "sub": c.subscribe, "unsub": c.unsubscribe}[cmd]
            check(*fn(q(args[0])))
        elif cmd == "rename":
            check(*c.rename(q(args[0]), q(args[1])))
        elif cmd == "count":
            n = len(messages(c, args[0]))
            print(n)
            if len(args) > 1 and n != int(args[1]):
                return 1
        elif cmd == "has":
            for uid, flags, subj in messages(c, args[0]):
                if subj == args[1] and (len(args) < 3 or args[2] in flags):
                    print(f"{uid} {' '.join(flags)}")
                    return 0
            return 1
        else:
            sys.exit(f"unknown command: {cmd}")
    finally:
        c.logout()
    return 0


if __name__ == "__main__":
    import email.utils
    sys.exit(main(sys.argv[1:]))
