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

	// uidValidity: of the mailbox when the uid was learned; the op is dropped
	// if the mailbox was reset meanwhile, so it never hits another message
	virtual void QueueFlags(const BmString& account, const BmString& mailbox, uint32 uidValidity,
		uint32 uid, uint32 flags) = 0;
	virtual void QueueMove(const BmString& account, const BmString& fromMailbox,
		uint32 uidValidity, uint32 uid, const BmString& toMailbox, const BmString& messageId) = 0;
	// keepLocal: only the server copy is obsolete (e.g. a re-saved draft)
	virtual void QueueExpunge(const BmString& account, const BmString& mailbox, uint32 uidValidity,
		uint32 uid, bool keepLocal = false) = 0;
	// a server copy to expunge once an APPEND has succeeded (a move between
	// accounts, a re-saved draft): never before, so a failed upload loses nothing
	struct ExpungeAfter {
		ExpungeAfter() : uidValidity(0), uid(0), keepLocal(false) {}
		ExpungeAfter(const BmString& acc, const BmString& box, uint32 validity, uint32 u, bool keep)
			: account(acc), mailbox(box), uidValidity(validity), uid(u), keepLocal(keep) {}
		BmString account;
		BmString mailbox;
		uint32 uidValidity;
		uint32 uid;
		bool keepLocal;
	};
	virtual void QueueAppend(const BmString& account, const BmString& mailbox,
		const node_ref& localMail, uint32 flags, const BmString& messageId,
		const ExpungeAfter& then = ExpungeAfter()) = 0;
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
	// the same, ignoring the account's own choice (BmImapAccount::ServerFolder)
	virtual BmString AutoSpecialMailbox(const BmString& account, const char* specialUse) = 0;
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

class BmMail;

// IMAP account (name) of the receiving account behind a mail's identity,
// empty if that is no IMAP account
IMPEXPBMMAILKIT BmString BmImapAccountForIdentity(const BmString& identityName);
// local sub-path of the mirror of the account's special mailbox
// ("\\Sent", "\\Drafts"), empty if unavailable; mailbox gets the wire name
IMPEXPBMMAILKIT BmString BmImapSpecialFolder(
	const BmString& account, const char* specialUse, BmString& mailbox);
// files a successfully sent mail into the IMAP Sent mailbox of its identity
IMPEXPBMMAILKIT void BmImapFileSentMail(BmMail* mail);

// Filing a mail from an IMAP account as spam: it goes into the account's
// Junk mailbox instead of the local spam folder.
struct BmImapJunkMove {
	BmImapJunkMove() : uidValidity(0), uid(0) {}
	BmString account;
	BmString fromMailbox;
	uint32 uidValidity;
	uint32 uid;
	BmString toMailbox;
	BmString messageId;
};
// replaces folderName (the local spam folder) by the sub-path of the Junk
// mirror and fills move; false (nothing changed) if the mail is not on a
// server or its account has no Junk mailbox
IMPEXPBMMAILKIT bool BmImapSpamToJunk(BmMail* mail, BmString& folderName, BmImapJunkMove& move);
// to be called once the mail has been moved locally
IMPEXPBMMAILKIT void BmImapQueueJunkMove(const BmImapJunkMove& move);

// directory attributes marking a local folder as an IMAP mailbox mirror
extern IMPEXPBMMAILKIT const char* BM_FOLDER_ATTR_IMAP_ACCOUNT;
extern IMPEXPBMMAILKIT const char* BM_FOLDER_ATTR_IMAP_MAILBOX;

// local folder (under the mailbox root) receiving mirror copies the server
// no longer vouches for, e.g. after a UIDVALIDITY change
#define BM_IMAP_QUARANTINE_FOLDER "IMAP quarantine"

#endif
