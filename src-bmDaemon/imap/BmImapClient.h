/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#ifndef _BmImapClient_h
#define _BmImapClient_h

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "BmDaemon.h"
#include "BmString.h"
#include "ImapConnection.h"

class BmImapAccount;
class BmNetEndpoint;

/*------------------------------------------------------------------------------*\
	BmImapEndpointTransport
		-	imap::Transport on top of Beam's BmNetEndpoint (and its OpenSSL
			add-on for TLS)
\*------------------------------------------------------------------------------*/
class IMPEXPBMDAEMON BmImapEndpointTransport : public imap::Transport {
public:
	BmImapEndpointTransport(const BmString& server, const BmString& clientCert,
		const BmString& acceptedCertID);
	~BmImapEndpointTransport();

	void Connect(const BmString& server, uint16 port);

	size_t Read(char* buf, size_t maxLen);
	void Write(const char* data, size_t len);
	bool WaitReadable(int timeoutMs);
	void StartTls();
	bool IsSecure() const;
	void SetReadTimeout(int timeoutMs) { mTimeoutMs = timeoutMs; }
	// reads and the TLS handshake give up soon after *flag becomes true
	void SetAbortFlag(const std::atomic<bool>* flag);
	void Close();

	// fingerprint of a certificate the user chose to "accept permanently"
	// during the last TLS handshake (empty if none)
	BmString NewAcceptedCertID() const;
	bool UserRejectedCertificate() const;

private:
	BmNetEndpoint* mEndpoint;
	int mTimeoutMs;
	bool mConnected;
	const std::atomic<bool>* mAbort;
};

/*------------------------------------------------------------------------------*\
	BmImapClient
		-	one IMAP connection for an account: connect, apply the account's
			encryption policy, authenticate, log traffic
		-	all failures are reported as imap::Error subclasses
\*------------------------------------------------------------------------------*/
class IMPEXPBMDAEMON BmImapClient {
public:
	struct ProbeResult {
		ProbeResult() : startTls(false), loginDisabled(false) {}
		bool startTls;
		bool loginDisabled;
		std::vector<std::string> mechanisms;
		BmString suggestedAuth;
		BmString suggestedEncryption;
	};

	BmImapClient(BmImapAccount* account, const BmString& logName);
	~BmImapClient();

	// see BmImapEndpointTransport::SetAbortFlag()
	void SetAbortFlag(const std::atomic<bool>* flag) { mAbort = flag; }

	// Connects and negotiates encryption; authenticates with the given
	// password unless the server greets with PREAUTH.
	void Open(const BmString& password);
	// Connects (and STARTTLS if offered) only to learn the server's
	// capabilities, then logs out.
	ProbeResult Probe();
	void Close();

	imap::Connection& Conn() { return *mConnection; }
	bool IsOpen() const { return mConnection.get() && !mConnection->IsLoggedOut(); }
	bool IsSecure() const;
	BmImapEndpointTransport& Transport() { return *mTransport; }

	// Sum of bytes received on this connection.
	uint64 BytesReceived() const { return mBytesReceived; }

private:
	void Connect(bool forProbe);
	void Log(bool outgoing, const std::string& line);

	BmImapAccount* mAccount;
	BmString mLogName;
	std::unique_ptr<BmImapEndpointTransport> mTransport;
	std::unique_ptr<imap::Connection> mConnection;
	uint64 mBytesReceived;
	const std::atomic<bool>* mAbort;
};

#endif
