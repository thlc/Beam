#!/usr/bin/env python3
"""Soak test helpers: mutate the test server like a second client, then
compare the server with Beam's local mirror on the Haiku box.

Usage:
  soak.py [-u USER] mutate --hours H [--interval S] [--log FILE]
  soak.py [-u USER] compare --account NAME [--ssh CMD]

mutate: every INTERVAL seconds one random change among append, \\Seen or
\\Flagged toggle, move, expunge, in the soak mailboxes (INBOX, Work,
Projects/2026). Expunges and moves are skipped if they would leave a mailbox
with fewer than 2 messages.

compare: lists (mailbox, uid, seen, flagged) on the server for every
subscribed mailbox and for every local mail file of ACCOUNT (MAIL:account),
via SSH CMD (default: tools/bx). Prints the differences; exit 1 if any.
Trigger a full sync in Beam (Check) and let it finish before comparing.
"""
import argparse
import random
import re
import subprocess
import sys
import time

sys.path.insert(0, __file__.rsplit("/", 1)[0])
import imapctl  # noqa: E402

SOAK_BOXES = ["INBOX", "Work", "Projects/2026"]


def server_messages(c, wire):
    typ, _ = c.select('"' + wire.replace("\\", "\\\\").replace('"', '\\"') + '"', readonly=True)
    if typ != "OK":
        return []
    typ, data = c.uid("FETCH", "1:*", "(FLAGS)")
    out = []
    for item in data or []:
        if not item:
            continue
        meta = item.decode() if isinstance(item, bytes) else item[0].decode()
        m = re.search(r"UID (\d+)", meta)
        f = re.search(r"FLAGS \(([^)]*)\)", meta)
        if m and f:
            out.append((int(m.group(1)), f.group(1).split()))
    return out


def mutate_once(c, user, rng):
    box = rng.choice(SOAK_BOXES)
    msgs = server_messages(c, imapctl.utf7_encode(box))
    action = rng.choice(["append", "append", "seen", "flag", "move", "expunge"])
    if action == "append" or not msgs:
        raw = (f"From: soak@example.com\r\nTo: {user}@example.com\r\n"
               f"Subject: soak {time.strftime('%H:%M:%S')}\r\n"
               f"Message-ID: <{time.time_ns()}@soak>\r\n\r\nsoak body\r\n").encode()
        imapctl.check(*c.append(imapctl.q(box), None, None, raw))
        return f"append {box}"
    uid, flags = rng.choice(msgs)
    imapctl.check(*c.select(imapctl.q(box)))
    if action in ("seen", "flag"):
        flag = "\\Seen" if action == "seen" else "\\Flagged"
        op = "-FLAGS" if flag in flags else "+FLAGS"
        imapctl.check(*c.uid("STORE", str(uid), op, "(" + flag + ")"))
        return f"{op}{flag} {box} {uid}"
    if len(msgs) < 3:
        return f"skip {action} {box} (only {len(msgs)})"
    if action == "move":
        dest = rng.choice([b for b in SOAK_BOXES if b != box])
        imapctl.check(*c.uid("MOVE", str(uid), imapctl.q(dest)))
        return f"move {box} {uid} -> {dest}"
    imapctl.check(*c.uid("STORE", str(uid), "+FLAGS.SILENT", r"(\Deleted)"))
    imapctl.check(*c.uid("EXPUNGE", str(uid)))
    return f"expunge {box} {uid}"


def cmd_mutate(user, hours, interval, logfile):
    rng = random.Random()
    end = time.time() + hours * 3600
    n = 0
    log = open(logfile, "a") if logfile else sys.stdout
    while time.time() < end:
        try:
            c = imapctl.connect(user)
            try:
                what = mutate_once(c, user, rng)
            finally:
                c.logout()
        except Exception as e:  # server restarts are part of the game
            what = f"error {e!r}"
        n += 1
        print(f"{time.strftime('%F %T')} #{n} {what}", file=log, flush=True)
        time.sleep(interval)
    return 0


