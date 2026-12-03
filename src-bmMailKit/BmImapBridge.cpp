/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#include "BmImapBridge.h"

#include <stdio.h>
#include <stdlib.h>

#include <Directory.h>
#include <Entry.h>

#include "BmIdentity.h"
#include "BmImapAccount.h"
#include "BmLogHandler.h"
#include "BmMail.h"
#include "BmMailFolder.h"
#include "BmMailFolderList.h"
#include "BmMailRef.h"
#include "BmRecvAccount.h"

BmImapBridge* TheImapBridge = NULL;

const char* BM_FOLDER_ATTR_IMAP_ACCOUNT = "MAIL:beam/imap-account";
const char* BM_FOLDER_ATTR_IMAP_MAILBOX = "MAIL:beam/imap-mailbox";

BmString
BmImapUidString(uint32 uidValidity, uint32 uid)
{
	char buf[32];
	snprintf(buf, sizeof(buf), "%u:%u", (unsigned)uidValidity, (unsigned)uid);
	return buf;
}

bool
BmParseImapUid(const BmString& s, uint32& uidValidity, uint32& uid)
{
	int32 colon = s.FindFirst(':');
	if (colon <= 0)
		return false;
	char* end;
	unsigned long v = strtoul(s.String(), &end, 10);
	if (end != s.String() + colon)
		return false;
	unsigned long u = strtoul(s.String() + colon + 1, &end, 10);
	if (*end != '\0' || !u)
		return false;
	uidValidity = (uint32)v;
	uid = (uint32)u;
	return true;
}

uint32
BmImapFlagsForStatus(const BmString& status, bool flagged)
{
	uint32 flags = 0;
	if (status == BM_MAIL_STATUS_NEW)
		flags = 0;
	else if (status == BM_MAIL_STATUS_DRAFT)
		flags = BM_IMAP_FLAG_DRAFT;
	else if (status == BM_MAIL_STATUS_REPLIED)
		flags = BM_IMAP_FLAG_SEEN | BM_IMAP_FLAG_ANSWERED;
	else
		// read, forwarded, redirected, sent, ...: all imply "seen"
		flags = BM_IMAP_FLAG_SEEN;
	if (flagged)
		flags |= BM_IMAP_FLAG_FLAGGED;
	return flags;
}

const char*
BmStatusForImapFlags(uint32 flags)
{
	if (flags & BM_IMAP_FLAG_DRAFT)
		return BM_MAIL_STATUS_DRAFT;
	if (flags & BM_IMAP_FLAG_ANSWERED)
		return BM_MAIL_STATUS_REPLIED;
	if (flags & BM_IMAP_FLAG_SEEN)
		return BM_MAIL_STATUS_READ;
	return BM_MAIL_STATUS_NEW;
}

BmString
BmImapAccountForIdentity(const BmString& identityName)
{
	if (!identityName.Length())
		return BmString();
	BmRef<BmListModelItem> identItem = TheIdentityList->FindItemByKey(identityName);
	BmIdentity* ident = dynamic_cast<BmIdentity*>(identItem.Get());
	if (!ident)
		return BmString();
	BmRef<BmListModelItem> accItem = TheRecvAccountList->FindItemByKey(ident->RecvAccount());
	BmImapAccount* acc = dynamic_cast<BmImapAccount*>(accItem.Get());
	return acc ? acc->Name() : BmString();
}

BmString
BmImapSpecialFolder(const BmString& account, const char* specialUse, BmString& mailbox)
{
	mailbox.Truncate(0);
	if (!TheImapBridge || !account.Length())
		return BmString();
	mailbox = TheImapBridge->SpecialMailbox(account, specialUse);
	if (!mailbox.Length())
		return BmString();
	BmString path = TheImapBridge->LocalFolderFor(account, mailbox);
	if (!path.Length() || !TheMailFolderList->FindMailFolderBySubPath(path))
		return BmString();
	return path;
}

void
BmImapFileSentMail(BmMail* mail)
{
	BmString account = BmImapAccountForIdentity(mail->IdentityName());
	BmString mailbox;
	BmString path = BmImapSpecialFolder(account, "\\Sent", mailbox);
	BmMailRef* ref = mail->MailRef();
	if (!path.Length() || !ref)
		return;
	BmRef<BmMailFolder> folder = TheMailFolderList->FindMailFolderBySubPath(path);
	BDirectory dir(folder->EntryRefPtr());
	BEntry entry(ref->EntryRefPtr());
	BmString name = ref->EntryRef().name;
	for (int32 i = 1; dir.Contains(name.String()); ++i)
		name = BmString(ref->EntryRef().name) << "_" << i;
	if (entry.MoveTo(&dir, name.String()) != B_OK) {
		BM_LOGERR(BmString("Could not move sent mail into ") << path);
		return;
	}
	TheImapBridge->QueueAppend(account, mailbox, ref->NodeRef(), BM_IMAP_FLAG_SEEN,
		mail->GetFieldVal(BM_FIELD_MESSAGE_ID));
}

bool
BmImapSpamToJunk(BmMail* mail, BmString& folderName, BmImapJunkMove& move)
{
	move = BmImapJunkMove();
	if (!mail || !TheImapBridge || !TheRecvAccountList)
		return false;
	BmString account = mail->AccountName();
	BmRef<BmListModelItem> accItem = TheRecvAccountList->FindItemByKey(account);
	if (!dynamic_cast<BmImapAccount*>(accItem.Get()))
		return false;
	uint32 uidValidity, uid;
	if (!mail->ImapFolder().Length() || !BmParseImapUid(mail->ImapUID(), uidValidity, uid))
		return false;
	BmString junk;
	BmString path = BmImapSpecialFolder(account, "\\Junk", junk);
	if (!path.Length())
		return false;
	folderName = path;
	if (junk == mail->ImapFolder())
		return false;
	move.account = account;
	move.fromMailbox = mail->ImapFolder();
	move.uidValidity = uidValidity;
	move.uid = uid;
	move.toMailbox = junk;
	move.messageId = mail->GetFieldVal(BM_FIELD_MESSAGE_ID);
	return true;
}

void
BmImapQueueJunkMove(const BmImapJunkMove& move)
{
	if (TheImapBridge && move.uid)
		TheImapBridge->QueueMove(move.account, move.fromMailbox, move.uidValidity, move.uid,
			move.toMailbox, move.messageId);
}
