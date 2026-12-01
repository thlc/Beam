/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#include "BmImapClient.h"

#include <NetAddress.h>
#include <OS.h>

#include <algorithm>

#include "BmImapAccount.h"
#include "BmRecvAccount.h"
#include "BmLogHandler.h"
#include "BmNetEndpoint.h"
#include "BmNetEndpointRoster.h"
#include "BmPrefs.h"

#undef BM_LOGNAME
#define BM_LOGNAME mLogName

/********************************************************************************\
	BmImapEndpointTransport
\********************************************************************************/

BmImapEndpointTransport::BmImapEndpointTransport(
	const BmString& server, const BmString& clientCert, const BmString& acceptedCertID)
	: mEndpoint(TheNetEndpointRoster->CreateEndpoint()),
	  mTimeoutMs(60 * 1000),
	  mConnected(false),
	  mAbort(NULL)
{
	if (!mEndpoint || mEndpoint->InitCheck() != B_OK)
		throw imap::NetworkError("unable to create network endpoint");
	BMessage info;
	info.AddString(BmNetEndpoint::MSG_CLIENT_CERT_NAME, clientCert.String());
	info.AddString(BmNetEndpoint::MSG_SERVER_NAME, server.String());
	info.AddString(BmNetEndpoint::MSG_ACCEPTED_CERT_ID, acceptedCertID.String());
	mEndpoint->SetAdditionalInfo(&info);
}

void
BmImapEndpointTransport::SetAbortFlag(const std::atomic<bool>* flag)
{
	mAbort = flag;
	mEndpoint->SetAbortFlag(flag);
}

BmImapEndpointTransport::~BmImapEndpointTransport()
{
	Close();
	delete mEndpoint;
}

void
BmImapEndpointTransport::Connect(const BmString& server, uint16 port)
{
	BNetAddress addr;
	if (addr.SetTo(server.String(), port) != B_OK)
		throw imap::NetworkError(std::string("could not resolve server ") + server.String());
	status_t err = mEndpoint->Connect(addr);
	if (err != B_OK) {
		throw imap::NetworkError(std::string("could not connect to ") + server.String() + ": "
								 + strerror(err));
	}
	mConnected = true;
}

size_t
BmImapEndpointTransport::Read(char* buf, size_t maxLen)
{
	if (!mConnected)
		throw imap::NetworkError("not connected");
	bigtime_t deadline = system_time() + (bigtime_t)mTimeoutMs * 1000;
	for (;;) {
		if (mAbort && *mAbort)
			throw imap::NetworkError("aborted");
		bigtime_t left = deadline - system_time();
		if (left <= 0)
			throw imap::NetworkError("no answer from server (timeout)");
		if (mEndpoint->IsDataPending(std::min(left, (bigtime_t)250 * 1000)))
			break;
	}
	int32 n = mEndpoint->Receive(buf, maxLen);
	if (n <= 0) {
		mConnected = false;
		throw imap::NetworkError(
			n == 0 ? "connection closed by server" : std::string(mEndpoint->ErrorStr().String()));
	}
	return (size_t)n;
}

void
BmImapEndpointTransport::Write(const char* data, size_t len)
{
	if (!mConnected)
		throw imap::NetworkError("not connected");
	while (len > 0) {
		int32 n = mEndpoint->Send(data, len);
		if (n <= 0) {
			mConnected = false;
			throw imap::NetworkError(
				std::string("send failed: ") + mEndpoint->ErrorStr().String());
		}
		data += n;
		len -= (size_t)n;
	}
}

bool
BmImapEndpointTransport::WaitReadable(int timeoutMs)
{
	if (!mConnected)
		throw imap::NetworkError("not connected");
	return mEndpoint->IsDataPending((bigtime_t)timeoutMs * 1000);
}

void
BmImapEndpointTransport::StartTls()
{
	if (!TheNetEndpointRoster->SupportsEncryption())
		throw imap::NetworkError("encryption is not available (no TLS add-on loaded)");
	if (mEndpoint->StartEncryption(BmImapAccount::ENCR_TLS) != B_OK) {
		// unusable from now on: nothing may be sent in clear on it
		mConnected = false;
		mEndpoint->Close();
		if (mAbort && *mAbort)
			throw imap::NetworkError("aborted");
		if (mEndpoint->IsStopRequested())
			throw imap::NetworkError("server certificate was rejected");
		throw imap::NetworkError(
			std::string("TLS handshake failed: ") + mEndpoint->ErrorStr().String());
	}
}

bool
BmImapEndpointTransport::IsSecure() const
{
	return mEndpoint->EncryptionIsActive();
}

void
BmImapEndpointTransport::Close()
{
	if (!mConnected)
		return;
	mConnected = false;
	if (mEndpoint->EncryptionIsActive())
		mEndpoint->StopEncryption();
	mEndpoint->Close();
}

BmString
BmImapEndpointTransport::NewAcceptedCertID() const
{
	return mEndpoint->NewAcceptedCertID();
}

bool
BmImapEndpointTransport::UserRejectedCertificate() const
{
	return mEndpoint->IsStopRequested();
}

/********************************************************************************\
	BmImapClient
\********************************************************************************/

BmImapClient::BmImapClient(BmImapAccount* account, const BmString& logName)
	: mAccount(account),
	  mLogName(logName),
	  mBytesReceived(0),
	  mAbort(NULL)
{
}

