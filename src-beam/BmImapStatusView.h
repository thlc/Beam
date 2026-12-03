/*
 * Copyright 2026, Thomas Lecomte.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */

#ifndef _BmImapStatusView_h
#define _BmImapStatusView_h

#include <map>

#include <View.h>

#include "MMenuBar.h"

#include "BmString.h"

class BMessageRunner;

/*------------------------------------------------------------------------------*\
	BmImapStatusView
		-	shows the state of every IMAP session at the right end of the
			menu bar: "<icon> <account>", entries separated by a middle dot
		-	lives inside BmStatusMenuBar, in the room right of the menus
		-	green dot: up to date, spinner: connecting/syncing,
			red cross: failed, grey circle: offline
		-	the tooltip of an entry carries the detailed status text
\*------------------------------------------------------------------------------*/
class BmImapStatusView : public BView {
	typedef BView inherited;

public:
	BmImapStatusView();
	~BmImapStatusView();

	// state is an imap::Session::State, STOPPED removes the entry
	void SetStatus(const BmString& account, int32 state, const BmString& text);

	// overrides of BView:
	void AttachedToWindow();
	void Draw(BRect updateRect);
	void FrameResized(float width, float height);
	void MessageReceived(BMessage* msg);
	void MouseMoved(BPoint point, uint32 transit, const BMessage* dragMessage);

private:
	enum Icon { ICON_OK, ICON_BUSY, ICON_FAILED, ICON_OFFLINE };
	struct Entry {
		Icon icon;
		BmString text;
		BRect frame;  // where the entry was last drawn, for the tooltip
	};
	typedef std::map<BmString, Entry> EntryMap;

	static Icon IconFor(int32 state);
	float IconSize() const;
	float EntriesWidth(bool withNames) const;
	void DrawIcon(Icon icon, BRect rect);
	void UpdateSpinner();
	void UpdateToolTip();

	EntryMap mEntries;
	BMessageRunner* mSpinnerRunner;
	int32 mSpinnerFrame;
	BPoint mMousePos;
	bool mMouseInside;
	BmString mToolTipText;

	// Hide copy-constructor and assignment:
	BmImapStatusView(const BmImapStatusView&);
	BmImapStatusView operator=(const BmImapStatusView&);
};

/*------------------------------------------------------------------------------*\
	BmStatusMenuBar
		-	the main window's menu bar, with a BmImapStatusView filling the
			space right of its last menu
\*------------------------------------------------------------------------------*/
class BmStatusMenuBar : public MMenuBar {
	typedef MMenuBar inherited;

public:
	BmStatusMenuBar();

	BmImapStatusView* StatusView() const { return mStatusView; }

	// overrides of BView:
	void AllAttached();
	void FrameResized(float width, float height);

private:
	void PlaceStatusView();

	BmImapStatusView* mStatusView;
};

#endif
