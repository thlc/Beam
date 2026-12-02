/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#ifndef _BmImapSessionManager_h
#define _BmImapSessionManager_h

#include <Messenger.h>

#include <map>
#include <memory>
#include <mutex>
#include <vector>
#include <string>
#include <thread>

#include "BmDaemon.h"
#include "BmImapBridge.h"
#include "BmString.h"
#include "ImapSession.h"

class BmImapAccount;
class BmImapLocalStore;

enum {
	// status update of an IMAP session, posted to the status target:
	//		"bm:account" (string), "bm:state" (int32, imap::Session::State),
	//		"bm:text" (string)
	BM_IMAP_STATUS = 'bmIS'
};

/*------------------------------------------------------------------------------*\
	BmImapSessionManager
		-	runs one persistent imap::Session (own thread) per IMAP account
		-	implements BmImapBridge: queues server operations for the GUI
\*------------------------------------------------------------------------------*/
class IMPEXPBMDAEMON BmImapSessionManager : public BmImapBridge {
public:
	BmImapSessionManager();
	~BmImapSessionManager();

	void SetStatusTarget(const BMessenger& target);
	void StartAll();
	void StopAll();

	// BmImapBridge
	void QueueFlags(const BmString& account, const BmString& mailbox, uint32 uidValidity, uint32 uid,
		uint32 flags);
	void QueueMove(const BmString& account, const BmString& fromMailbox, uint32 uidValidity,
		uint32 uid, const BmString& toMailbox, const BmString& messageId);
	void QueueExpunge(const BmString& account, const BmString& mailbox, uint32 uidValidity,
		uint32 uid, bool keepLocal);
	void QueueAppend(const BmString& account, const BmString& mailbox, const node_ref& localMail,
		uint32 flags, const BmString& messageId, const ExpungeAfter& then);
	void QueueMailboxOp(const BmString& account, MailboxOp op, const BmString& mailbox,
		const BmString& target);
	void SyncNow(const BmString& account);
	void AccountsChanged();
	std::vector<MailboxEntry> Mailboxes(const BmString& account);
	BmString SpecialMailbox(const BmString& account, const char* specialUse);
	BmString AutoSpecialMailbox(const BmString& account, const char* specialUse);
	BmString StatusText(const BmString& account);
	BmString LocalFolderFor(const BmString& account, const BmString& mailbox);

private:
	struct Context;

	std::string ConfigSignature(BmImapAccount* account) const;
	void Start(BmImapAccount* account);
	void Stop(Context* ctx);
	void JoinStopped(const std::vector<Context*>& stopping);
	void ForgetRemovedAccount(Context* ctx);
	void MigrateRenamedAccount(const BmString& oldName, BmImapAccount* account);
	Context* Find(const BmString& account);
	void Enqueue(const BmString& account, const imap::Op& op);
	std::unique_ptr<imap::Link> Connect(Context* ctx);
	void ReportStatus(Context* ctx, const imap::Session::Status& status);
	void AppendDone(Context* ctx, const imap::Op& op);
	void DeliverFollowUpsLocked();

	// serializes StopAll/AccountsChanged (never taken by session threads)
	std::mutex mLifecycleLock;
	std::mutex mLock;  // guards mContexts
	std::map<std::string, std::unique_ptr<Context> > mContexts;
	// separate lock: status reports arrive from session threads that
	// AccountsChanged() may be joining while holding mLock
	std::mutex mTargetLock;
	// EXPUNGE ops produced by session threads (AppendDone), waiting for mLock
	std::mutex mFollowUpLock;
	std::vector<std::pair<std::string, imap::Op> > mFollowUps;
	BMessenger mStatusTarget;
	BmString mStateDir;
};

extern IMPEXPBMDAEMON BmImapSessionManager* TheImapSessionManager;

#endif
