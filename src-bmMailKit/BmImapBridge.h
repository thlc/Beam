/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#ifndef _BmImapBridge_h
#define _BmImapBridge_h

#include <Node.h>

#include <vector>

#include "BmMailKit.h"
#include "BmString.h"

class BmMailRef;

/*------------------------------------------------------------------------------*\
	BmImapBridge
		-	lets mail-kit and GUI code hand server-side work to the IMAP
			session manager (which lives in bmDaemon, a library that links
			against the mail-kit, not the other way around)
		-	mailbox names are IMAP wire names (modified UTF-7)
		-	all methods are thread-safe and return immediately
\*------------------------------------------------------------------------------*/
class IMPEXPBMMAILKIT BmImapBridge {
public:
	enum MailboxOp {
		MAILBOX_CREATE,
		MAILBOX_DELETE,
		MAILBOX_RENAME,
		MAILBOX_SUBSCRIBE,
		MAILBOX_UNSUBSCRIBE
	};

	struct MailboxEntry {
		BmString wireName;
		BmString name;		   // UTF-8
		char delimiter;		   // 0 if flat
		bool subscribed;
		bool selectable;
		BmString specialUse;  // "\\Sent", "\\Trash", ...
	};

	virtual ~BmImapBridge() {}

	virtual void QueueFlags(
		const BmString& account, const BmString& mailbox, uint32 uid, uint32 flags) = 0;
	virtual void QueueMove(const BmString& account, const BmString& fromMailbox, uint32 uid,
		const BmString& toMailbox, const BmString& messageId) = 0;
	virtual void QueueExpunge(const BmString& account, const BmString& mailbox, uint32 uid) = 0;
	virtual void QueueAppend(const BmString& account, const BmString& mailbox,
		const node_ref& localMail, uint32 flags, const BmString& messageId) = 0;
	virtual void QueueMailboxOp(const BmString& account, MailboxOp op, const BmString& mailbox,
		const BmString& target = BmString()) = 0;

	// account empty: all accounts
	virtual void SyncNow(const BmString& account) = 0;
	// account settings changed (added, removed, edited)
	virtual void AccountsChanged() = 0;

	// last known mailbox list of an account (from the server)
	virtual std::vector<MailboxEntry> Mailboxes(const BmString& account) = 0;
	// wire name of the account's mailbox with that special use, empty if none
	virtual BmString SpecialMailbox(const BmString& account, const char* specialUse) = 0;
	virtual BmString StatusText(const BmString& account) = 0;
	// sub-path (relative to the mailbox root) of a mailbox's local mirror
	virtual BmString LocalFolderFor(const BmString& account, const BmString& mailbox) = 0;
};

extern IMPEXPBMMAILKIT BmImapBridge* TheImapBridge;

// MAIL:beam/imap-uid holds "<uidvalidity>:<uid>"
IMPEXPBMMAILKIT BmString BmImapUidString(uint32 uidValidity, uint32 uid);
IMPEXPBMMAILKIT bool BmParseImapUid(const BmString& s, uint32& uidValidity, uint32& uid);

// IMAP system flags <-> Beam's single-valued mail status (+ flagged attribute)
IMPEXPBMMAILKIT uint32 BmImapFlagsForStatus(const BmString& status, bool flagged);
IMPEXPBMMAILKIT const char* BmStatusForImapFlags(uint32 flags);

// directory attributes marking a local folder as an IMAP mailbox mirror
extern IMPEXPBMMAILKIT const char* BM_FOLDER_ATTR_IMAP_ACCOUNT;
extern IMPEXPBMMAILKIT const char* BM_FOLDER_ATTR_IMAP_MAILBOX;

#endif
