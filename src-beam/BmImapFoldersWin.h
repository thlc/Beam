/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#ifndef _BmImapFoldersWin_h
#define _BmImapFoldersWin_h

#include <Window.h>

#include "BmString.h"

class BGroupView;
class BStringView;

/*------------------------------------------------------------------------------*\
	BmImapFoldersWin
		-	lists the mailboxes of an IMAP account; checked ones are
			subscribed (and therefore mirrored locally)
\*------------------------------------------------------------------------------*/
class BmImapFoldersWin : public BWindow {
	typedef BWindow inherited;

public:
	static void Show(const BmString& account);

	void MessageReceived(BMessage* msg);

private:
	BmImapFoldersWin(const BmString& account);

	void Populate();

	BmString mAccount;
	BGroupView* mList;
	BStringView* mStatus;
};

#endif
