/*
 * Copyright 2002-2006, project beam (http://sourceforge.net/projects/beam).
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 *
 * Authors:
 *		Oliver Tappe <beam@hirschkaefer.de>
 */

#ifndef _BmPrefsGeneralView_h
#define _BmPrefsGeneralView_h

#include "BmPrefsView.h"


class BFilePanel;
class BmTextControl;
class BmCheckControl;
class BmMenuControl;
class MButton;
/*------------------------------------------------------------------------------*\
	BmPrefsGeneralView
		-
\*------------------------------------------------------------------------------*/
class BmPrefsGeneralView : public BmPrefsView {
	typedef BmPrefsView inherited;

	enum {
		BM_SHOW_TOOLTIPS_CHANGED = 'bmTC',
		BM_MAKE_BEAM_STD_APP = 'bmBS',
		BM_SELECT_MAILBOX = 'bmSM',
		BM_ICONSET_SELECTED = 'bmSI',
		BM_WORKSPACE_SELECTED = 'bmWS',
		BM_TOOLBAR_LABEL_SELECTED = 'bmTL',
		BM_LISTVIEW_LIKE_TRACKER_CHANGED = 'bmLT',
		BM_MAIL_VIEW_FORMAT_SELECTED = 'bmMF',
		BM_START_FOLDER_SELECTED = 'bmSF',
		BM_BEEP_NEW_MAIL_CHANGED = 'bmBN',
		BM_NOTIFY_NEW_MAIL_CHANGED = 'bmNN'
	};

public:
	// c'tors and d'tor:
	BmPrefsGeneralView();
	virtual ~BmPrefsGeneralView();

	// overrides of BmPrefsView base:
	void Initialize();
	void Update();
	void WriteStateInfo();
	void SaveData();
	void UndoChanges();
	void SetDefaults();

	// overrides of BView base:
	void MessageReceived(BMessage* msg);

	static const char* const MSG_WORKSPACE;
	static const char* const MSG_ICON_PATH;

private:
	BmString MailboxButtonLabel();
	static int32 IconsetSize(const BmString& path);
	static BmString IconsetLabel(const BmString& path);
	void AddIconset(const BmString& path);
	void MarkIconset();

	BmCheckControl* mShowTooltipsControl;
	BmCheckControl* mListviewLikeTrackerControl;
	BmCheckControl* mBeepNewMailControl;
	BmCheckControl* mNotifyNewMailControl;
	BmMenuControl* mWorkspaceControl;
	BmMenuControl* mToolbarLabelControl;
	BmMenuControl* mIconsetControl;
	BmMenuControl* mMailViewFormatControl;
	BmMenuControl* mStartFolderControl;

	MButton* mMailboxButton;

	BFilePanel* mMailboxPanel;


	// Hide copy-constructor and assignment:
	BmPrefsGeneralView(const BmPrefsGeneralView&);
	BmPrefsGeneralView operator=(const BmPrefsGeneralView&);
};

#endif