LOCAL_DUMP = r'''
cd ~/mail || exit 2
find . -type f | while IFS= read -r f; do
  a=$(catattr -d MAIL:account "$f" 2>/dev/null)
  [ "$a" = "$ACCOUNT" ] || continue
  printf '%s\t%s\t%s\t%s\t%s\n' "$(catattr -d MAIL:beam/imap-folder "$f" 2>/dev/null)" \
    "$(catattr -d MAIL:beam/imap-uid "$f" 2>/dev/null)" "$(catattr -d MAIL:status "$f" 2>/dev/null)" \
    "$(catattr -d MAIL:beam/flagged "$f" 2>/dev/null)" "$f"
done
'''


def server_snapshot(user):
    c = imapctl.connect(user)
    server = {}
    try:
        typ, data = c.lsub('""', "*")
        wires = {"INBOX"}  # always mirrored, not always listed as subscribed
        for line in data:
            if not line:
                continue
            raw = line[0] + b'"' + line[1] + b'"' if isinstance(line, tuple) else line
            m = imapctl.LIST_RE.match(raw)
            if not m or "\\Noselect" in m.group("flags").decode():
                continue
            wire = m.group("name").decode()
            if wire.startswith('"'):
                wire = wire[1:-1].replace('\\"', '"').replace("\\\\", "\\")
            wires.add(wire)
        for wire in sorted(wires):
            for uid, flags in server_messages(c, wire):
                if "\\Deleted" in flags:
                    continue
                seen = "\\Seen" in flags or "\\Answered" in flags or "\\Draft" in flags
                server[(wire, uid)] = (seen, "\\Flagged" in flags)
    finally:
        c.logout()
    return server


def cmd_compare(user, account, ssh):
    # the local dump takes minutes: only differences present in server
    # snapshots taken before and after it count (concurrent mutations)
    before = server_snapshot(user)
    quoted = account.replace("'", "'\\''")
    out = subprocess.run(ssh + [f"ACCOUNT='{quoted}'; {LOCAL_DUMP}"], capture_output=True,
                         text=True, check=True).stdout
    local, untagged, dups = {}, [], []
    for line in out.splitlines():
        parts = line.split("\t")
        if len(parts) != 5:
            continue
        wire, uidstr, status, flagged, path = parts
        if not wire or ":" not in uidstr:
            untagged.append(path)
            continue
        key = (wire, int(uidstr.split(":")[1]))
        if key in local:
            dups.append(path)
        local[key] = (status != "New", flagged == "1")
    after = server_snapshot(user)
    server = {k: v for k, v in before.items() if after.get(k) == v}
    unstable = (set(before) | set(after)) - set(server)

    problems = 0
    for key in sorted(set(server) - set(local)):
        print(f"missing locally: {imapctl.utf7_decode(key[0])} uid {key[1]}")
        problems += 1
    for key in sorted(set(local) - set(server) - unstable):
        print(f"stale locally:   {imapctl.utf7_decode(key[0])} uid {key[1]}")
        problems += 1
    for key in sorted(set(local) & set(server)):
        if local[key] != server[key]:
            print(f"flags differ:    {imapctl.utf7_decode(key[0])} uid {key[1]} "
                  f"server(seen,flagged)={server[key]} local={local[key]}")
            problems += 1
    for path in dups:
        print(f"duplicate:       {path}")
        problems += 1
    print(f"server {len(server)} (+{len(unstable)} changing), local {len(local)} "
          f"(+{len(untagged)} local-only), "
          f"{problems} difference(s)")
    return 1 if problems else 0


def main():
    p = argparse.ArgumentParser()
    p.add_argument("-u", "--user", default="testuser")
    sub = p.add_subparsers(dest="cmd", required=True)
    m = sub.add_parser("mutate")
    m.add_argument("--hours", type=float, required=True)
    m.add_argument("--interval", type=float, default=60)
    m.add_argument("--log")
    cp = sub.add_parser("compare")
    cp.add_argument("--account", required=True)
    cp.add_argument("--ssh", default="tools/bx")
    a = p.parse_args()
    if a.cmd == "mutate":
        return cmd_mutate(a.user, a.hours, a.interval, a.log)
    return cmd_compare(a.user, a.account, a.ssh.split())


if __name__ == "__main__":
    sys.exit(main())
