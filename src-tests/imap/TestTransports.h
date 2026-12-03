/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 *
 * Transports used by the portable IMAP engine tests (Linux/Haiku POSIX).
 */
#ifndef _TestTransports_h
#define _TestTransports_h

#include <errno.h>
#include <netdb.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <string>

#include "ImapTransport.h"

// Replays scripted server bytes and records what the client sends.
class MemoryTransport : public imap::Transport {
public:
	explicit MemoryTransport(const std::string& input = "") : mInput(input), mPos(0) {}

	void Feed(const std::string& more) { mInput += more; }
	const std::string& Output() const { return mOutput; }
	void ClearOutput() { mOutput.clear(); }

	size_t Read(char* buf, size_t maxLen)
	{
		if (mPos >= mInput.size())
			throw imap::NetworkError("memory transport exhausted");
		// deliver in small chunks to exercise buffer boundaries
		size_t n = std::min(std::min(maxLen, (size_t)7), mInput.size() - mPos);
		memcpy(buf, mInput.data() + mPos, n);
		mPos += n;
		return n;
	}
	void Write(const char* data, size_t len) { mOutput.append(data, len); }
	bool WaitReadable(int) { return mPos < mInput.size(); }
	void StartTls() {}
	bool IsSecure() const { return false; }
	void SetReadTimeout(int) {}
	void Close() {}

private:
	std::string mInput;
	size_t mPos;
	std::string mOutput;
};

class PosixTransport : public imap::Transport {
public:
	PosixTransport(const std::string& host, int port, int timeoutMs = 10000)
		: mFd(-1),
		  mTimeoutMs(timeoutMs)
	{
		struct addrinfo hints;
		memset(&hints, 0, sizeof(hints));
		hints.ai_family = AF_INET;
		hints.ai_socktype = SOCK_STREAM;
		struct addrinfo* res = NULL;
		char portStr[16];
		snprintf(portStr, sizeof(portStr), "%d", port);
		if (getaddrinfo(host.c_str(), portStr, &hints, &res) != 0 || !res)
			throw imap::NetworkError("cannot resolve " + host);
		mFd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
		if (mFd < 0 || connect(mFd, res->ai_addr, res->ai_addrlen) != 0) {
			freeaddrinfo(res);
			throw imap::NetworkError("cannot connect to " + host + ": " + strerror(errno));
		}
		freeaddrinfo(res);
	}
	~PosixTransport() { Close(); }

	size_t Read(char* buf, size_t maxLen)
	{
		if (!WaitReadable(mTimeoutMs))
			throw imap::NetworkError("read timeout");
		ssize_t n = recv(mFd, buf, maxLen, 0);
		if (n <= 0)
			throw imap::NetworkError("connection closed");
		return (size_t)n;
	}
	void Write(const char* data, size_t len)
	{
		while (len > 0) {
			ssize_t n = send(mFd, data, len, 0);
			if (n <= 0)
				throw imap::NetworkError("send failed");
			data += n;
			len -= (size_t)n;
		}
	}
	bool WaitReadable(int timeoutMs)
	{
		struct pollfd p;
		p.fd = mFd;
		p.events = POLLIN;
		p.revents = 0;
		return poll(&p, 1, timeoutMs) > 0;
	}
	void StartTls() { throw imap::NetworkError("TLS not available in tests"); }
	bool IsSecure() const { return false; }
	void SetReadTimeout(int timeoutMs) { mTimeoutMs = timeoutMs; }
	void Close()
	{
		if (mFd >= 0)
			close(mFd);
		mFd = -1;
	}

private:
	int mFd;
	int mTimeoutMs;
};

#endif
