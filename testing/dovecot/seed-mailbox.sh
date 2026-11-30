#!/bin/bash
# Seeds test mailboxes for testuser and testuser2 through doveadm (so UIDs,
# special-use folders and subscriptions are created by Dovecot itself),
# then starts dovecot in the foreground.
#
# testuser layout:
#   INBOX (3)  Work (1)  Archive (1, \Archive)  Projects/2026 (2)
#   Réunions (1, stored as modified UTF-7 "R&AOk-unions")
#   Unsubscribed (1, exists but not subscribed)
#   Drafts Sent Trash Junk (special-use, empty)
# testuser2: INBOX (1)
# SEED_BULK=<n> adds n extra messages to testuser's "Bulk" folder.
set -e

msg() {
	local subject="$1" body="$2" from="${3:-sender@example.com}"
	cat <<EOF
From: $from
To: testuser@example.com
Subject: $subject
Message-ID: <$(date +%s%N).$RANDOM@beam-test>
Date: $(date -R)
MIME-Version: 1.0
Content-Type: text/plain; charset=UTF-8
Content-Transfer-Encoding: 8bit

$body
EOF
}

save() {
	local user="$1" box="$2" subject="$3" body="$4"
	msg "$subject" "$body" | doveadm save -u "$user" -m "$box"
}

seed_user() {
	local user="$1"
	for box in Drafts Sent Trash Junk Archive; do
		doveadm mailbox create -u "$user" -s "$box" 2>/dev/null || true
	done
}

MARKER=/var/lib/beam-test-seeded
if [ ! -e "$MARKER" ]; then
	# doveadm needs the auth service: run dovecot briefly in the background.
	/usr/sbin/dovecot
	sleep 1
	seed_user testuser
	seed_user testuser2

	save testuser INBOX "Inbox message 1" "First message in INBOX."
	save testuser INBOX "Inbox message 2" "Second message in INBOX."
	save testuser INBOX "Unicode subject: café ✓" "Body with UTF-8: déjà vu."

	doveadm mailbox create -u testuser -s Work "Projects" "Projects/2026" "Réunions"
	doveadm mailbox create -u testuser Unsubscribed
	save testuser Work "Work item 1" "A message filed under Work."
	save testuser Archive "Old archived mail" "A message filed under Archive."
	save testuser "Projects/2026" "Project kickoff" "Nested folder message 1."
	save testuser "Projects/2026" "Project status" "Nested folder message 2."
	save testuser "Réunions" "Réunion lundi" "Message in a non-ASCII folder."
	save testuser Unsubscribed "Hidden" "Only visible once subscribed."

	if [ -n "${SEED_BULK:-}" ]; then
		doveadm mailbox create -u testuser -s Bulk
		for i in $(seq 1 "$SEED_BULK"); do
			save testuser Bulk "Bulk message $i" "Bulk body $i."
		done
	fi

	save testuser2 INBOX "Second account message" "Message for testuser2."

	touch "$MARKER"
	doveadm stop
	sleep 1
fi

for user in testuser testuser2; do
	mkdir -p "/home/$user/rawlog"
	chown -R "$user:$user" "/home/$user"
done

# stream rawlog files to stdout (prefixed with user and filename) as they
# appear, so `docker logs` shows the raw client<->server traffic:
tail_rawlogs() {
	declare -A seen
	while true; do
		for f in /home/*/rawlog/*.in /home/*/rawlog/*.out; do
			[ -e "$f" ] || continue
			if [ -z "${seen[$f]:-}" ]; then
				seen[$f]=1
				local tag
				tag="$(basename "$(dirname "$(dirname "$f")")")/$(basename "$f")"
				( tail -n +1 -f "$f" | sed -u "s|^|[$tag] |" ) &
			fi
		done
		sleep 1
	done
}
tail_rawlogs &

exec /usr/sbin/dovecot -F
