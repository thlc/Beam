/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#include "BmImapActions.h"

#include <Directory.h>
#include <File.h>

#include <ctype.h>
#include <strings.h>

#include <algorithm>
#include <vector>

#include "BmImapBridge.h"
#include "BmMailFolder.h"
#include "BmRecvAccount.h"
#include "ImapUtil.h"
#include "BmLogHandler.h"
#include "BmMail.h"
#include "BmStorageUtil.h"

// IMAP attributes outlive a removed account: its mirror is plain local mail then
static bool
AccountExists(const BmString& account)
{
	return account.Length() && TheRecvAccountList
		&& TheRecvAccountList->FindItemByKey(account) != NULL;
}

bool
BmReadImapMailInfo(const entry_ref& ref, BmImapMailInfo& info)
{
	BNode node(&ref);
	if (node.InitCheck() != B_OK)
		return false;
	info = BmImapMailInfo();
	node.GetNodeRef(&info.nodeRef);
	BmReadStringAttr(&node, BM_MAIL_ATTR_ACCOUNT, info.account);
	BmReadStringAttr(&node, BM_MAIL_ATTR_IMAP_FOLDER, info.mailbox);
	BmString uidString, status;
	if (BmReadStringAttr(&node, BM_MAIL_ATTR_IMAP_UID, uidString))
		BmParseImapUid(uidString, info.uidValidity, info.uid);
	BmReadStringAttr(&node, BM_MAIL_ATTR_STATUS, status);
	bool flagged = false;
	node.ReadAttr(BM_MAIL_ATTR_FLAGGED, B_BOOL_TYPE, 0, &flagged, sizeof(flagged));
	info.flags = BmImapFlagsForStatus(status, flagged);
	if (!AccountExists(info.account)) {
		info.mailbox.Truncate(0);
		info.uidValidity = info.uid = 0;
	}
	return true;
}

BmImapFolderInfo
BmReadImapFolderInfo(const BDirectory& dir)
{
	BmImapFolderInfo info;
	BmReadStringAttr(&dir, BM_FOLDER_ATTR_IMAP_ACCOUNT, info.account);
	BmReadStringAttr(&dir, BM_FOLDER_ATTR_IMAP_MAILBOX, info.mailbox);
	if (!AccountExists(info.account))
		return BmImapFolderInfo();
	return info;
}

BmString
BmReadMessageId(const entry_ref& ref)
{
	BFile file(&ref, B_READ_ONLY);
	char buf[16384];
	ssize_t len = file.InitCheck() == B_OK ? file.ReadAt(0, buf, sizeof(buf) - 1) : 0;
	if (len <= 0)
		return BmString();
	buf[len] = '\0';
	const char* p = buf;
	while (*p) {
		if (*p == '\r' || *p == '\n')
			break;	// end of header
		if (strncasecmp(p, "Message-ID:", 11) == 0) {
			BmString id;
			const char* v = p + 11;
			// the value may be folded onto continuation lines
			for (;;) {
				while (*v && *v != '\r' && *v != '\n')
					id += *v++;
				if (*v == '\r')
					v++;
				if (*v == '\n')
					v++;
				if (*v != ' ' && *v != '\t')
					break;
			}
			id.Trim();
			return id;
		}
		while (*p && *p != '\n')
			p++;
		if (*p)
			p++;
	}
	return BmString();
}

static void
StripImapIdentity(const entry_ref& ref)
{
	BNode node(&ref);
	node.RemoveAttr(BM_MAIL_ATTR_IMAP_FOLDER);
	node.RemoveAttr(BM_MAIL_ATTR_IMAP_UID);
}

void
BmImapMailMoved(
	const BmImapMailInfo& source, const entry_ref& movedRef, const BmImapFolderInfo& dest)
{
	if (!TheImapBridge)
		return;
	bool fromServer = source.IsOnServer();
	if (fromServer && dest.IsMailbox() && dest.account == source.account) {
		// queued even into its own mailbox: an earlier move of this mail may
		// still be pending, the op then follows it (OpQueue::Redirect)
		TheImapBridge->QueueMove(source.account, source.mailbox, source.uidValidity, source.uid,
			dest.mailbox, BmReadMessageId(movedRef));
		return;
	}
	if (dest.IsMailbox()) {
		// into another account or from a local folder: upload a copy, the
		// source server copy goes only once the upload succeeded
		BmImapBridge::ExpungeAfter then;
		if (fromServer)
			then = BmImapBridge::ExpungeAfter(
				source.account, source.mailbox, source.uidValidity, source.uid, true);
		TheImapBridge->QueueAppend(dest.account, dest.mailbox, source.nodeRef, source.flags,
			BmReadMessageId(movedRef), then);
	} else if (fromServer) {
		// left its account for a local folder: the local file is the copy
		TheImapBridge->QueueExpunge(
			source.account, source.mailbox, source.uidValidity, source.uid, true);
		StripImapIdentity(movedRef);
	}
}

BmString
BmImapTrashFolderFor(const BmImapMailInfo& info)
{
	if (!TheImapBridge || !info.IsOnServer())
		return BmString();
	BmString trash = TheImapBridge->SpecialMailbox(info.account, "\\Trash");
	if (!trash.Length() || trash == info.mailbox)
		return BmString();
	return TheImapBridge->LocalFolderFor(info.account, trash);
}

