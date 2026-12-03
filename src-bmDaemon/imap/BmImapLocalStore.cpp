/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#include "BmImapLocalStore.h"

#include <Directory.h>
#include <File.h>
#include <FindDirectory.h>
#include <OS.h>
#include <Path.h>
#include <fs_attr.h>

#include <stdio.h>
#include <stdlib.h>

#include "BmImapAccount.h"
#include "BmImapBridge.h"
#include "BmLogHandler.h"
#include "BmMail.h"
#include "BmMailFolder.h"
#include "BmMailFolderList.h"
#include "BmMailHeader.h"
#include "BmMailRef.h"
#include "BmPrefs.h"
#include "BmStorageUtil.h"
#include "ImapUtil.h"

#undef BM_LOGNAME
#define BM_LOGNAME mLogName

static BmString
SanitizeComponent(const std::string& in)
{
	BmString c(in.c_str());
	c.ReplaceAll('/', '_');
	if (!c.Length() || c == "." || c == "..")
		c = "_";
	return c;
}

static void
WriteStringAttr(BNode& node, const char* name, const BmString& value)
{
	node.RemoveAttr(name);
	node.WriteAttr(name, B_STRING_TYPE, 0, value.String(), value.Length() + 1);
}

BmImapLocalStore::BmImapLocalStore(
	const BmString& accountName, const BmString& rootFolder, const BmString& logName)
	: mAccount(accountName),
	  mRoot(rootFolder),
	  mLogName(logName),
	  mNewMailCount(0)
{
}

int32
BmImapLocalStore::TakeNewMail(BmString& from, BmString& subject)
{
	std::lock_guard<std::mutex> lock(mNewMailLock);
	int32 count = mNewMailCount;
	from = mNewMailFrom;
	subject = mNewMailSubject;
	mNewMailCount = 0;
	mNewMailFrom.Truncate(0);
	mNewMailSubject.Truncate(0);
	return count;
}

std::string
BmImapLocalStore::LocalIdFor(const node_ref& nref)
{
	char buf[48];
	snprintf(buf, sizeof(buf), "%ld:%lld", (long)nref.device, (long long)nref.node);
	return buf;
}

BmString
BmImapLocalStore::FullPath(const BmString& subPath) const
{
	return ThePrefs->GetString("MailboxPath") + "/" + subPath;
}

BmString
BmImapLocalStore::SubPathFor(const BmString& root, const imap::MailboxInfo& info)
{
	BmString path = root;
	if (info.name == "INBOX")
		return path + "/INBOX";
	std::string name = info.utf8Name.empty() ? imap::DecodeMailboxName(info.name) : info.utf8Name;
	if (!info.delimiter) {
		path << "/" << SanitizeComponent(name);
		return path;
	}
	size_t start = 0;
	for (;;) {
		size_t pos = name.find(info.delimiter, start);
		path << "/" << SanitizeComponent(name.substr(start, pos == std::string::npos ? pos : pos - start));
		if (pos == std::string::npos)
			break;
		start = pos + 1;
	}
	return path;
}

/*
 * Makes sure a mail folder exists at the given sub-path, one level at a time:
 * a folder's node monitor only watches once Beam has registered it, so a
 * child created together with its parent would never be noticed.
 */
bool
BmImapLocalStore::EnsureFolder(const BmString& subPath)
{
	BmString partial;
	int32 start = 0;
	while (start <= subPath.Length()) {
		int32 slash = subPath.FindFirst('/', start);
		int32 end = slash >= 0 ? slash : subPath.Length();
		BmString component;
		subPath.CopyInto(component, start, end - start);
		if (partial.Length())
			partial << "/";
		partial << component;
		if (!TheMailFolderList->FindMailFolderBySubPath(partial)) {
			create_directory(FullPath(partial).String(), 0755);
			bool found = false;
			for (int i = 0; i < 100 && !found; ++i) {
				if (TheMailFolderList->FindMailFolderBySubPath(partial))
					found = true;
				else
					snooze(50 * 1000);
			}
			if (!found) {
				BM_LOGERR(BmString("Could not create local folder ") << partial);
				return false;
			}
		}
		if (slash < 0)
			break;
		start = slash + 1;
	}
	return true;
}

