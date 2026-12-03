/*
 * Copyright 2026, Thomas Lecomte.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */

#ifndef _BmPrefsRemoteContentView_h
#define _BmPrefsRemoteContentView_h

#include <vector>

#include "BmPrefsView.h"

class BetterButton;
class BmTextControl;
class MListView;

/*------------------------------------------------------------------------------*\
	BmPrefsRemoteContentView
		-	lists the addresses and domains whose HTML mails load remote
			content (BmRemoteContentAllowlist) and lets the user add or
			revoke entries; written on Save like the other preferences
\*------------------------------------------------------------------------------*/
class BmPrefsRemoteContentView : public BmPrefsView {
	typedef BmPrefsView inherited;

	enum {
		BM_ADD_ENTRY = 'bmRA',
		BM_REMOVE_ENTRY = 'bmRR',
		BM_ENTRY_SELECTED = 'bmRS'
	};

public:
	BmPrefsRemoteContentView();
	virtual ~BmPrefsRemoteContentView();

	// overrides of BmPrefsView base:
	void Activated();
	void Initialize();
	void Update();
	void SaveData();
	void UndoChanges();

	// overrides of BView base:
	void MessageReceived(BMessage* msg);

private:
	void Reload();
	void FillList();
	void UpdateButtons();

	std::vector<BmString> mEntries;
	MListView* mListView;
	BmTextControl* mEntryControl;
	BetterButton* mAddButton;
	BetterButton* mRemoveButton;

	BmPrefsRemoteContentView(const BmPrefsRemoteContentView&);
	BmPrefsRemoteContentView operator=(const BmPrefsRemoteContentView&);
};

#endif
