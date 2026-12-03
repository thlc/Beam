/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#ifndef _BmImapLocalStore_h
#define _BmImapLocalStore_h

#include <Entry.h>
#include <Node.h>

#include <map>
#include <mutex>
#include <set>
#include <string>

#include "BmDaemon.h"
#include "BmString.h"
#include "ImapStore.h"

class BDirectory;

/*------------------------------------------------------------------------------*\
	BmImapLocalStore
		-	mirrors one IMAP account below <mailbox>/<account>/ as Beam mail
			files (one BFS file per message, MAIL:* attributes)
		-	a message's server identity is kept in its attributes
			(MAIL:beam/imap-folder, MAIL:beam/imap-uid), not in its location,
			so mails moved locally keep their identity until the server
			confirms the move
		-	local ids are node refs ("device:node"), stable across moves
\*------------------------------------------------------------------------------*/
class IMPEXPBMDAEMON BmImapLocalStore : public imap::LocalStore {
public:
	BmImapLocalStore(const BmString& accountName, const BmString& rootFolder, const BmString& logName);

	void Load(imap::LocalIndex& index);
	unsigned Canonical(unsigned flags) const;

	void EnsureMailbox(const imap::MailboxInfo& info);
	void RemoveMailbox(const std::string& wireName);
	void RenameMailbox(const std::string& oldWire, const imap::MailboxInfo& renamed);

	std::string AddMessage(const std::string& wireName, uint32_t uidValidity, uint32_t uid,
		unsigned flags, const std::string& rfc822, const std::string& internalDate);
	void SetFlags(const imap::LocalMessage& msg, unsigned flags);
	void RemoveMessage(const imap::LocalMessage& msg);
	void QuarantineMessage(const std::string& wireName, const imap::LocalMessage& msg);
	void Renumber(const imap::LocalMessage& msg, const std::string& wireName, uint32_t uidValidity,
		uint32_t uid);
	void AssignUid(const std::string& localId, const std::string& wireName, uint32_t uidValidity,
		uint32_t uid);
	bool ReadMessage(const std::string& localId, std::string& rfc822);
	void Commit();

	static std::string LocalIdFor(const node_ref& nref);

	// number of unread mails added to the INBOX since the last call;
	// from/subject are those of the last one
	int32 TakeNewMail(BmString& from, BmString& subject);

	// sub-path (relative to the mailbox root) of a mailbox mirror
	BmString SubPathFor(const imap::MailboxInfo& info) const { return SubPathFor(mRoot, info); }
	static BmString SubPathFor(const BmString& root, const imap::MailboxInfo& info);

private:
	void Scan(BDirectory& dir, const BmString& subPath, imap::LocalIndex* index);
	bool EnsureFolder(const BmString& subPath);
	bool FindRef(const std::string& localId, entry_ref& ref);
	bool MailboxPath(const std::string& wireName, BmString& subPath);
	void Tag(const entry_ref& ref, const std::string& wireName, uint32_t uidValidity, uint32_t uid,
		bool setAccount);
	void MoveIntoMailbox(entry_ref& ref, const std::string& wireName);
	bool IsInAccountTree(const entry_ref& ref) const;
	BmString FullPath(const BmString& subPath) const;

	BmString mAccount;
	BmString mRoot;
	BmString mLogName;
	std::map<std::string, entry_ref> mRefs;		  // local id -> current location
	std::map<std::string, BmString> mMailboxPaths;  // wire name -> sub-path
	std::mutex mNewMailLock;
	int32 mNewMailCount;
	BmString mNewMailFrom;
	BmString mNewMailSubject;
	// folders whose files were removed or moved: Beam's node monitor may
	// drop events under load, their ref lists are re-read on Commit()
	std::set<std::string> mTouchedFolders;
	void Touch(const entry_ref& ref);
};

#endif
