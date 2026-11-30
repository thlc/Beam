/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#ifndef _ImapTransport_h
#define _ImapTransport_h

#include <stddef.h>

#include <stdexcept>
#include <string>

namespace imap {

/*
 * Byte stream the IMAP protocol engine talks through. Kept free of any
 * Haiku API so the engine can be built and tested on any POSIX system.
 */
class Transport {
public:
	virtual ~Transport() {}

	// Blocks until at least one byte is available (or the read timeout
	// expires) and returns the number of bytes stored in buf. Throws
	// NetworkError on timeout, error or closed connection.
	virtual size_t Read(char* buf, size_t maxLen) = 0;
	virtual void Write(const char* data, size_t len) = 0;

	// Returns true if data can be read without blocking within timeoutMs.
	virtual bool WaitReadable(int timeoutMs) = 0;

	// Switches the established connection to TLS. Throws on failure.
	virtual void StartTls() = 0;
	virtual bool IsSecure() const = 0;

	virtual void SetReadTimeout(int timeoutMs) = 0;
	virtual void Close() = 0;
};

class Error : public std::runtime_error {
public:
	explicit Error(const std::string& what) : std::runtime_error(what) {}
};

// Connection-level failure: the connection must be considered dead.
class NetworkError : public Error {
public:
	explicit NetworkError(const std::string& what) : Error(what) {}
};

// Server sent something the parser cannot make sense of; connection is dead.
class ProtocolError : public Error {
public:
	explicit ProtocolError(const std::string& what) : Error(what) {}
};

// Server closed the session with BYE.
class ByeError : public NetworkError {
public:
	explicit ByeError(const std::string& what) : NetworkError(what) {}
};

// Authentication failed or was cancelled: retrying without user
// interaction is pointless.
class AuthError : public Error {
public:
	explicit AuthError(const std::string& what) : Error(what) {}
};

// A command completed with NO or BAD; the connection is still usable.
class CommandError : public Error {
public:
	CommandError(const std::string& status, const std::string& code, const std::string& text,
		const std::string& command)
		: Error(command + ": " + status + (code.empty() ? "" : " [" + code + "]") + " " + text),
		  status(status),
		  code(code),
		  text(text)
	{
	}
	~CommandError() throw() {}

	std::string status;	 // "NO" or "BAD"
	std::string code;	 // response code atom, e.g. "TRYCREATE", may be empty
	std::string text;
};

}  // namespace imap

#endif
