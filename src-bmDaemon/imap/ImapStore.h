/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#ifndef _ImapStore_h
#define _ImapStore_h

#include <stdint.h>

#include <map>
#include <string>
#include <vector>

#include "ImapConnection.h"

namespace imap {

// System flags the client mirrors locally (same bit values as Beam's
// BM_IMAP_FLAG_* constants).
enum {
	FLAG_SEEN = 1 << 0,
	FLAG_ANSWERED = 1 << 1,
	FLAG_FLAGGED = 1 << 2,
	FLAG_DELETED = 1 << 3,
	FLAG_DRAFT = 1 << 4,
	FLAGS_MANAGED = FLAG_SEEN | FLAG_ANSWERED | FLAG_FLAGGED | FLAG_DRAFT
};

unsigned FlagsFromNames(const std::vector<std::string>& names);
std::vector<std::string> FlagNames(unsigned flags);

struct LocalMessage {
	LocalMessage() : uidValidity(0), flags(0) {}

	uint32_t uidValidity;
	unsigned flags;		  // as currently represented locally
	std::string localId;  // opaque id of the local copy (e.g. a node ref)
};

// uid -> message, per mailbox wire name
typedef std::map<uint32_t, LocalMessage> LocalMailbox;
typedef std::map<std::string, LocalMailbox> LocalIndex;

/*
 * Local mirror of one account, implemented by the client application
 * (BFS files on Haiku, an in-memory map in tests). Messages are identified
 * by (mailbox wire name, uid); the session keeps the index returned by
 * Load() up to date through the other calls. All calls are made from the
 * session thread.
 */
class LocalStore {
public:
	virtual ~LocalStore() {}

	virtual void Load(LocalIndex& index) = 0;

	// The flags a message will actually carry after SetFlags(flags):
	// local storage may not be able to represent every combination.
	virtual unsigned Canonical(unsigned flags) const { return flags & FLAGS_MANAGED; }

	// mailbox mirror management
	virtual void EnsureMailbox(const MailboxInfo& info) = 0;
	virtual void RemoveMailbox(const std::string& wireName) = 0;
	virtual void RenameMailbox(const std::string& oldWire, const MailboxInfo& renamed) = 0;

	// message mirror management; AddMessage returns the new local id
	virtual std::string AddMessage(const std::string& wireName, uint32_t uidValidity, uint32_t uid,
		unsigned flags, const std::string& rfc822, const std::string& internalDate) = 0;
	virtual void SetFlags(const LocalMessage& msg, unsigned flags) = 0;
	virtual void RemoveMessage(const LocalMessage& msg) = 0;
	// the server no longer vouches for this copy (UIDVALIDITY changed): keep
	// it out of the mirror rather than deleting what may be the last copy
	virtual void QuarantineMessage(const std::string& wireName, const LocalMessage& msg)
	{
		(void)wireName;
		RemoveMessage(msg);
	}
	// message now lives at (wireName, uid) on the server: retag local copy
	virtual void Renumber(const LocalMessage& msg, const std::string& wireName,
		uint32_t uidValidity, uint32_t uid) = 0;
	// message had no server copy yet (APPEND) or lost it: tag/untag it
	virtual void AssignUid(const std::string& localId, const std::string& wireName,
		uint32_t uidValidity, uint32_t uid) = 0;
	// raw RFC 822 text of a local message (for APPEND); false if gone
	virtual bool ReadMessage(const std::string& localId, std::string& rfc822) = 0;

	// end of a batch of changes (one mailbox sync, one operation)
	virtual void Commit() {}
};

}  // namespace imap

#endif
