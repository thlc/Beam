/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#include "BmImapSessionManager.h"

#include <Directory.h>
#include <FindDirectory.h>
#include <Beep.h>
#include <Message.h>
#include <Notification.h>

#include "BmImapAccount.h"
#include "BmMail.h"
#include "BmPrefs.h"
#include "BmStorageUtil.h"
#include "BmImapClient.h"
#include "BmImapLocalStore.h"
#include "BmLogHandler.h"
#include "BmRecvAccount.h"
#include "BmRosterBase.h"
#include "ImapUtil.h"

BmImapSessionManager* TheImapSessionManager = NULL;

static void
NotifyNewMail(const BmString& account, int32 count, const BmString& from, const BmString& subject)
{
	BmString content;
	if (count == 1)
		content << from << ": " << subject;
	else
		content << count << " new mails";
	BNotification notification(B_INFORMATION_NOTIFICATION);
	notification.SetGroup("Beamap");
	notification.SetTitle(account.String());
	notification.SetContent(content.String());
	notification.SetMessageID((BmString("beamap-newmail-") << account).String());
	notification.SetOnClickApp("application/x-vnd.beamap");
	notification.Send();
}

struct BmImapSessionManager::Context {
	BmString account;
	BmString logName;
	std::string signature;
	BmRef<BmImapAccount> accountRef;
	std::unique_ptr<imap::StateFile> state;
	std::unique_ptr<imap::OpQueue> ops;
	std::unique_ptr<BmImapLocalStore> store;
	std::unique_ptr<imap::Session> session;
	std::thread thread;
	std::mutex statusLock;
	BmString statusText;
	std::mutex passwordLock;
	BmString password;	// entered by the user for this session (not stored)
};

namespace {

class BmImapLink : public imap::Link {
public:
	BmImapLink(BmImapAccount* account, const BmString& logName)
		: mClient(account, logName)
	{
	}
	BmImapClient& Client() { return mClient; }
	imap::Connection& Conn() { return mClient.Conn(); }

private:
	BmImapClient mClient;
};

}  // namespace

BmImapSessionManager::BmImapSessionManager()
{
	mStateDir = BmString(BeamRoster->SettingsPath()) << "/IMAP";
	create_directory(mStateDir.String(), 0755);
}

BmImapSessionManager::~BmImapSessionManager()
{
	StopAll();
}

void
BmImapSessionManager::SetStatusTarget(const BMessenger& target)
{
	std::lock_guard<std::mutex> lock(mTargetLock);
	mStatusTarget = target;
}

std::string
BmImapSessionManager::ConfigSignature(BmImapAccount* acc) const
{
	BmString sig;
	sig << acc->Name() << "|" << acc->Server() << "|" << acc->PortNr() << "|" << acc->Username()
		<< "|" << acc->Password() << "|" << acc->PwdStoredOnDisk() << "|" << acc->EncryptionType()
		<< "|" << acc->AuthMethod() << "|" << acc->UseIdle() << "|" << acc->CheckInterval() << "|"
		<< acc->ClientCertificate();
	return sig.String();
}

BmImapSessionManager::Context*
BmImapSessionManager::Find(const BmString& account)
{
	std::map<std::string, std::unique_ptr<Context> >::iterator it
		= mContexts.find(account.String());
	return it == mContexts.end() ? NULL : it->second.get();
}

