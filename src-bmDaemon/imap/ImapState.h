/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#ifndef _ImapState_h
#define _ImapState_h

#include <stdint.h>

#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "ImapConnection.h"

namespace imap {

struct MailboxState {
	MailboxState() : uidValidity(0), highestModSeq(0), uidNext(0) {}

	uint32_t uidValidity;
	uint64_t highestModSeq;
	uint32_t uidNext;
};

/*
 * Per-account sync state plus the last known server mailbox list,
 * persisted as a small text file. Thread-safe.
 */
class StateFile {
public:
	explicit StateFile(const std::string& path);

	bool Load();
	void Save();

	MailboxState Get(const std::string& wireName);
	void Set(const std::string& wireName, const MailboxState& state);
	void Forget(const std::string& wireName);

	std::vector<MailboxInfo> Mailboxes();
	void SetMailboxes(const std::vector<MailboxInfo>& boxes);

private:
	std::mutex mLock;
	std::string mPath;
	std::map<std::string, MailboxState> mStates;
	std::vector<MailboxInfo> mMailboxes;
};

struct Op {
	enum Type {
		FLAGS,			 // mailbox, uids[0], flags = desired managed flags
		MOVE,			 // mailbox -> target, uids, messageId (UIDPLUS fallback)
		EXPUNGE,		 // mailbox, uids: \Deleted + UID EXPUNGE (flags: EXPUNGE_KEEP_LOCAL)
		APPEND,			 // target, localId, flags, messageId
		CREATE,			 // mailbox
		DELETE_MAILBOX,	 // mailbox
		RENAME,			 // mailbox -> target
		SUBSCRIBE,		 // mailbox
		UNSUBSCRIBE		 // mailbox
	};

	// EXPUNGE only: the local copy is still wanted (e.g. a re-saved draft)
	static const unsigned EXPUNGE_KEEP_LOCAL = 1;

	Op() : id(0), type(FLAGS), uidValidity(0), flags(0), attempts(0), thenUidValidity(0), thenUid(0),
		thenFlags(0) {}

	std::string Describe() const;

	uint64_t id;
	Type type;
	std::string mailbox;
	std::string target;
	std::vector<uint32_t> uids;
	// FLAGS, MOVE, EXPUNGE: mailbox UIDVALIDITY the uids belong to (0: unknown)
	uint32_t uidValidity;
	unsigned flags;
	std::string localId;
	std::string messageId;
	int attempts;

	// APPEND only: once the copy is safely on the server, expunge its source
	// (thenMailbox, thenUid) in account thenAccount, with thenFlags as for an
	// EXPUNGE. Empty thenAccount: nothing to do.
	std::string thenAccount;
	std::string thenMailbox;
	uint32_t thenUidValidity;
	uint32_t thenUid;
	unsigned thenFlags;
};

/*
 * Persistent FIFO of operations to perform on the server. Enqueued by the
 * UI thread, consumed by the session thread. Written to disk on every
 * change so nothing is lost if the client is killed while offline.
 */
class OpQueue {
public:
	explicit OpQueue(const std::string& path);

	bool Load();

	// returns the op id; FLAGS ops for the same message replace older ones
	uint64_t Enqueue(Op op);
	bool Front(Op& op);
	void Done(uint64_t id);
	// records a failed attempt (order is kept: later ops may depend on it);
	// returns the number of attempts so far
	int CountAttempt(uint64_t id);
	// a message moved on the server: queued single-message ops still naming
	// its old (mailbox, uid) now name the new one
	void Redirect(const std::string& mailbox, uint32_t uidValidity, uint32_t uid,
		const std::string& newMailbox, uint32_t newUidValidity, uint32_t newUid);
	size_t Size();
	bool Empty() { return Size() == 0; }
	std::vector<Op> Snapshot();

	// Pending FLAGS op target for a message, if any.
	bool PendingFlags(const std::string& mailbox, uint32_t uid, unsigned& flags);

private:
	void SaveLocked();

	std::mutex mLock;
	std::string mPath;
	std::deque<Op> mOps;
	uint64_t mNextId;
};

}  // namespace imap

#endif
