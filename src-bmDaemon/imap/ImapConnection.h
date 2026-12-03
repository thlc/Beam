/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#ifndef _ImapConnection_h
#define _ImapConnection_h

#include <stdint.h>

#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "ImapParser.h"
#include "ImapTransport.h"

namespace imap {

struct MailboxInfo {
	MailboxInfo() : delimiter(0), subscribed(false) {}

	bool HasFlag(const char* flag) const;	// flag uppercased, e.g. "\\NOSELECT"
	bool IsSelectable() const;

	std::string name;	   // as on the wire (modified UTF-7)
	std::string utf8Name;  // decoded
	char delimiter;		   // 0 if the server reported NIL
	std::set<std::string> flags;
	bool subscribed;
	std::string specialUse;	 // "\\Sent", "\\Trash", ... (as sent), empty if none
};

struct FetchItem {
	FetchItem()
		: seq(0),
		  uid(0),
		  hasFlags(false),
		  modseq(0),
		  size(0),
		  hasBody(false)
	{
	}

	bool HasFlag(const char* flag) const;	// case-insensitive

	uint32_t seq;
	uint32_t uid;
	bool hasFlags;
	std::vector<std::string> flags;
	uint64_t modseq;
	uint32_t size;
	std::string internalDate;
	bool hasBody;
	std::string body;  // first BODY[...] / RFC822 item received
	std::map<std::string, Value> items;	 // every item by uppercased name
};

struct SelectInfo {
	SelectInfo()
		: exists(0),
		  uidValidity(0),
		  uidNext(0),
		  highestModSeq(0),
		  noModSeq(false),
		  readOnly(false)
	{
	}

	uint32_t exists;
	uint32_t uidValidity;
	uint32_t uidNext;
	uint64_t highestModSeq;
	bool noModSeq;
	bool readOnly;
	std::vector<std::string> flags;
	std::vector<std::string> permanentFlags;
	// QRESYNC: uids reported as VANISHED (EARLIER) and flag changes:
	std::vector<uint32_t> vanished;
	std::vector<FetchItem> changed;
};

struct CopyUid {
	CopyUid() : valid(false), uidValidity(0) {}

	bool valid;
	uint32_t uidValidity;
	std::vector<uint32_t> sourceUids;
	std::vector<uint32_t> destUids;
};

struct AppendUid {
	AppendUid() : valid(false), uidValidity(0), uid(0) {}

	bool valid;
	uint32_t uidValidity;
	uint32_t uid;
};

class Command {
public:
	explicit Command(const std::string& name);

	Command& Atom(const std::string& s);		 // raw token, caller guarantees syntax
	Command& String(const std::string& s);	 // astring: quoted or literal as needed
	Command& Mailbox(const std::string& utf8);	// UTF-8 name -> modified UTF-7 astring
	Command& RawMailbox(const std::string& wireName);
	Command& Literal(const std::string& data);	 // always sent as literal
	Command& Sensitive();  // never log arguments (credentials)

	struct Segment {
		bool literal;
		std::string data;
	};

	const std::string& Name() const { return mName; }
	const std::vector<Segment>& Segments() const { return mSegments; }
	bool IsSensitive() const { return mSensitive; }

private:
	void AppendText(const std::string& s);

	std::string mName;
	std::vector<Segment> mSegments;
	bool mSensitive;
};

class Connection {
public:
	typedef std::function<void(const Response&)> ResponseHandler;
	// outgoing == true for client->server traffic
	typedef std::function<void(bool outgoing, const std::string& line)> TrafficLogger;
	typedef std::function<void(uint64_t bytesRead)> ProgressHandler;

	explicit Connection(Transport& transport);

	void SetTrafficLogger(const TrafficLogger& logger) { mLogger = logger; }
	// Receives untagged responses that no command handler consumed
	// (EXISTS, EXPUNGE, unsolicited FETCH, VANISHED, ...).
	void SetUnsolicitedHandler(const ResponseHandler& h) { mUnsolicited = h; }
	void SetProgressHandler(const ProgressHandler& h) { mProgress = h; }