void
BmImapSessionManager::ReportStatus(Context* ctx, const imap::Session::Status& status)
{
	BmString text;
	switch (status.state) {
		case imap::Session::OFFLINE:
			text = "offline";
			break;
		case imap::Session::CONNECTING:
			text = "connecting...";
			break;
		case imap::Session::SYNCING:
			text = status.message.c_str();
			if (!status.mailbox.empty())
				text << " " << status.mailbox.c_str();
			if (status.total)
				text << " (" << status.done << "/" << status.total << ")";
			break;
		case imap::Session::IDLE:
		case imap::Session::WAITING:
			text = "up to date";
			break;
		case imap::Session::FAILED:
			text = BmString("error: ") << status.message.c_str();
			break;
		case imap::Session::AUTH_FAILED:
			text = BmString("login failed: ") << status.message.c_str();
			break;
		case imap::Session::STOPPED:
			text = "stopped";
			break;
	}
	{
		std::lock_guard<std::mutex> lock(ctx->statusLock);
		if (ctx->statusText == text)
			return;
		ctx->statusText = text;
	}
	if (status.state == imap::Session::FAILED || status.state == imap::Session::AUTH_FAILED)
		BmLogHandler::Log(ctx->logName, text);
	if (status.state == imap::Session::IDLE || status.state == imap::Session::WAITING) {
		BmString from, subject;
		int32 newMails = ctx->store->TakeNewMail(from, subject);
		if (newMails > 0) {
			BmLogHandler::Log(ctx->logName, BmString("") << newMails << " new mail(s)");
			if (ThePrefs->GetBool("BeepWhenNewMailArrived", true))
				system_beep("New E-mail");
			if (ThePrefs->GetBool("NotifyWhenNewMailArrived", true))
				NotifyNewMail(ctx->account, newMails, from, subject);
		}
	}
	BMessage msg(BM_IMAP_STATUS);
	msg.AddString("bm:account", ctx->account.String());
	msg.AddInt32("bm:state", (int32)status.state);
	msg.AddString("bm:text", text.String());
	BMessenger target;
	{
		std::lock_guard<std::mutex> lock(mTargetLock);
		target = mStatusTarget;
	}
	if (target.IsValid())
		target.SendMessage(&msg);
}

std::unique_ptr<imap::Link>
BmImapSessionManager::Connect(Context* ctx)
{
	BmImapAccount* acc = ctx->accountRef.Get();
	BmString password;
	if (acc->PwdStoredOnDisk())
		password = acc->Password();
	else {
		std::lock_guard<std::mutex> lock(ctx->passwordLock);
		password = ctx->password;
	}
	if (!password.Length() && acc->AuthMethod() != BmImapAccount::AUTH_NONE) {
		BmString text = BmString("Please enter the password for IMAP account <") << acc->Name()
																					<< ">:";
		if (!BeamGuiRoster || !BeamGuiRoster->AskUserForPwd(text, password))
			throw imap::AuthError("no password given");
	}
	BmImapLink* link = new BmImapLink(acc, ctx->logName);
	std::unique_ptr<imap::Link> result(link);
	link->Client().SetAbortFlag(&ctx->session->StopFlag());
	try {
		link->Client().Open(password);
	} catch (imap::AuthError&) {
		std::lock_guard<std::mutex> lock(ctx->passwordLock);
		ctx->password = "";
		throw;
	}
	if (!acc->PwdStoredOnDisk()) {
		std::lock_guard<std::mutex> lock(ctx->passwordLock);
		ctx->password = password;
	}
	return result;
}

void
BmImapSessionManager::Start(BmImapAccount* acc)
{
	std::unique_ptr<Context> ctx(new Context);
	ctx->account = acc->Name();
	ctx->logName = BmString("IMAP_") << acc->Name();
	ctx->signature = ConfigSignature(acc);
	ctx->accountRef = acc;
	BmString base = mStateDir + "/" + acc->MailboxRootFolder();
	ctx->state.reset(new imap::StateFile((base + ".state").String()));
	ctx->state->Load();
	ctx->ops.reset(new imap::OpQueue((base + ".ops").String()));
	ctx->ops->Load();
	ctx->store.reset(new BmImapLocalStore(acc->Name(), acc->MailboxRootFolder(), ctx->logName));

	imap::Session::Config cfg;
	cfg.useIdle = acc->UseIdle();
	cfg.fullSyncSec = acc->CheckInterval() > 0 ? acc->CheckInterval() * 60 : 15 * 60;
	Context* raw = ctx.get();
	ctx->session.reset(new imap::Session(*ctx->store, *ctx->state, *ctx->ops,
		[this, raw]() { return Connect(raw); }, cfg));
	ctx->session->SetLogger([raw](const std::string& line) {
		BmLogHandler::Log(raw->logName, BmString(line.c_str()));
	});
	ctx->session->SetAppendedHandler([this, raw](const imap::Op& op) { AppendDone(raw, op); });
	ctx->session->SetStatusHandler(
		[this, raw](const imap::Session::Status& status) { ReportStatus(raw, status); });
	BmLogHandler::Log(ctx->logName, BmString("Starting IMAP session for ") << acc->Name());
	ctx->thread = std::thread([raw]() {
		try {
			raw->session->Run();
		} catch (std::exception& e) {
			BmLogHandler::Log(raw->logName, BmString("IMAP session died: ") << e.what());
		}
	});
	mContexts[acc->Name().String()] = std::move(ctx);
}