void
BmImapLocalStore::Scan(BDirectory& dir, const BmString& subPath, imap::LocalIndex* index)
{
	BEntry entry;
	dir.Rewind();
	while (dir.GetNextEntry(&entry) == B_OK) {
		entry_ref ref;
		if (entry.GetRef(&ref) != B_OK)
			continue;
		if (entry.IsDirectory()) {
			BDirectory sub(&entry);
			BmString wire;
			BmString childPath = subPath + "/" + ref.name;
			if (BmReadStringAttr(&sub, BM_FOLDER_ATTR_IMAP_MAILBOX, wire) && wire.Length())
				mMailboxPaths[wire.String()] = childPath;
			Scan(sub, childPath, index);
			continue;
		}
		BNode node(&entry);
		node_ref nref;
		if (node.GetNodeRef(&nref) != B_OK)
			continue;
		// every file is registered: mails moved in from elsewhere are
		// looked up by id before they get tagged with this account
		std::string id = LocalIdFor(nref);
		mRefs[id] = ref;
		BmString account, folder, uidString, status;
		if (!BmReadStringAttr(&node, BM_MAIL_ATTR_ACCOUNT, account) || account != mAccount)
			continue;
		uint32 validity, uid;
		if (!index || !BmReadStringAttr(&node, BM_MAIL_ATTR_IMAP_FOLDER, folder) || !folder.Length()
			|| !BmReadStringAttr(&node, BM_MAIL_ATTR_IMAP_UID, uidString)
			|| !BmParseImapUid(uidString, validity, uid))
			continue;
		BmReadStringAttr(&node, BM_MAIL_ATTR_STATUS, status);
		bool flagged = false;
		node.ReadAttr(BM_MAIL_ATTR_FLAGGED, B_BOOL_TYPE, 0, &flagged, sizeof(flagged));
		imap::LocalMessage msg;
		msg.uidValidity = validity;
		msg.flags = BmImapFlagsForStatus(status, flagged);
		msg.localId = id;
		(*index)[folder.String()][uid] = msg;
	}
}

void
BmImapLocalStore::Load(imap::LocalIndex& index)
{
	mRefs.clear();
	mMailboxPaths.clear();
	BDirectory root(FullPath(mRoot).String());
	if (root.InitCheck() != B_OK)
		return;
	Scan(root, mRoot, &index);
	int32 count = 0;
	for (imap::LocalIndex::const_iterator it = index.begin(); it != index.end(); ++it)
		count += (int32)it->second.size();
	BM_LOG(BM_LogRecv, BmString("Local mirror of ") << mAccount << " holds " << count
													<< " messages in " << (int32)index.size()
													<< " mailboxes");
}

bool
BmImapLocalStore::FindRef(const std::string& localId, entry_ref& ref)
{
	std::map<std::string, entry_ref>::const_iterator it = mRefs.find(localId);
	if (it != mRefs.end() && BEntry(&it->second).Exists()) {
		ref = it->second;
		return true;
	}
	// the mail has been moved or renamed since we last looked: rescan
	mRefs.clear();
	BDirectory root(FullPath(mRoot).String());
	if (root.InitCheck() == B_OK)
		Scan(root, mRoot, NULL);
	it = mRefs.find(localId);
	if (it == mRefs.end())
		return false;
	ref = it->second;
	return true;
}

bool
BmImapLocalStore::MailboxPath(const std::string& wireName, BmString& subPath)
{
	std::map<std::string, BmString>::const_iterator it = mMailboxPaths.find(wireName);
	if (it == mMailboxPaths.end())
		return false;
	subPath = it->second;
	return true;
}

unsigned
BmImapLocalStore::Canonical(unsigned flags) const
{
	return BmImapFlagsForStatus(BmStatusForImapFlags(flags), (flags & imap::FLAG_FLAGGED) != 0);
}

