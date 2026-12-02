/*
 * Copyright 2002-2006, project beam (http://sourceforge.net/projects/beam).
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 *
 * Authors:
 *		Oliver Tappe <beam@hirschkaefer.de>
 */

#ifndef _BmImapAccount_h
#define _BmImapAccount_h

#include "BmMailKit.h"

#include "BmRecvAccount.h"

enum {
	BM_JOBWIN_IMAP = 'bmei'
	// sent to JobMetaController (or app) in order to
	// start pop-connection
};

// IMAP flag bitmask values, shared between BmImap (src-bmDaemon, which does
// the actual protocol talk) and BmMailRef (this library, which needs to
// queue outbound flag-changes without depending on src-bmDaemon):
enum {
	BM_IMAP_FLAG_SEEN = 1 << 0,
	BM_IMAP_FLAG_ANSWERED = 1 << 1,
	BM_IMAP_FLAG_FLAGGED = 1 << 2,
	BM_IMAP_FLAG_DELETED = 1 << 3,
	BM_IMAP_FLAG_DRAFT = 1 << 4
};

/*------------------------------------------------------------------------------*\
	BmImapAccount
		-	holds information about one specific IMAP-account
		- 	extends BmRecvAccount with IMAP-specific functionality
\*------------------------------------------------------------------------------*/
class IMPEXPBMMAILKIT BmImapAccount : public BmRecvAccount {
	typedef BmRecvAccount inherited;

public:
	BmImapAccount(const char* name, BmRecvAccountList* model);
	BmImapAccount(BMessage* archive, BmRecvAccountList* model);
	virtual ~BmImapAccount();

	// overrides of BmRecvAccount base:
	virtual const char* Type() const { return nType; }
	virtual int32 JobType() const { return BM_JOBWIN_IMAP; }

	virtual const char* DefaultPort(bool encrypted) const { return encrypted ? "993" : "143"; }

	virtual void GetSupportedAuthTypes(vector<BmString>& outList) const;

	BmString MailboxRootFolder() const { return RootFolderForName(Name()); }
	static BmString RootFolderForName(const BmString& accountName);

	inline bool UseIdle() const { return mUseIdle; }
	inline void UseIdle(bool b)
	{
		mUseIdle = b;
		TellModelItemUpdated(UPD_ALL);
	}

	// Server folder used for a special use ("\\Trash", "\\Drafts", "\\Sent",
	// "\\Junk"), as wire name; empty: detected automatically.
	BmString ServerFolder(const char* specialUse) const;
	void ServerFolder(const char* specialUse, const BmString& wireName);

	status_t Archive(BMessage* archive, bool deep = true) const;

	static const char* const nServerFolderUses[];
	static const int32 nServerFolderCount = 4;

	static const char* const AUTH_LOGIN;
	static const char* const AUTH_PLAIN;

	static const char* const nType;

private:
	bool mUseIdle;  // keep a connection open and wait for new mail (IDLE)
	BmString mServerFolders[nServerFolderCount];  // indexed like nServerFolderUses

	static int32 ServerFolderIndex(const char* specialUse);

	static const char* const MSG_USE_IDLE;
	static const char* const MSG_SERVER_FOLDERS[];

	BmImapAccount();  // hide default constructor
	// Hide copy-constructor and assignment:
	BmImapAccount(const BmImapAccount&);
	BmImapAccount operator=(const BmImapAccount&);
};

#endif
