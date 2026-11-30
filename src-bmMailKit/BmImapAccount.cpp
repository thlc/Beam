/*
 * Copyright 2002-2006, project beam (http://sourceforge.net/projects/beam).
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 *
 * Authors:
 *		Oliver Tappe <beam@hirschkaefer.de>
 */

#include <Application.h>
#include <ByteOrder.h>
#include <File.h>
#include <Message.h>
#include <MessageRunner.h>

#include "BmBasics.h"
#include "BmIdentity.h"
#include "BmImapAccount.h"
#include "BmLogHandler.h"
#include "BmMailFolder.h"
#include "BmRosterBase.h"
#include "BmUtil.h"

/********************************************************************************\
	BmImapAccount
\********************************************************************************/

const char* const BmImapAccount::AUTH_LOGIN = "LOGIN";
const char* const BmImapAccount::AUTH_PLAIN = "PLAIN";

const char* const BmImapAccount::nType = "IMAP";

const char* const BmImapAccount::MSG_USE_IDLE = "bm:imapidle";

/*------------------------------------------------------------------------------*\
	BmImapAccount()
		-	c'tor
\*------------------------------------------------------------------------------*/
BmImapAccount::BmImapAccount(const char* name, BmRecvAccountList* model)
	: inherited(name, model),
	  mUseIdle(true)
{
	mPortNr = 143;
	mPortNrString = "143";
	SetupIntervalRunner();
}

/*------------------------------------------------------------------------------*\
	BmImapAccount( archive)
		-	c'tor
		-	constructs a BmImapAccount from a BMessage
		-	UID tracking fields written by earlier versions are ignored, the
			IMAP session keeps its own state files now
\*------------------------------------------------------------------------------*/
BmImapAccount::BmImapAccount(BMessage* archive, BmRecvAccountList* model)
	: inherited(archive, model),
	  mUseIdle(true)
{
	bool useIdle;
	if (archive->FindBool(MSG_USE_IDLE, &useIdle) == B_OK)
		mUseIdle = useIdle;
	SetupIntervalRunner();
}

/*------------------------------------------------------------------------------*\
	Archive( archive, deep)
\*------------------------------------------------------------------------------*/
status_t
BmImapAccount::Archive(BMessage* archive, bool deep) const
{
	status_t ret = inherited::Archive(archive, deep);
	if (ret == B_OK)
		ret = archive->AddBool(MSG_USE_IDLE, mUseIdle);
	return ret;
}

/*------------------------------------------------------------------------------*\
	MailboxRootFolder()
		-	sub-path (relative to the mailbox root) of the local folder that
			mirrors this account's mailboxes
\*------------------------------------------------------------------------------*/
BmString
BmImapAccount::RootFolderForName(const BmString& accountName)
{
	BmString name = accountName;
	name.ReplaceAll('/', '_');
	if (name == "." || name == "..")
		name = "imap";
	return name;
}

/*------------------------------------------------------------------------------*\
	~BmImapAccount()
		-	d'tor
\*------------------------------------------------------------------------------*/
BmImapAccount::~BmImapAccount() {}

/*------------------------------------------------------------------------------*\
	GetSupportedAuthTypes()
		-
\*------------------------------------------------------------------------------*/
void
BmImapAccount::GetSupportedAuthTypes(vector<BmString>& outList) const
{
	outList.push_back(AUTH_AUTO);
	outList.push_back(AUTH_CRAM_MD5);
	outList.push_back(AUTH_PLAIN);
	outList.push_back(AUTH_LOGIN);
	outList.push_back(AUTH_NONE);
}
