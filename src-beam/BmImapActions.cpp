/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#include "BmImapActions.h"

#include <Directory.h>
#include <File.h>

#include <ctype.h>
#include <strings.h>

#include "BmImapBridge.h"
#include "BmLogHandler.h"
#include "BmMail.h"
#include "BmStorageUtil.h"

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
	return true;
}

BmImapFolderInfo
BmReadImapFolderInfo(const BDirectory& dir)
{
	BmImapFolderInfo info;
	BmReadStringAttr(&dir, BM_FOLDER_ATTR_IMAP_ACCOUNT, info.account);
	BmReadStringAttr(&dir, BM_FOLDER_ATTR_IMAP_MAILBOX, info.mailbox);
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
		if (dest.mailbox != source.mailbox) {
			TheImapBridge->QueueMove(source.account, source.mailbox, source.uid, dest.mailbox,
				BmReadMessageId(movedRef));
		}
		return;
	}
	if (dest.IsMailbox()) {
		// into another account or from a local folder: upload a copy
		TheImapBridge->QueueAppend(dest.account, dest.mailbox, source.nodeRef, source.flags,
			BmReadMessageId(movedRef));
	}
	if (fromServer) {
		// left its account: remove the server copy
		TheImapBridge->QueueExpunge(source.account, source.mailbox, source.uid);
		if (!dest.IsMailbox())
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
		TheImapBridge->QueueExpunge(info.account, info.mailbox, info.uid);
}
