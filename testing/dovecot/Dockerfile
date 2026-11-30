FROM debian:bookworm-slim

RUN apt-get update \
	&& apt-get install -y --no-install-recommends dovecot-core dovecot-imapd \
	&& rm -rf /var/lib/apt/lists/*

RUN useradd -m -s /usr/sbin/nologin testuser \
	&& useradd -m -s /usr/sbin/nologin testuser2 \
	&& printf 'testuser:{PLAIN}testpass\ntestuser2:{PLAIN}testpass\n' > /etc/dovecot/users.passwd

COPY dovecot.conf /etc/dovecot/dovecot.conf
COPY seed-mailbox.sh /usr/local/bin/seed-mailbox.sh
RUN chmod +x /usr/local/bin/seed-mailbox.sh

EXPOSE 143

CMD ["/usr/local/bin/seed-mailbox.sh"]