void
BmImapSessionManager::Stop(Context* ctx)
{
	ctx->session->Stop();
	if (ctx->thread.joinable())
		ctx->thread.join();
	ctx->state->Save();
}

static void
RetagTree(BDirectory& dir, const BmString& oldName, const BmString& newName)
{
	BEntry entry;
	dir.Rewind();
	while (dir.GetNextEntry(&entry) == B_OK) {
		BNode node(&entry);
		const char* attr = entry.IsDirectory() ? BM_FOLDER_ATTR_IMAP_ACCOUNT : BM_MAIL_ATTR_ACCOUNT;
		BmString value;
		if (BmReadStringAttr(&node, attr, value) && value == oldName) {
			node.RemoveAttr(attr);
			node.WriteAttr(attr, B_STRING_TYPE, 0, newName.String(), newName.Length() + 1);
		}
		if (entry.IsDirectory()) {
			BDirectory sub(&entry);
			RetagTree(sub, oldName, newName);
		}
	}
}

void
BmImapSessionManager::MigrateRenamedAccount(const BmString& oldName, BmImapAccount* acc)
{
	BmString newName = acc->Name();
	BmString oldRoot = BmImapAccount::RootFolderForName(oldName);
	BmString newRoot = acc->MailboxRootFolder();
	BmString logName = BmString("IMAP_") << newName;
	BmLogHandler::Log(logName, BmString("Account renamed from ") << oldName << " to " << newName);
	const char* suffixes[] = {".state", ".ops"};
	for (int i = 0; i < 2; ++i) {
		BEntry stateFile((mStateDir + "/" + oldRoot + suffixes[i]).String());
		if (stateFile.Exists())
			stateFile.Rename((newRoot + suffixes[i]).String(), true);
	}
	BmString mailbox = ThePrefs->GetString("MailboxPath");
	BEntry rootDir((mailbox + "/" + oldRoot).String());
	if (oldRoot != newRoot && rootDir.Exists() && !BEntry((mailbox + "/" + newRoot).String()).Exists())
		rootDir.Rename(newRoot.String());
	BDirectory dir((mailbox + "/" + newRoot).String());
	if (dir.InitCheck() == B_OK) {
		BNode rootNode((mailbox + "/" + newRoot).String());
		rootNode.RemoveAttr(BM_FOLDER_ATTR_IMAP_ACCOUNT);
		rootNode.WriteAttr(BM_FOLDER_ATTR_IMAP_ACCOUNT, B_STRING_TYPE, 0, newName.String(),
			newName.Length() + 1);
		RetagTree(dir, oldName, newName);
	}
}

// A re-added account of the same name must not replay old ops or trust old
// sync state against a local mirror the user may have deleted meanwhile.
void
BmImapSessionManager::ForgetRemovedAccount(Context* ctx)
{
	BmString root = ctx->accountRef->MailboxRootFolder();
	const char* suffixes[] = {".state", ".ops"};
	for (int i = 0; i < 2; ++i) {
		BEntry file((mStateDir + "/" + root + suffixes[i]).String());
		if (file.Exists())
			file.Remove();
	}
	BmLogHandler::Log(ctx->logName, BmString("Account removed, sync state and pending operations dropped"));
}

void
BmImapSessionManager::StartAll()
{
	AccountsChanged();
}

/*
 * Session threads are joined without holding mLock: a thread may be blocked
 * on the network (aborted within 250 ms) or in a password prompt, and the
 * GUI must keep using the bridge meanwhile. Stopping contexts stay in
 * mContexts until joined, so ops queued for them are persisted to their op
 * files and picked up by a restarted session.
 */