void
BmImapLocalStore::EnsureMailbox(const imap::MailboxInfo& info)
{
	BmString subPath = SubPathFor(info);
	if (!EnsureFolder(subPath))
		return;
	BNode rootNode(FullPath(mRoot).String());
	WriteStringAttr(rootNode, BM_FOLDER_ATTR_IMAP_ACCOUNT, mAccount);
	BNode node(FullPath(subPath).String());
	BmString wire;
	if (!BmReadStringAttr(&node, BM_FOLDER_ATTR_IMAP_MAILBOX, wire) || wire != info.name.c_str()) {
		WriteStringAttr(node, BM_FOLDER_ATTR_IMAP_ACCOUNT, mAccount);
		WriteStringAttr(node, BM_FOLDER_ATTR_IMAP_MAILBOX, info.name.c_str());
	}
	mMailboxPaths[info.name] = subPath;
}

void
BmImapLocalStore::RemoveMailbox(const std::string& wireName)
{
	BmString subPath;
	if (!MailboxPath(wireName, subPath))
		return;
	mMailboxPaths.erase(wireName);
	BDirectory dir(FullPath(subPath).String());
	if (dir.InitCheck() != B_OK)
		return;
	// remove this mailbox's messages, keep anything else (sub-mailboxes,
	// local files the user put there)
	BEntry entry;
	int32 remaining = 0;
	dir.Rewind();
	while (dir.GetNextEntry(&entry) == B_OK) {
		if (entry.IsDirectory()) {
			remaining++;
			continue;
		}
		BNode node(&entry);
		BmString account, folder;
		if (BmReadStringAttr(&node, BM_MAIL_ATTR_ACCOUNT, account) && account == mAccount
			&& BmReadStringAttr(&node, BM_MAIL_ATTR_IMAP_FOLDER, folder)
			&& folder == wireName.c_str())
			entry.Remove();
		else
			remaining++;
	}
	if (remaining) {
		dir.RemoveAttr(BM_FOLDER_ATTR_IMAP_MAILBOX);
		dir.RemoveAttr(BM_FOLDER_ATTR_IMAP_ACCOUNT);
	} else {
		BEntry dirEntry(FullPath(subPath).String());
		dirEntry.Remove();
	}
	BM_LOG(BM_LogRecv, BmString("Removed local mirror of mailbox ")
						   << imap::DecodeMailboxName(wireName).c_str());
}

void
BmImapLocalStore::RenameMailbox(const std::string& oldWire, const imap::MailboxInfo& renamed)
{
	BmString oldPath;
	BmString newPath = SubPathFor(renamed);
	if (MailboxPath(oldWire, oldPath) && oldPath != newPath) {
		BEntry dirEntry(FullPath(oldPath).String());
		BEntry target(FullPath(newPath).String());
		if (dirEntry.Exists() && !target.Exists()) {
			int32 slash = newPath.FindLast('/');
			BmString parent;
			newPath.CopyInto(parent, 0, slash);
			if (EnsureFolder(parent)) {
				BDirectory parentDir(FullPath(parent).String());
				dirEntry.MoveTo(&parentDir, newPath.String() + slash + 1);
			}
		}
	}
	// retag the mailbox, its sub-mailboxes and all their messages
	std::map<std::string, BmString> updated;
	for (std::map<std::string, BmString>::const_iterator it = mMailboxPaths.begin();
		 it != mMailboxPaths.end(); ++it) {
		const std::string& wire = it->first;
		if (wire == oldWire
			|| (wire.size() > oldWire.size() && wire.compare(0, oldWire.size(), oldWire) == 0
				&& renamed.delimiter && wire[oldWire.size()] == renamed.delimiter)) {
			std::string newWire = renamed.name + wire.substr(oldWire.size());
			BmString path = it->second;
			if (oldPath.Length() && path.Compare(oldPath, oldPath.Length()) == 0)
				path = newPath + BmString(path.String() + oldPath.Length());
			updated[newWire] = path;
			BNode dirNode(FullPath(path).String());
			WriteStringAttr(dirNode, BM_FOLDER_ATTR_IMAP_MAILBOX, newWire.c_str());
			BDirectory dir(FullPath(path).String());
			BEntry entry;
			while (dir.GetNextEntry(&entry) == B_OK) {
				BNode node(&entry);
				BmString folder;
				if (!entry.IsDirectory() && BmReadStringAttr(&node, BM_MAIL_ATTR_IMAP_FOLDER, folder)
					&& folder == wire.c_str())
					WriteStringAttr(node, BM_MAIL_ATTR_IMAP_FOLDER, newWire.c_str());
			}
		} else
			updated[wire] = it->second;
	}
	mMailboxPaths = updated;
	mMailboxPaths[renamed.name] = newPath;
}

