#!/bin/bash
# Seeds a Maildir++ mailbox for testuser with INBOX + two subfolders
# (Work, Archive), each containing a couple of test messages, then
# starts dovecot in the foreground.
set -e

MAILDIR=/home/testuser/Maildir
FOLDERS=("" ".Work" ".Archive")

mkdir_maildir() {
	local dir="$1"
	mkdir -p "$dir/cur" "$dir/new" "$dir/tmp"
}

write_msg() {
	local dir="$1" subject="$2" body="$3"
	local ts=$(date +%s)
	local fname="${ts}.$$_${RANDOM}.dovecot-test:2,"
	cat > "$dir/cur/$fname" <<EOF
From: sender@example.com
To: testuser@example.com
Subject: $subject
Date: $(date -R)

$body
EOF
}

RAWLOG_DIR=/home/testuser/rawlog

if [ ! -d "$MAILDIR" ]; then
	for f in "${FOLDERS[@]}"; do
		mkdir_maildir "$MAILDIR/$f"
	done

	write_msg "$MAILDIR/" "Inbox message 1" "First message in INBOX."
	write_msg "$MAILDIR/" "Inbox message 2" "Second message in INBOX."
	write_msg "$MAILDIR/.Work" "Work item 1" "A message filed under Work."
	write_msg "$MAILDIR/.Archive" "Old archived mail" "A message filed under Archive."

	printf 'Work\nArchive\n' > "$MAILDIR/subscriptions"

	chown -R testuser:testuser /home/testuser
fi

# always (re-)create the rawlog dir, dovecot writes raw IMAP traffic here
# (one <timestamp>-<pid>.in/.out pair per session, see dovecot.conf's
# rawlog_dir setting):
mkdir -p "$RAWLOG_DIR"
chown testuser:testuser "$RAWLOG_DIR"

# stream rawlog files to stdout (prefixed with their filename) as they
# appear, so `docker compose logs` shows the raw client<->server traffic:
tail_rawlogs() {
	declare -A seen
	while true; do
		for f in "$RAWLOG_DIR"/*.in "$RAWLOG_DIR"/*.out; do
			[ -e "$f" ] || continue
			if [ -z "${seen[$f]:-}" ]; then
				seen[$f]=1
				( tail -n +1 -f "$f" | sed -u "s/^/[$(basename "$f")] /" ) &
			fi
		done
		sleep 1
	done
}
tail_rawlogs &

exec /usr/sbin/dovecot -F