void
BmImapSessionManager::StopAll()
{
	std::lock_guard<std::mutex> lifecycle(mLifecycleLock);
	std::vector<Context*> stopping;
	{
		std::lock_guard<std::mutex> lock(mLock);
		for (std::map<std::string, std::unique_ptr<Context> >::iterator it = mContexts.begin();
			 it != mContexts.end(); ++it) {
			it->second->session->Stop();
			stopping.push_back(it->second.get());
		}
	}
	JoinStopped(stopping);
	std::lock_guard<std::mutex> lock(mLock);
	mContexts.clear();
}

void
BmImapSessionManager::JoinStopped(const std::vector<Context*>& stopping)
{
	for (size_t i = 0; i < stopping.size(); ++i)
		Stop(stopping[i]);
	std::lock_guard<std::mutex> lock(mLock);
	DeliverFollowUpsLocked();
}

void
BmImapSessionManager::AccountsChanged()
{
	std::map<std::string, BmRef<BmImapAccount> > wanted;
	{
		BmAutolockCheckGlobal lock(TheRecvAccountList->ModelLocker());
		if (!lock.IsLocked())
			return;
		for (BmModelItemMap::const_iterator it = TheRecvAccountList->begin();
			 it != TheRecvAccountList->end(); ++it) {
			BmImapAccount* acc = dynamic_cast<BmImapAccount*>(it->second.Get());
			if (acc)
				wanted[acc->Name().String()] = acc;
		}
	}
	std::lock_guard<std::mutex> lifecycle(mLifecycleLock);
	// sessions of renamed, removed or reconfigured accounts
	std::vector<Context*> stopping;
	{
		std::lock_guard<std::mutex> lock(mLock);
		for (std::map<std::string, std::unique_ptr<Context> >::iterator it = mContexts.begin();
			 it != mContexts.end(); ++it) {
			Context* ctx = it->second.get();
			std::map<std::string, BmRef<BmImapAccount> >::const_iterator w = wanted.find(it->first);
			bool renamed = ctx->accountRef->Name() != ctx->account;
			if (renamed || w == wanted.end()
				|| ConfigSignature(w->second.Get()) != ctx->signature) {
				ctx->session->Stop();
				stopping.push_back(ctx);
			}
		}
	}
	JoinStopped(stopping);

	std::lock_guard<std::mutex> lock(mLock);
	for (size_t i = 0; i < stopping.size(); ++i) {
		Context* ctx = stopping[i];
		BmString name = ctx->account;
		if (ctx->accountRef->Name() != name)
			MigrateRenamedAccount(name, ctx->accountRef.Get());
		else if (!wanted.count(name.String()))
			ForgetRemovedAccount(ctx);
		mContexts.erase(name.String());
	}
	for (std::map<std::string, BmRef<BmImapAccount> >::const_iterator w = wanted.begin();
		 w != wanted.end(); ++w) {
		if (!mContexts.count(w->first) && w->second->Server().Length())
			Start(w->second.Get());
	}
	DeliverFollowUpsLocked();
}

void
BmImapSessionManager::Enqueue(const BmString& account, const imap::Op& op)
{
	std::lock_guard<std::mutex> lock(mLock);
	Context* ctx = Find(account);
	if (!ctx)
		return;
	ctx->ops->Enqueue(op);
	ctx->session->Wake();
}

void
BmImapSessionManager::QueueFlags(const BmString& account, const BmString& mailbox,
	uint32 uidValidity, uint32 uid, uint32 flags)
{
	imap::Op op;
	op.type = imap::Op::FLAGS;
	op.mailbox = mailbox.String();
	op.uidValidity = uidValidity;
	op.uids.push_back(uid);
	op.flags = flags;
	Enqueue(account, op);
}

void
BmImapSessionManager::QueueMove(const BmString& account, const BmString& fromMailbox,
	uint32 uidValidity, uint32 uid, const BmString& toMailbox, const BmString& messageId)
{
	imap::Op op;
	op.type = imap::Op::MOVE;
	op.mailbox = fromMailbox.String();
	op.uidValidity = uidValidity;
	op.target = toMailbox.String();
	op.uids.push_back(uid);
	op.messageId = messageId.String();
	Enqueue(account, op);
}