BmImapClient::~BmImapClient()
{
	try {
		Close();
	} catch (...) {
	}
}

void
BmImapClient::Log(bool outgoing, const std::string& line)
{
	BM_LOG2(BM_LogRecv, BmString(outgoing ? "--> " : "<-- ") << line.c_str());
}

bool
BmImapClient::IsSecure() const
{
	return mTransport.get() && mTransport->IsSecure();
}

void
BmImapClient::Connect(bool forProbe)
{
	Close();
	mTransport.reset(new BmImapEndpointTransport(
		mAccount->Server(), mAccount->ClientCertificate(), mAccount->AcceptedCertID()));
	int timeout = ThePrefs ? (int)ThePrefs->GetInt("ReceiveTimeout", 60) : 60;
	mTransport->SetReadTimeout(std::max(timeout, 10) * 1000);
	mTransport->SetAbortFlag(mAbort);
	BM_LOG(BM_LogRecv, BmString("Connecting to ") << mAccount->Server() << ":"
												   << mAccount->PortNr());
	mTransport->Connect(mAccount->Server(), mAccount->PortNr());

	mConnection.reset(new imap::Connection(*mTransport));
	mConnection->SetTrafficLogger(
		[this](bool outgoing, const std::string& line) { Log(outgoing, line); });
	mConnection->SetProgressHandler([this](uint64_t bytes) { mBytesReceived = bytes; });

	BmString encryption = mAccount->EncryptionType();
	bool implicitTls = encryption.ICompare(BmImapAccount::ENCR_TLS) == 0
					   || encryption.ICompare(BmImapAccount::ENCR_SSL) == 0;
	if (implicitTls)
		mTransport->StartTls();
	mConnection->ReadGreeting();
	if (implicitTls)
		return;

	bool wantStartTls = encryption.ICompare(BmImapAccount::ENCR_STARTTLS) == 0;
	bool autoMode = encryption.ICompare(BmImapAccount::ENCR_AUTO) == 0;
	bool offered = mConnection->HasCapability("STARTTLS");
	if (offered && (wantStartTls || autoMode || forProbe)) {
		mConnection->StartTls();
		mConnection->RefreshCapabilities();
	} else if (wantStartTls)
		throw imap::NetworkError("server does not offer STARTTLS, but the account requires it");
	else if (autoMode && !forProbe) {
		// never fall back to plaintext silently:
		throw imap::NetworkError("server offers no encryption; set the account's encryption "
								 "to <none> explicitly to allow unencrypted connections");
	}
}

void
BmImapClient::Open(const BmString& password)
{
	Connect(false);
	BmString certID = mTransport->NewAcceptedCertID();
	if (certID.Length() && certID != mAccount->AcceptedCertID()) {
		// the user accepted the certificate permanently: persist right away
		mAccount->AcceptedCertID(certID);
		TheRecvAccountList->MarkAsChanged();
		TheRecvAccountList->Store();
	}

	BmString auth = mAccount->AuthMethod();
	if (auth == BmImapAccount::AUTH_NONE)
		return;
	if (auth == BmImapAccount::AUTH_AUTO || auth == BmImapAccount::AUTH_DIGEST_MD5)
		auth = "";
	try {
		mConnection->Authenticate(mAccount->Username().String(), password.String(), auth.String());
	} catch (imap::CommandError& e) {
		throw imap::AuthError(e.text.empty() ? e.what() : e.text);
	}
	// capabilities may change after login
	mConnection->Capabilities();
	BM_LOG(BM_LogRecv, BmString("Logged in to ") << mAccount->Server()
												 << (IsSecure() ? " (encrypted)" : " (unencrypted)"));
}

BmImapClient::ProbeResult
BmImapClient::Probe()
{
	ProbeResult result;
	Connect(true);
	BmString certID = mTransport->NewAcceptedCertID();
	if (certID.Length() && certID != mAccount->AcceptedCertID())
		mAccount->AcceptedCertID(certID);
	result.startTls = mTransport->IsSecure()
					  && mAccount->EncryptionType().ICompare(BmImapAccount::ENCR_TLS) != 0
					  && mAccount->EncryptionType().ICompare(BmImapAccount::ENCR_SSL) != 0;
	result.mechanisms = mConnection->AuthMechanisms();
	result.loginDisabled = mConnection->HasCapability("LOGINDISABLED");
	const std::vector<std::string>& mechs = result.mechanisms;
	if (std::find(mechs.begin(), mechs.end(), "CRAM-MD5") != mechs.end())
		result.suggestedAuth = BmImapAccount::AUTH_CRAM_MD5;
	else if (std::find(mechs.begin(), mechs.end(), "PLAIN") != mechs.end())
		result.suggestedAuth = BmImapAccount::AUTH_PLAIN;
	else
		result.suggestedAuth = BmImapAccount::AUTH_LOGIN;
	if (result.startTls)
		result.suggestedEncryption = BmImapAccount::ENCR_STARTTLS;
	else if (mTransport->IsSecure())
		result.suggestedEncryption = mAccount->EncryptionType();
	Close();
	return result;
}

void
BmImapClient::Close()
{
	if (mConnection.get()) {
		try {
			if (!mConnection->IsLoggedOut())
				mConnection->Logout();
		} catch (imap::Error&) {
		}
	}
	mConnection.reset();
	if (mTransport.get())
		mTransport->Close();
	mTransport.reset();
}