std::string
BmImapLocalStore::AddMessage(const std::string& wireName, uint32_t uidValidity, uint32_t uid,
	unsigned flags, const std::string& rfc822, const std::string& /*internalDate*/)
{
	BmString subPath;
	if (!MailboxPath(wireName, subPath))
		throw imap::Error("no local folder for mailbox " + imap::DecodeMailboxName(wireName));
	BmString text(rfc822.data(), (int32)rfc822.size());
	BmRef<BmMail> mail = new BmMail(text, mAccount);
	if (mail->InitCheck() != B_OK) {
		BM_LOGERR(BmString("Could not parse message ") << uid << " in "
													   << imap::DecodeMailboxName(wireName).c_str());
		return "";
	}
	mail->ImapUID(BmImapUidString(uidValidity, uid));
	mail->ImapFolder(wireName.c_str());
	mail->MarkAs(BmStatusForImapFlags(flags));
	mail->SetFlagged((flags & imap::FLAG_FLAGGED) != 0);
	mail->SetDestFolderName(subPath);
	if (!mail->Store() || !mail->MailRef())
		throw imap::Error("could not store message in " + std::string(subPath.String()));
	std::string id = LocalIdFor(mail->MailRef()->NodeRef());
	mRefs[id] = mail->MailRef()->EntryRef();
	if (wireName == "INBOX" && !(flags & imap::FLAG_SEEN)) {
		std::lock_guard<std::mutex> lock(mNewMailLock);
		mNewMailCount++;
		BmAddress from = mail->Header()->GetAddressList(BM_FIELD_FROM).FirstAddress();
		mNewMailFrom = from.HasPhrase() ? from.Phrase() : from.AddrSpec();
		mNewMailSubject = mail->GetFieldVal(BM_FIELD_SUBJECT);
	}
	return id;
}

void
BmImapLocalStore::SetFlags(const imap::LocalMessage& msg, unsigned flags)
{
	entry_ref ref;
	if (!FindRef(msg.localId, ref))
		return;
	BmRef<BmMailRef> mailRef = BmMailRef::CreateInstance(ref);
	if (!mailRef || mailRef->InitCheck() != B_OK)
		return;
	const char* status = BmStatusForImapFlags(flags);
	unsigned current = BmImapFlagsForStatus(mailRef->Status(), false);
	unsigned wanted = BmImapFlagsForStatus(status, false);
	if (current != wanted)
		mailRef->MarkAs(status, false);
	mailRef->SetFlagged((flags & imap::FLAG_FLAGGED) != 0, false);
}

void
BmImapLocalStore::Touch(const entry_ref& ref)
{
	BEntry entry(&ref);
	BEntry parent;
	BPath path;
	if (entry.GetParent(&parent) != B_OK || parent.GetPath(&path) != B_OK)
		return;
	BmString full = path.Path();
	BmString root = ThePrefs->GetString("MailboxPath") + "/";
	if (full.Compare(root, root.Length()) == 0)
		mTouchedFolders.insert(full.String() + root.Length());
}

void
BmImapLocalStore::Commit()
{
	for (std::set<std::string>::const_iterator it = mTouchedFolders.begin();
		 it != mTouchedFolders.end(); ++it) {
		BmRef<BmMailFolder> folder = TheMailFolderList->FindMailFolderBySubPath(it->c_str());
		if (folder)
			folder->RecreateCache();
	}
	mTouchedFolders.clear();
}

void
BmImapLocalStore::RemoveMessage(const imap::LocalMessage& msg)
{
	entry_ref ref;
	if (!FindRef(msg.localId, ref))
		return;
	Touch(ref);
	BEntry(&ref).Remove();
	mRefs.erase(msg.localId);
}

/*
 * Moves a message the server no longer vouches for out of the account tree,
 * into "IMAP quarantine/<mirror sub-path> (<uidvalidity>)", as a plain local
 * mail: without its IMAP identity no server operation can follow it.
 */