void
BmImapSessionManager::QueueExpunge(const BmString& account, const BmString& mailbox,
	uint32 uidValidity, uint32 uid, bool keepLocal)
{
	imap::Op op;
	op.type = imap::Op::EXPUNGE;
	op.uidValidity = uidValidity;
	op.flags = keepLocal ? imap::Op::EXPUNGE_KEEP_LOCAL : 0;
	op.mailbox = mailbox.String();
	op.uids.push_back(uid);
	Enqueue(account, op);
}

void
BmImapSessionManager::QueueAppend(const BmString& account, const BmString& mailbox,
	const node_ref& localMail, uint32 flags, const BmString& messageId, const ExpungeAfter& then)
{
	imap::Op op;
	op.type = imap::Op::APPEND;
	op.target = mailbox.String();
	op.localId = BmImapLocalStore::LocalIdFor(localMail);
	op.flags = flags;
	op.messageId = messageId.String();
	if (then.account.Length()) {
		op.thenAccount = then.account.String();
		op.thenMailbox = then.mailbox.String();
		op.thenUidValidity = then.uidValidity;
		op.thenUid = then.uid;
		op.thenFlags = then.keepLocal ? imap::Op::EXPUNGE_KEEP_LOCAL : 0;
	}
	Enqueue(account, op);
}

/*
 * Session thread. mLock may be held by a thread joining this one (StopAll,
 * AccountsChanged), so it is only tried: whoever holds it delivers the
 * follow-up after the join instead.
 */
void
BmImapSessionManager::AppendDone(Context* ctx, const imap::Op& op)
{
	if (op.thenAccount.empty())
		return;
	imap::Op expunge;
	expunge.type = imap::Op::EXPUNGE;
	expunge.mailbox = op.thenMailbox;
	expunge.uidValidity = op.thenUidValidity;
	expunge.uids.push_back(op.thenUid);
	expunge.flags = op.thenFlags;
	{
		std::lock_guard<std::mutex> lock(mFollowUpLock);
		mFollowUps.push_back(std::make_pair(op.thenAccount, expunge));
	}
	while (!ctx->session->IsStopping()) {
		std::unique_lock<std::mutex> lock(mLock, std::try_to_lock);
		if (lock.owns_lock()) {
			DeliverFollowUpsLocked();
			return;
		}
		snooze(20 * 1000);
	}
}

void
BmImapSessionManager::DeliverFollowUpsLocked()
{
	std::vector<std::pair<std::string, imap::Op> > pending;
	{
		std::lock_guard<std::mutex> lock(mFollowUpLock);
		pending.swap(mFollowUps);
	}
	for (size_t i = 0; i < pending.size(); ++i) {
		Context* ctx = Find(pending[i].first.c_str());
		if (!ctx) {
			BM_LOGERR(BmString("IMAP account ") << pending[i].first.c_str()
						  << " is gone, server copy kept: " << pending[i].second.Describe().c_str());
			continue;
		}
		ctx->ops->Enqueue(pending[i].second);
		ctx->session->Wake();
	}
}

void
BmImapSessionManager::QueueMailboxOp(
	const BmString& account, MailboxOp mop, const BmString& mailbox, const BmString& target)
{
	imap::Op op;
	switch (mop) {
		case MAILBOX_CREATE:
			op.type = imap::Op::CREATE;
			break;
		case MAILBOX_DELETE:
			op.type = imap::Op::DELETE_MAILBOX;
			break;
		case MAILBOX_RENAME:
			op.type = imap::Op::RENAME;
			break;
		case MAILBOX_SUBSCRIBE:
			op.type = imap::Op::SUBSCRIBE;
			break;
		case MAILBOX_UNSUBSCRIBE:
			op.type = imap::Op::UNSUBSCRIBE;
			break;
	}
	op.mailbox = mailbox.String();
	op.target = target.String();
	Enqueue(account, op);
}

void
BmImapSessionManager::SyncNow(const BmString& account)
{
	std::lock_guard<std::mutex> lock(mLock);
	for (std::map<std::string, std::unique_ptr<Context> >::iterator it = mContexts.begin();
		 it != mContexts.end(); ++it) {
		if (!account.Length() || account == it->first.c_str())
			it->second->session->RequestFullSync();
	}
}

