/*
 * Copyright 2002-2006, project beam (http://sourceforge.net/projects/beam).
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 *
 * Authors:
 *		Oliver Tappe <beam@hirschkaefer.de>
 */
#include <Alert.h>
#include <Application.h>
#include <Directory.h>
#include <Entry.h>
#include <FilePanel.h>
#include <MenuItem.h>
#include <Path.h>
#include <PopUpMenu.h>
#include <Roster.h>

#include <ctype.h>
#include <stdlib.h>

#include <algorithm>
#include <vector>

#include <BeBuild.h>
#ifdef B_BEOS_VERSION_DANO
class BFont;
class BMessage;
class BPopUpMenu;
class BRect;
#endif
#include <HGroup.h>
#include <LayeredGroup.h>
#include <MPopup.h>
#include <MStringView.h>
#include <Space.h>
#include <VGroup.h>

#include "BetterButton.h"
#include "BubbleHelper.h"
#include "Colors.h"

#include "BmCheckControl.h"
#include "BmGuiUtil.h"
#include "BmLogHandler.h"
#include "BmMailFolder.h"
#include "BmMailFolderList.h"
#include "BmMailFolderView.h"
#include "BmMenuControl.h"
#include "BmMenuController.h"
#include "BmPrefs.h"
#include "BmPrefsGeneralView.h"
#include "BmResources.h"
#include "BmRosterBase.h"
#include "BmToolbarButton.h"
#include "BmUtil.h"


/********************************************************************************\
	BmPrefsGeneralView
\********************************************************************************/