void
BmImapMailDeleted(const BmImapMailInfo& info)
{
	if (TheImapBridge && info.IsOnServer())
		TheImapBridge->QueueExpunge(info.account, info.mailbox, info.uidValidity, info.uid);
}

// ---------------------------------------------------------------- folders

BmImapFolderInfo
BmReadImapFolderInfo(const BmMailFolder* folder)
{
	BDirectory dir(folder->EntryRefPtr());
	return BmReadImapFolderInfo(dir);
}

static char
DelimiterFor(const BmString& account, const BmString& mailbox)
{
	char fallback = '/';
	std::vector<BmImapBridge::MailboxEntry> boxes = TheImapBridge->Mailboxes(account);
	for (size_t i = 0; i < boxes.size(); ++i) {
		if (boxes[i].wireName == mailbox && boxes[i].delimiter)
			return boxes[i].delimiter;
		if (boxes[i].delimiter)
			fallback = boxes[i].delimiter;
	}
	return fallback;
}

static BmString
ChildWireName(const BmImapFolderInfo& parent, const BmString& name)
{
	BmString wire;
	if (parent.mailbox.Length())
		wire << parent.mailbox << DelimiterFor(parent.account, parent.mailbox);
	wire << imap::EncodeMailboxName(name.String()).c_str();
	return wire;
}

static bool
CheckName(const BmImapFolderInfo& info, const BmString& name, BmString& complaint)
{
	char delimiter = DelimiterFor(info.account, info.mailbox);
	if (name.FindFirst(delimiter) >= 0 || name.FindFirst('/') >= 0) {
		complaint = BmString("Folder names of this account must not contain '") << delimiter
																				 << "'.";
		return false;
	}
	return true;
}

bool
BmImapCheckNewFolder(const BmImapFolderInfo& parent, const BmString& name, BmString& complaint)
{
	if (!TheImapBridge || !parent.account.Length())
		return true;
	return CheckName(parent, name, complaint);
}

void
BmImapFolderCreated(const BmImapFolderInfo& parent, const BmString& name)
{
	if (!TheImapBridge || !parent.account.Length())
		return;
	TheImapBridge->QueueMailboxOp(
		parent.account, BmImapBridge::MAILBOX_CREATE, ChildWireName(parent, name));
}

bool
BmImapCheckRenameFolder(
	const BmImapFolderInfo& folder, const BmString& newName, BmString& complaint)
{
	if (!TheImapBridge || !folder.account.Length())
		return true;
	if (BmImapIsAccountRoot(folder)) {
		complaint = "This folder holds an IMAP account, rename the account in the preferences.";
		return false;
	}
	if (folder.mailbox.ICompare("INBOX") == 0) {
		complaint = "The INBOX can not be renamed.";
		return false;
	}
	return CheckName(folder, newName, complaint);
}

void
BmImapFolderRenamed(const BmImapFolderInfo& folder, const BmString& newName)
{
	if (!TheImapBridge || !folder.IsMailbox())
		return;
	char delimiter = DelimiterFor(folder.account, folder.mailbox);
	BmImapFolderInfo parent;
	parent.account = folder.account;
	int32 pos = folder.mailbox.FindLast(delimiter);
	if (pos > 0)
		folder.mailbox.CopyInto(parent.mailbox, 0, pos);
	TheImapBridge->QueueMailboxOp(folder.account, BmImapBridge::MAILBOX_RENAME, folder.mailbox,
		ChildWireName(parent, newName));
}

bool
BmImapCheckDeleteFolder(const BmImapFolderInfo& folder, BmString& complaint)
{
	if (!TheImapBridge || !folder.account.Length())
		return true;
	if (BmImapIsAccountRoot(folder)) {
		complaint = "This folder holds an IMAP account, remove the account in the preferences.";
		return false;
	}
	if (folder.mailbox.ICompare("INBOX") == 0) {
		complaint = "The INBOX can not be deleted.";
		return false;
	}
	return true;
}

static std::vector<BmString>
SubMailboxes(const BmImapFolderInfo& folder)
{
	char delimiter = DelimiterFor(folder.account, folder.mailbox);
	BmString prefix = folder.mailbox + BmString(&delimiter, 1);
	std::vector<BmString> children;
	std::vector<BmImapBridge::MailboxEntry> boxes = TheImapBridge->Mailboxes(folder.account);
	for (size_t i = 0; i < boxes.size(); ++i) {
		if (boxes[i].wireName.Compare(prefix, prefix.Length()) == 0)
			children.push_back(boxes[i].wireName);
	}
	return children;
}

int32
BmImapCountSubMailboxes(const BmImapFolderInfo& folder)
{
	if (!TheImapBridge || !folder.IsMailbox())
		return 0;
	return (int32)SubMailboxes(folder).size();
}

void
BmImapFolderDeleted(const BmImapFolderInfo& folder)
{
	if (!TheImapBridge || !folder.IsMailbox())
		return;
	// sub-mailboxes first, deepest first: servers keep them otherwise
	std::vector<BmString> children = SubMailboxes(folder);
	std::sort(children.begin(), children.end(),
		[](const BmString& a, const BmString& b) { return a.Length() > b.Length(); });
	for (size_t i = 0; i < children.size(); ++i)
		TheImapBridge->QueueMailboxOp(folder.account, BmImapBridge::MAILBOX_DELETE, children[i]);
	TheImapBridge->QueueMailboxOp(folder.account, BmImapBridge::MAILBOX_DELETE, folder.mailbox);
}
