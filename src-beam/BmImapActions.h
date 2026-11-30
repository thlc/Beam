/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#ifndef _BmImapActions_h
#define _BmImapActions_h

#include <Entry.h>
#include <Node.h>

#include "BmString.h"

class BDirectory;

/*------------------------------------------------------------------------------*\
	IMAP side of local mail actions: local moves/deletes stay purely local
	file operations, these helpers queue the matching server operations.
\*------------------------------------------------------------------------------*/

struct BmImapMailInfo {
	BmImapMailInfo() : uidValidity(0), uid(0), flags(0) {}
	bool IsOnServer() const { return account.Length() && mailbox.Length() && uid; }

	BmString account;
	BmString mailbox;  // wire name
	uint32 uidValidity;
	uint32 uid;
	uint32 flags;
	node_ref nodeRef;
};

struct BmImapFolderInfo {
	bool IsMailbox() const { return account.Length() && mailbox.Length(); }

	BmString account;
	BmString mailbox;  // wire name
};

bool BmReadImapMailInfo(const entry_ref& ref, BmImapMailInfo& info);
BmImapFolderInfo BmReadImapFolderInfo(const BDirectory& dir);
BmString BmReadMessageId(const entry_ref& ref);

// To be called for every mail right after it has been moved locally from
// 'source' (info read before the move) into 'dest'.
void BmImapMailMoved(const BmImapMailInfo& source, const entry_ref& movedRef,
	const BmImapFolderInfo& dest);

// Sub-path of the local mirror of an account's Trash mailbox; empty if the
// mail does not belong to an IMAP account with a Trash, or is in it already.
BmString BmImapTrashFolderFor(const BmImapMailInfo& info);

// The mail is about to be deleted for good (from an IMAP Trash, or an
// account without one): remove it from the server too.
void BmImapMailDeleted(const BmImapMailInfo& info);

#endif
