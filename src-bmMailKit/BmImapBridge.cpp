/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#include "BmImapBridge.h"

#include <stdio.h>
#include <stdlib.h>

#include "BmImapAccount.h"
#include "BmMail.h"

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