std::vector<BmImapBridge::MailboxEntry>
BmImapSessionManager::Mailboxes(const BmString& account)
{
	std::vector<MailboxEntry> out;
	std::lock_guard<std::mutex> lock(mLock);
	Context* ctx = Find(account);
	if (!ctx)
		return out;
	std::vector<imap::MailboxInfo> boxes = ctx->state->Mailboxes();
	for (size_t i = 0; i < boxes.size(); ++i) {
		MailboxEntry e;
		e.wireName = boxes[i].name.c_str();
		e.name = boxes[i].utf8Name.c_str();
		e.delimiter = boxes[i].delimiter;
		e.subscribed = boxes[i].subscribed || boxes[i].name == "INBOX";
		e.selectable = boxes[i].IsSelectable();
		e.specialUse = boxes[i].specialUse.c_str();
		out.push_back(e);
	}
	return out;
}

static BmString
LastComponent(const BmImapBridge::MailboxEntry& box)
{
	if (!box.delimiter)
		return box.name;
	int32 pos = box.name.FindLast(box.delimiter);
	return pos < 0 ? box.name : BmString(box.name.String() + pos + 1);
}

BmString
BmImapSessionManager::AutoSpecialMailbox(const BmString& account, const char* specialUse)
{
	std::vector<MailboxEntry> boxes = Mailboxes(account);
	for (size_t i = 0; i < boxes.size(); ++i) {
		if (boxes[i].selectable && boxes[i].specialUse.ICompare(specialUse) == 0)
			return boxes[i].wireName;
	}
	// servers without SPECIAL-USE: fall back to common names, top level first
	const char* fallbacks[][4] = {{"\\Trash", "Trash", "Deleted Items", "Deleted Messages"},
		{"\\Sent", "Sent", "Sent Items", "Sent Messages"}, {"\\Drafts", "Drafts", "Draft", "Drafts"},
		{"\\Junk", "Junk", "Spam", "Junk E-mail"}, {"\\Archive", "Archive", "Archives", "Archive"}};
	for (size_t f = 0; f < sizeof(fallbacks) / sizeof(fallbacks[0]); ++f) {
		if (BmString(fallbacks[f][0]).ICompare(specialUse) != 0)
			continue;
		for (int pass = 0; pass < 2; ++pass) {
			for (int n = 1; n < 4; ++n) {
				for (size_t i = 0; i < boxes.size(); ++i) {
					if (!boxes[i].selectable)
						continue;
					const BmString& name = pass == 0 ? boxes[i].name : LastComponent(boxes[i]);
					if (name.ICompare(fallbacks[f][n]) == 0)
						return boxes[i].wireName;
				}
			}
		}
	}
	return BmString();
}

BmString
BmImapSessionManager::SpecialMailbox(const BmString& account, const char* specialUse)
{
	BmString chosen;
	if (TheRecvAccountList) {
		BmRef<BmListModelItem> item = TheRecvAccountList->FindItemByKey(account);
		BmImapAccount* acc = dynamic_cast<BmImapAccount*>(item.Get());
		if (acc)
			chosen = acc->ServerFolder(specialUse);
	}
	if (chosen.Length()) {
		std::vector<MailboxEntry> boxes = Mailboxes(account);
		for (size_t i = 0; i < boxes.size(); ++i) {
			if (boxes[i].wireName == chosen && boxes[i].selectable)
				return chosen;
		}
	}
	return AutoSpecialMailbox(account, specialUse);
}

BmString
BmImapSessionManager::StatusText(const BmString& account)
{
	std::lock_guard<std::mutex> lock(mLock);
	Context* ctx = Find(account);
	if (!ctx)
		return BmString();
	std::lock_guard<std::mutex> statusLock(ctx->statusLock);
	return ctx->statusText;
}

BmString
BmImapSessionManager::LocalFolderFor(const BmString& account, const BmString& mailbox)
{
	std::lock_guard<std::mutex> lock(mLock);
	Context* ctx = Find(account);
	if (!ctx)
		return BmString();
	std::vector<imap::MailboxInfo> boxes = ctx->state->Mailboxes();
	for (size_t i = 0; i < boxes.size(); ++i) {
		if (boxes[i].name == mailbox.String())
			return BmImapLocalStore::SubPathFor(ctx->accountRef->MailboxRootFolder(), boxes[i]);
	}
	return BmString();
}
