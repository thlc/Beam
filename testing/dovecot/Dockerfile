FROM debian:bookworm-slim

RUN apt-get update \
	&& apt-get install -y --no-install-recommends dovecot-core dovecot-imapd openssl \
	&& rm -rf /var/lib/apt/lists/*

# self-signed certificate: STARTTLS on 143, implicit TLS on 993
RUN openssl req -x509 -newkey rsa:2048 -nodes -days 3650 -subj "/CN=beam-imap-test" \
		-addext "subjectAltName=DNS:beam-imap-test,IP:192.168.42.40" \
		-keyout /etc/dovecot/test.key -out /etc/dovecot/test.crt 2>/dev/null

RUN useradd -m -s /usr/sbin/nologin testuser \
	&& useradd -m -s /usr/sbin/nologin testuser2 \
	&& printf 'testuser:{PLAIN}testpass\ntestuser2:{PLAIN}testpass\n' > /etc/dovecot/users.passwd

COPY dovecot.conf /etc/dovecot/dovecot.conf
COPY seed-mailbox.sh /usr/local/bin/seed-mailbox.sh
RUN chmod +x /usr/local/bin/seed-mailbox.sh

EXPOSE 143 993

CMD ["/usr/local/bin/seed-mailbox.sh"]