void
BmImapLocalStore::QuarantineMessage(const std::string& wireName, const imap::LocalMessage& msg)
{
	entry_ref ref;
	if (!FindRef(msg.localId, ref))
		return;
	BmString subPath;
	if (!MailboxPath(wireName, subPath))
		subPath = mRoot + "/" + SanitizeComponent(imap::DecodeMailboxName(wireName));
	BmString target = BmString(BM_IMAP_QUARANTINE_FOLDER "/") << subPath << " ("
					  << (uint32)msg.uidValidity << ")";
	if (!EnsureFolder(target)) {
		BM_LOGERR(BmString("Keeping ") << ref.name << " in place: no quarantine folder");
		return;
	}
	BNode node(&ref);
	node.RemoveAttr(BM_MAIL_ATTR_IMAP_FOLDER);
	node.RemoveAttr(BM_MAIL_ATTR_IMAP_UID);
	BDirectory dir(FullPath(target).String());
	BmString name = ref.name;
	for (int i = 1; dir.Contains(name.String()); ++i)
		name = BmString(ref.name) << "_" << i;
	Touch(ref);
	BEntry entry(&ref);
	if (entry.MoveTo(&dir, name.String()) != B_OK)
		BM_LOGERR(BmString("Could not quarantine ") << ref.name);
	mRefs.erase(msg.localId);
	BM_LOG(BM_LogRecv, BmString("Quarantined ") << ref.name << " into " << target);
}

void
BmImapLocalStore::Tag(const entry_ref& ref, const std::string& wireName, uint32_t uidValidity,
	uint32_t uid, bool setAccount)
{
	BNode node(&ref);
	if (node.InitCheck() != B_OK)
		return;
	if (setAccount)
		WriteStringAttr(node, BM_MAIL_ATTR_ACCOUNT, mAccount);
	WriteStringAttr(node, BM_MAIL_ATTR_IMAP_FOLDER, wireName.c_str());
	WriteStringAttr(node, BM_MAIL_ATTR_IMAP_UID, BmImapUidString(uidValidity, uid));
}

void
BmImapLocalStore::MoveIntoMailbox(entry_ref& ref, const std::string& wireName)
{
	BmString subPath;
	if (!MailboxPath(wireName, subPath))
		return;
	BDirectory dir(FullPath(subPath).String());
	BEntry entry(&ref);
	BDirectory parent;
	entry.GetParent(&parent);
	node_ref parentRef, dirRef;
	parent.GetNodeRef(&parentRef);
	dir.GetNodeRef(&dirRef);
	if (dir.InitCheck() != B_OK || parentRef == dirRef)
		return;
	BmString name = ref.name;
	for (int i = 1; dir.Contains(name.String()); ++i)
		name = BmString(ref.name) << "_" << i;
	Touch(ref);
	if (entry.MoveTo(&dir, name.String()) == B_OK) {
		entry.GetRef(&ref);
		Touch(ref);
	}
}

void
BmImapLocalStore::Renumber(const imap::LocalMessage& msg, const std::string& wireName,
	uint32_t uidValidity, uint32_t uid)
{
	AssignUid(msg.localId, wireName, uidValidity, uid);
}

void
BmImapLocalStore::AssignUid(
	const std::string& localId, const std::string& wireName, uint32_t uidValidity, uint32_t uid)
{
	entry_ref ref;
	if (!FindRef(localId, ref))
		return;
	// inside the account tree the user's latest placement wins: a later
	// move of this mail is still queued and will follow on the server
	if (!IsInAccountTree(ref))
		MoveIntoMailbox(ref, wireName);
	mRefs[localId] = ref;
	Tag(ref, wireName, uidValidity, uid, true);
}

bool
BmImapLocalStore::IsInAccountTree(const entry_ref& ref) const
{
	BPath path(&ref);
	BmString root = FullPath(mRoot) + "/";
	return path.InitCheck() == B_OK && BmString(path.Path()).Compare(root, root.Length()) == 0;
}

bool
BmImapLocalStore::ReadMessage(const std::string& localId, std::string& rfc822)
{
	entry_ref ref;
	if (!FindRef(localId, ref))
		return false;
	BFile file(&ref, B_READ_ONLY);
	off_t size;
	if (file.InitCheck() != B_OK || file.GetSize(&size) != B_OK)
		return false;
	rfc822.resize((size_t)size);
	return file.ReadAt(0, &rfc822[0], (size_t)size) == (ssize_t)size;
}