const char* const BmPrefsGeneralView::MSG_WORKSPACE = "wspace";
const char* const BmPrefsGeneralView::MSG_ICON_PATH = "iconpath";

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
BmPrefsGeneralView::BmPrefsGeneralView()
	: inherited("General options"),
	  mMailboxPanel(NULL)
{
	MView* view = new VGroup(new Space(minimax(0, 10, 0, 10)),
		new HGroup(
			new MBorder(M_LABELED_BORDER, 10, (char*)"General GUI options",
				new VGroup(mWorkspaceControl
						   = new BmMenuControl("Workspace to start in:", new BPopUpMenu("")),
					new Space(minimax(0, 10, 0, 10)),
					mMailViewFormatControl
					= new BmMenuControl("Show mails as:", new BPopUpMenu("")),
					new Space(minimax(0, 10, 0, 10)),
					mStartFolderControl = new BmMenuControl("Folder to show at start:",
						new BmMenuController("", this, new BMessage(BM_START_FOLDER_SELECTED),
							&BmGuiRosterBase::RebuildFolderMenu,
							BM_MC_SKIP_FIRST_LEVEL | BM_MC_ADD_NONE_ITEM)),
					new Space(minimax(0, 10, 0, 10)),
					mListviewLikeTrackerControl = new BmCheckControl("Simulate Tracker's list view",
						new BMessage(BM_LISTVIEW_LIKE_TRACKER_CHANGED), this,
						ThePrefs->GetBool("ListviewLikeTracker", false)),
					new Space(minimax(0, 10, 0, 10)),
					mShowTooltipsControl
					= new BmCheckControl("Show tooltips for toolbar buttons and prefs",
						new BMessage(BM_SHOW_TOOLTIPS_CHANGED), this,
						ThePrefs->GetBool("ShowTooltips", true)),
					mBeepNewMailControl = new BmCheckControl("Play sound when new mail arrives",
						new BMessage(BM_BEEP_NEW_MAIL_CHANGED), this,
						ThePrefs->GetBool("BeepWhenNewMailArrived", true)),
					mNotifyNewMailControl
					= new BmCheckControl("Show notification when new mail arrives",
						new BMessage(BM_NOTIFY_NEW_MAIL_CHANGED), this,
						ThePrefs->GetBool("NotifyWhenNewMailArrived", true)),
					0)),
			new MBorder(M_LABELED_BORDER, 10, (char*)"Toolbar options",
				new VGroup(mToolbarLabelControl
						   = new BmMenuControl("Layout of labels in toolbar:", new BPopUpMenu("")),
					new Space(minimax(0, 10, 0, 10)),
					mIconsetControl = new BmMenuControl("Icon set:", new BPopUpMenu("")),
					0)),
			0),
		new HGroup(mMailboxButton = new BetterButton(MailboxButtonLabel().String(),
					   new BMessage(BM_SELECT_MAILBOX), this, minimax(-1, -1, -1, -1)),
			new Space(), 0),
		new Space(minimax(10, 0, 10, 0)),
		new HGroup(new BetterButton("Make Beamap preferred app for email" B_UTF8_ELLIPSIS,
					   new BMessage(BM_MAKE_BEAM_STD_APP), this, minimax(-1, -1, -1, -1)),
			new Space(), 0),
		new Space(), 0);
	mGroupView->AddChild(dynamic_cast<BView*>(view));
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
BmPrefsGeneralView::~BmPrefsGeneralView()
{
	delete mMailboxPanel;
	TheBubbleHelper->SetHelp(mWorkspaceControl, NULL);
	TheBubbleHelper->SetHelp(mListviewLikeTrackerControl, NULL);
	TheBubbleHelper->SetHelp(mShowTooltipsControl, NULL);
	TheBubbleHelper->SetHelp(mBeepNewMailControl, NULL);
	TheBubbleHelper->SetHelp(mNotifyNewMailControl, NULL);
	TheBubbleHelper->SetHelp(mToolbarLabelControl, NULL);
	TheBubbleHelper->SetHelp(mIconsetControl, NULL);
	TheBubbleHelper->SetHelp(mMailViewFormatControl, NULL);
	TheBubbleHelper->SetHelp(mStartFolderControl, NULL);
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
BmString
BmPrefsGeneralView::MailboxButtonLabel()
{
	BmString label("Set mailbox folder (currently '");
	label << ThePrefs->GetString("MailboxPath") << "')" B_UTF8_ELLIPSIS;
	return label;
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
static BmString
FolderName(const BmString& path)
{
	int32 pos = path.FindLast('/');
	return pos >= 0 ? BmString(path.String() + pos + 1) : path;
}

// "iconset 16 nuvola be-red" -> 16, 0 if the folder is named otherwise
int32
BmPrefsGeneralView::IconsetSize(const BmString& path)
{
	BmString name = FolderName(path);
	return name.ICompare("iconset ", 8) == 0 ? atoi(name.String() + 8) : 0;
}

// "iconset 16 nuvola be-red" -> "nuvola be-red (16 px)"
BmString
BmPrefsGeneralView::IconsetLabel(const BmString& path)
{
	BmString name = FolderName(path);
	if (name.ICompare("iconset ", 8) == 0) {
		name.Remove(0, 8);
		int32 space = name.FindFirst(' ');
		if (space > 0) {
			BmString size(name.String(), space);
			name.Remove(0, space + 1);
			name << " (" << size << " px)";
		}
	}
	if (name.Length())
		name[0] = (char)toupper(name[0]);
	return name;
}

void
BmPrefsGeneralView::AddIconset(const BmString& path)
{
	BMessage* msg = new BMessage(BM_ICONSET_SELECTED);
	msg->AddString(MSG_ICON_PATH, path.String());
	AddItemToMenu(mIconsetControl->Menu(), new BMenuItem(IconsetLabel(path).String(), msg), this);
}

void
BmPrefsGeneralView::MarkIconset()
{
	BmString current = ThePrefs->GetString("IconPath");
	BMenu* menu = mIconsetControl->Menu();
	for (int32 i = 0; i < menu->CountItems(); ++i) {
		const char* path = NULL;
		BMessage* msg = menu->ItemAt(i)->Message();
		if (msg && msg->FindString(MSG_ICON_PATH, &path) == B_OK && current == path) {
			mIconsetControl->MarkItem(menu->ItemAt(i)->Label());
			return;
		}
	}
	// a folder chosen by hand in an older version
	AddIconset(current);
	mIconsetControl->MarkItem(IconsetLabel(current).String());
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
void
BmPrefsGeneralView::Initialize()
{
	inherited::Initialize();

	TheBubbleHelper->SetHelp(
		mWorkspaceControl, "In this menu you can select the workspace that Beamap should live in.");
	TheBubbleHelper->SetHelp(mListviewLikeTrackerControl,
		"If checked, Beamap's list views will behave like the one's in Tracker:\n"
		"Shift-click toggles selection, Option-click expands selection.");
	TheBubbleHelper->SetHelp(mShowTooltipsControl,
		"Checking this makes Beamap show a small \n"
		"info window (just like this one) when the \n"
		"mouse pointer hovers over a GUI item.");
	TheBubbleHelper->SetHelp(mBeepNewMailControl,
		"If checked, Beamap plays the system sound \"New E-mail\"\n"
		"when unread mail arrives in an IMAP inbox.");
	TheBubbleHelper->SetHelp(mNotifyNewMailControl,
		"If checked, Beamap shows a desktop notification\n"
		"when unread mail arrives in an IMAP inbox.");
	TheBubbleHelper->SetHelp(mToolbarLabelControl,
		"Here you can select if and where the label\n"
		"shall be shown inside a toolbar button");
	TheBubbleHelper->SetHelp(mIconsetControl,
		"The icons used in toolbars and lists.\n"
		"Smaller sets make the toolbars smaller.");
	TheBubbleHelper->SetHelp(mMailViewFormatControl,
		"Which version of a mail that comes as plain text and HTML\n"
		"is shown first. The switch below a mail changes it for that\n"
		"mail. Mails that only come as HTML are always shown as HTML.\n"
		"Remote content (images and styles from the internet, often\n"
		"used to track readers) stays blocked unless you load it for\n"
		"a mail or trust its sender (see 'Remote content').");

	TheBubbleHelper->SetHelp(mStartFolderControl,
		"The folder selected when Beamap starts.\n"
		"<none>: the folder that was selected when Beamap was last quit.");

	const char* formats[] = {"Plain text", "HTML", NULL};
	for (int32 i = 0; formats[i]; ++i) {
		AddItemToMenu(mMailViewFormatControl->Menu(),
			new BMenuItem(formats[i], new BMessage(BM_MAIL_VIEW_FORMAT_SELECTED)), this);
	}

	// add workspaces:
	int32 count = count_workspaces();
	for (int32 i = 0; i <= count; ++i) {
		BMessage* msg = new BMessage(BM_WORKSPACE_SELECTED);
		msg->AddInt32(MSG_WORKSPACE, i);
		BmString label;
		if (i)
			label << i;
		else
			label = "Current";
		AddItemToMenu(mWorkspaceControl->Menu(), new BMenuItem(label.String(), msg), this);
	}

	// add label-layouts:
	const char* layouts[] = {"Left", "Right", "Top", "Bottom", "Hide", NULL};
	for (int32 i = 0; layouts[i]; ++i) {
		BMessage* msg = new BMessage(BM_TOOLBAR_LABEL_SELECTED);
		AddItemToMenu(mToolbarLabelControl->Menu(), new BMenuItem(layouts[i], msg), this);
	}

	// add the icon sets shipped in Beam's "Icons" folder, smallest first:
	std::vector<BmString> iconsets;
	BDirectory iconsDir((BmString(BeamRoster->AppPath()) << "/Icons").String());
	BEntry entry;
	while (iconsDir.GetNextEntry(&entry, true) == B_OK) {
		BPath path;
		if (entry.IsDirectory() && entry.GetPath(&path) == B_OK)
			iconsets.push_back(path.Path());
	}
	std::sort(iconsets.begin(), iconsets.end(), [](const BmString& a, const BmString& b) {
		int32 sa = IconsetSize(a), sb = IconsetSize(b);
		if (sa != sb)
			return sa < sb;
		return IconsetLabel(a).ICompare(IconsetLabel(b)) < 0;
	});
	for (size_t i = 0; i < iconsets.size(); ++i)
		AddIconset(iconsets[i]);

	Update();
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
void
BmPrefsGeneralView::Update()
{
	mWorkspaceControl->MarkItem(ThePrefs->GetString("Workspace", "Current").String());
	mToolbarLabelControl->MarkItem(ThePrefs->GetString("ShowToolbarLabel", "Bottom").String());
	MarkIconset();
	mMailViewFormatControl->MarkItem(
		ThePrefs->GetBool("PreferHtmlPart", false) ? "HTML" : "Plain text");
	BmString startFolder = ThePrefs->GetString("StartFolder", "");
	mStartFolderControl->MarkItem(
		startFolder.Length() ? startFolder.String() : BM_NoItemLabel.String());
	mListviewLikeTrackerControl->SetValueSilently(ThePrefs->GetBool("ListviewLikeTracker", false));
	mShowTooltipsControl->SetValueSilently(ThePrefs->GetBool("ShowTooltips", true));
	mBeepNewMailControl->SetValueSilently(ThePrefs->GetBool("BeepWhenNewMailArrived", true));
	mNotifyNewMailControl->SetValueSilently(ThePrefs->GetBool("NotifyWhenNewMailArrived", true));
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
void
BmPrefsGeneralView::WriteStateInfo()
{
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
void
BmPrefsGeneralView::SaveData()
{
	ThePrefs->Store();
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
void
BmPrefsGeneralView::UndoChanges()
{
	ThePrefs->ResetToSaved();
	TheResources->InitializeWithPrefs();
	TheToolbarManager->UpdateAll();
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
void
BmPrefsGeneralView::SetDefaults()
{
	ThePrefs->ResetToDefault();
	TheResources->InitializeWithPrefs();
	TheToolbarManager->UpdateAll();
}

/*------------------------------------------------------------------------------*\
	MessageReceived( msg)
		-
\*------------------------------------------------------------------------------*/
void
BmPrefsGeneralView::MessageReceived(BMessage* msg)
{
	try {
		switch (msg->what) {
			case BM_LISTVIEW_LIKE_TRACKER_CHANGED:
			{
				bool b = mListviewLikeTrackerControl->Value();
				ThePrefs->SetBool("ListviewLikeTracker", b);
				ColumnListView::SetExtendedSelectionPolicy(b);
				NoticeChange();
				break;
			}
			case BM_SHOW_TOOLTIPS_CHANGED:
			{
				ThePrefs->SetBool("ShowTooltips", mShowTooltipsControl->Value());
				TheBubbleHelper->EnableHelp(mShowTooltipsControl->Value());
				NoticeChange();
				break;
			}
			case BM_BEEP_NEW_MAIL_CHANGED:
			{
				ThePrefs->SetBool("BeepWhenNewMailArrived", mBeepNewMailControl->Value());
				NoticeChange();
				break;
			}
			case BM_NOTIFY_NEW_MAIL_CHANGED:
			{
				ThePrefs->SetBool("NotifyWhenNewMailArrived", mNotifyNewMailControl->Value());
				NoticeChange();
				break;
			}
			case BM_TOOLBAR_LABEL_SELECTED:
			{
				BMenuItem* item = mToolbarLabelControl->Menu()->FindMarked();
				if (item) {
					ThePrefs->SetString("ShowToolbarLabel", item->Label());
					TheToolbarManager->UpdateAll();
					NoticeChange();
				}
				break;
			}
			case BM_ICONSET_SELECTED:
			{
				const char* path = NULL;
				if (msg->FindString(MSG_ICON_PATH, &path) == B_OK) {
					ThePrefs->SetString("IconPath", path);
					TheResources->InitializeWithPrefs();
					TheToolbarManager->UpdateAll();
					NoticeChange();
				}
				break;
			}
			case BM_MAIL_VIEW_FORMAT_SELECTED:
			{
				BMenuItem* item = mMailViewFormatControl->Menu()->FindMarked();
				if (item) {
					ThePrefs->SetBool("PreferHtmlPart", BmString(item->Label()) == "HTML");
					NoticeChange();
				}
				break;
			}
			case BM_START_FOLDER_SELECTED:
			{
				BMenuItem* item = NULL;
				void* ptr;
				if (msg->FindPointer("source", &ptr) == B_OK)
					item = static_cast<BMenuItem*>(ptr);
				BmString path = mStartFolderControl->ItemPath(item);
				if (path == BM_NoItemLabel)
					path.Truncate(0);
				ThePrefs->SetString("StartFolder", path);
				mStartFolderControl->MarkItem(path.Length() ? path.String() : BM_NoItemLabel.String());
				NoticeChange();
				break;
			}
			case BM_WORKSPACE_SELECTED:
			{
				BMenuItem* item = mWorkspaceControl->Menu()->FindMarked();
				if (item) {
					ThePrefs->SetString("Workspace", item->Label());
					NoticeChange();
				}
				break;
			}
			case BM_MAKE_BEAM_STD_APP:
			{
				int32 buttonPressed;
				if (msg->FindInt32("which", &buttonPressed) != B_OK) {
					// first step, ask user about it:
					BAlert* alert = new BAlert("Set Beamap as preferred app",
						"This will make Beamap the preferred application for "
						"the following mimetypes:\n\n"
						"\tEmail (text/x-email)\n"
						"\tInternet-messages (message/rfc822).",
						"OK", "Cancel", NULL, B_WIDTH_AS_USUAL, B_WARNING_ALERT);
					alert->SetShortcut(1, B_ESCAPE);
					alert->Go(new BInvoker(new BMessage(BM_MAKE_BEAM_STD_APP), BMessenger(this)));
				} else {
					// second step, do it if user said ok:
					if (buttonPressed == 0) {
						app_info appInfo;
						if (be_app->GetAppInfo(&appInfo) != B_OK)
							break;
						BMimeType mt("text/x-email");
						if (mt.InitCheck() == B_OK)
							mt.SetPreferredApp(appInfo.signature);
						mt.SetTo("message/rfc822");
						if (mt.InitCheck() == B_OK)
							mt.SetPreferredApp(appInfo.signature);
						NoticeChange();
						BAlert* alert = new BAlert("Set Beamap as preferred app",
							"Done, Beamap is now the preferred application for email.", "OK", NULL,
							NULL, B_WIDTH_AS_USUAL, B_INFO_ALERT);
						alert->Go();
					}
				}
				break;
			}
			case BM_SELECT_MAILBOX:
			{
				entry_ref mailboxRef;
				if (msg->FindRef("refs", 0, &mailboxRef) != B_OK) {
					// first step, let user select new mailbox:
					if (!mMailboxPanel) {
						entry_ref eref;
						status_t err
							= get_ref_for_path(ThePrefs->GetString("MailboxPath").String(), &eref);
						mMailboxPanel = new BFilePanel(B_OPEN_PANEL, new BMessenger(this),
							err == B_OK ? &eref : NULL, B_DIRECTORY_NODE, false, msg);
					}
					mMailboxPanel->Show();
				} else {
					// second step, set mailbox accordingly:
					BEntry entry(&mailboxRef);
					BPath path;
					if (entry.GetPath(&path) == B_OK) {
						ThePrefs->SetString("MailboxPath", path.Path());
						mMailboxButton->SetLabel(MailboxButtonLabel().String());
						layoutprefs();
						layout(Bounds());
						TheMailFolderList->MailboxPathHasChanged(true);
						NoticeChange();
						BAlert* alert = new BAlert("Mailbox path",
							"Done, Beamap will use the new mailbox after a restart", "OK", NULL, NULL,
							B_WIDTH_AS_USUAL, B_INFO_ALERT);
						alert->Go();
					}
				}
				break;
			}
			case B_CANCEL:
			{
				// since a SavePanel seems to avoid quitting, thus stopping Beam
				// from proper exit, we detroy the panel:
				if (mMailboxPanel && !mMailboxPanel->IsShowing()) {
					delete mMailboxPanel;
					mMailboxPanel = NULL;
				}
				break;
			}
			default:
				inherited::MessageReceived(msg);
		}
	} catch (BM_error& err) {
		// a problem occurred, we tell the user:
		BM_SHOWERR(BmString("PrefsView_") << Name() << ":\n\t" << err.what());
	}
}