	// Reads the server greeting. Returns true if the session is PREAUTH.
	bool ReadGreeting();

	const std::set<std::string>& Capabilities();
	bool HasCapability(const std::string& cap);
	std::vector<std::string> AuthMechanisms();
	void RefreshCapabilities();

	void StartTls();
	// mechanism: "" (best available), "PLAIN", "LOGIN" or "CRAM-MD5".
	void Authenticate(
		const std::string& user, const std::string& password, const std::string& mechanism);
	void Logout();
	bool IsLoggedOut() const { return mClosed; }

	// Sends a command and reads responses up to its tagged completion.
	// Untagged responses go to handler (if given) or the unsolicited handler.
	// Throws CommandError on NO/BAD unless allowFailure is set.
	Response Execute(
		const Command& cmd, const ResponseHandler& handler = ResponseHandler(), bool allowFailure = false);

	// Typed helpers
	std::vector<MailboxInfo> ListMailboxes();
	SelectInfo Select(const std::string& wireName, bool readOnly = false, uint32_t knownUidValidity = 0,
		uint64_t knownModSeq = 0);
	void UidFetch(const std::string& uidSet, const std::string& items,
		const std::function<void(const FetchItem&)>& onItem, uint64_t changedSince = 0,
		std::vector<uint32_t>* vanished = NULL);
	void UidStore(const std::string& uidSet, const std::string& action,
		const std::vector<std::string>& flags);
	CopyUid UidCopy(const std::string& uidSet, const std::string& destWireName);
	CopyUid UidMove(const std::string& uidSet, const std::string& destWireName);
	void UidExpunge(const std::string& uidSet);
	std::vector<uint32_t> UidSearch(const std::string& criteria);
	AppendUid Append(const std::string& wireName, const std::vector<std::string>& flags,
		const std::string& internalDate, const std::string& message);
	void Create(const std::string& wireName);
	void Delete(const std::string& wireName);
	void Rename(const std::string& oldWireName, const std::string& newWireName);
	void Subscribe(const std::string& wireName, bool subscribe);
	std::map<std::string, uint64_t> Status(const std::string& wireName, const std::string& items);
	void Enable(const std::string& extensions);
	void Noop();
	void Close();  // CLOSE (silently expunges \Deleted) or UNSELECT
	void Unselect();

	// IDLE: Start, then Wait repeatedly (handler receives untagged data),
	// then Done. Wait returns true if at least one response was handled.
	void IdleStart();
	bool IdleWait(int timeoutMs);
	void IdleDone();
	bool IsIdling() const { return mIdleTag.size() > 0; }

	const std::string& SelectedMailbox() const { return mSelected; }
	uint32_t SelectedUidValidity() const { return mSelectedUidValidity; }
	bool IsEnabled(const std::string& extension) const { return mEnabled.count(ToUpper(extension)) > 0; }

	static FetchItem ParseFetch(const Response& r);
	static CopyUid ParseCopyUid(const Response& r);

private:
	std::string NextTag();
	void Send(const std::string& data, bool log, const std::string& logText = "");
	Response ReadOne();
	void Dispatch(const Response& r, const ResponseHandler& handler);
	void NoteCapabilities(const Response& r);
	void LogResponse(const Response& r);
	void AuthenticateCramMd5(const std::string& user, const std::string& password);

	Transport& mTransport;
	Parser mParser;
	TrafficLogger mLogger;
	ResponseHandler mUnsolicited;
	ProgressHandler mProgress;
	std::set<std::string> mCaps;
	bool mCapsKnown;
	uint32_t mTagCounter;
	bool mClosed;
	bool mExpectBye;
	std::set<std::string> mEnabled;
	std::string mSelected;
	uint32_t mSelectedUidValidity;
	std::string mIdleTag;
};

}  // namespace imap

#endif
