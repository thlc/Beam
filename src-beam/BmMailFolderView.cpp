/*
 * Copyright 2002-2006, project beam (http://sourceforge.net/projects/beam).
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 *
 * Authors:
 *		Oliver Tappe <beam@hirschkaefer.de>
 */

#include <Alert.h>
#include <MenuItem.h>
#include <PopUpMenu.h>

#include <vector>
#include "BmString.h"

#include "TextEntryAlert.h"

#include "BeamApp.h"

#include "BmBasics.h"
#include "BmJobStatusWin.h"
#include "BmLogHandler.h"
#include "BmMail.h"
#include "BmMailFolder.h"
#include "BmMailFolderList.h"
#include "BmMailFolderView.h"
#include "BmImapActions.h"
#include "BmImapFoldersWin.h"
#include "BmMailMover.h"
#include "BmMailRefView.h"
#include "BmMsgTypes.h"
#include "BmPrefs.h"
#include "BmResources.h"
#include "BmUtil.h"

/********************************************************************************\
	BmMailFolderItem
\********************************************************************************/

enum Columns {
	COL_EXPANDER = 0,
	COL_ICON,
	COL_NAME,
	COL_SPECIAL_COUNT,
	COL_TOTAL_COUNT
};

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
BmMailFolderItem::BmMailFolderItem(
	ColumnListView* lv, BmListModelItem* _item, bool, BMessage* archive)
	: inherited(lv, _item, true, archive)
{
	BmBitmapHandle* icon = TheResources->IconByName("Folder");
	SetColumnContent(COL_ICON, icon, 2.0);
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
BmMailFolderItem::~BmMailFolderItem() {}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
void
BmMailFolderItem::UpdateView(BmUpdFlags flags, bool redraw, uint32 updColBitmap)
{
	BmMailFolder* folder(ModelItem());
	if (!folder)
		return;
	if (flags & (UPD_KEY | BmMailFolder::UPD_HAVE_SPECIAL_STATUS)) {
		Bold(folder->SpecialMailCount());
		SetColumnContent(COL_NAME, folder->Name().String());
		if (redraw)
			updColBitmap = 0xFFFFFFFF;
		// Bold() may have changed font, need to redraw everything!
	}
	if (flags & BmMailFolder::UPD_HAVE_SPECIAL_STATUS) {
		updColBitmap |= (1UL << COL_EXPANDER);
	}
	if (flags & BmMailFolder::UPD_SPECIAL_COUNT) {
		BmString newCountStr;
		size_t newCount = folder->SpecialMailCount();
		if (newCount == 0)
			newCountStr = "-";
		else if (newCount < 0)
			newCountStr = "?";
		else
			newCountStr << newCount;
		SetColumnContent(COL_SPECIAL_COUNT, newCountStr.String());
		updColBitmap |= (1UL << COL_SPECIAL_COUNT);
	}
	if (flags & BmMailFolder::UPD_TOTAL_COUNT) {
		BmString totalCountStr;
		int32 totalCount = folder->MailCount();
		if (totalCount == 0)
			totalCountStr = "-";
		else if (totalCount < 0)
			totalCountStr = "?";
		else
			totalCountStr << totalCount;
		SetColumnContent(COL_TOTAL_COUNT, totalCountStr.String());
		updColBitmap |= (1UL << COL_TOTAL_COUNT);
	}
	inherited::UpdateView(flags, redraw, updColBitmap);
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
int
BmMailFolderItem::CompareItems(
	const CLVListItem* a_Item1, const CLVListItem* a_Item2, int32 KeyColumn, int32 col_flags)
{
	if (ThePrefs->GetBool("InOutAlwaysAtTop", false)) {
		// handle special case for in & out-folders to be fixed at top:
		const BmMailFolderItem* item1 = dynamic_cast<const BmMailFolderItem*>(a_Item1);
		const BmMailFolderItem* item2 = dynamic_cast<const BmMailFolderItem*>(a_Item2);
		if (item1 == NULL || item2 == NULL)
			return 0;
		BmMailFolder* folder1(item1->ModelItem());
		BmMailFolder* folder2(item2->ModelItem());
		if (folder1 == NULL || folder2 == NULL)
			return 0;

		CLVSortMode sortmode = TheMailFolderView->ColumnAt(KeyColumn)->SortMode();
		int32 rev = sortmode == Ascending ? 1 : -1;

		BmMailFolder* topFolder = TheMailFolderList->TopFolder();
		bool folder1FollowsTop = (folder1->Parent().Get() == topFolder);
		bool folder2FollowsTop = (folder2->Parent().Get() == topFolder);
		if (folder1->Name().ICompare(BmMailFolder::IN_FOLDER_NAME) == 0 && folder1FollowsTop)
			return -1 * rev;
		if (folder2->Name().ICompare(BmMailFolder::IN_FOLDER_NAME) == 0 && folder2FollowsTop)
			return 1 * rev;
		if (folder1->Name().ICompare(BmMailFolder::OUT_FOLDER_NAME) == 0 && folder1FollowsTop)
			return -1 * rev;
		if (folder2->Name().ICompare(BmMailFolder::OUT_FOLDER_NAME) == 0 && folder2FollowsTop)
			return 1 * rev;
		if (folder1->Name().ICompare(BmMailFolder::DRAFT_FOLDER_NAME) == 0 && folder1FollowsTop)
			return -1 * rev;
		if (folder2->Name().ICompare(BmMailFolder::DRAFT_FOLDER_NAME) == 0 && folder2FollowsTop)
			return 1 * rev;
		if (folder1->Name().ICompare(BmMailFolder::QUARANTINE_FOLDER_NAME) == 0
			&& folder1FollowsTop)
			return -1 * rev;
		if (folder2->Name().ICompare(BmMailFolder::QUARANTINE_FOLDER_NAME) == 0
			&& folder2FollowsTop)
			return 1 * rev;
		if (folder1->Name().ICompare(BmMailFolder::SPAM_FOLDER_NAME) == 0 && folder1FollowsTop)
			return -1 * rev;
		if (folder2->Name().ICompare(BmMailFolder::SPAM_FOLDER_NAME) == 0 && folder2FollowsTop)
			return 1 * rev;
	}
	return CLVEasyItem::CompareItems(a_Item1, a_Item2, KeyColumn, col_flags);
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
BmBitmapHandle*
BmMailFolderItem::GetExpanderBitmap(bool expanded)
{
	BmMailFolder* folder(ModelItem());
	if (!expanded && folder && folder->HasSpecialMailInSubfolders())
		return TheResources->IconByName("Expander_Right_Special");
	else
		return inherited::GetExpanderBitmap(expanded);
}


/********************************************************************************\
	BmMailFolderView
\********************************************************************************/


const char* const BmMailFolderView::MSG_CURR_FOLDER = "bm:currfolder";
const char* const BmMailFolderView::MSG_VERSION = "bm:ver";

const char* const BmMailFolderView::MSG_HAVE_SELECTED_FOLDER = "bm:fsel";

int16 BmMailFolderView::nArchiveVersion = 1;

BmMailFolderView* BmMailFolderView::theInstance = NULL;

enum {
	BMM_CONNECT_LAYOUT = 'bmCL',
	BMM_MARK_FOLDER_READ = 'bmMR'
};

/*------------------------------------------------------------------------------*\
	MarkFolderRead( data)
		-	marks every new mail of the given folder as read, via BMM_MARK_AS
		-	thread-entry func, data is a heap-allocated BmRef<BmMailFolder>
\*------------------------------------------------------------------------------*/
static int32
MarkFolderRead(void* data)
{
	BmRef<BmMailFolder>* folderRef = static_cast<BmRef<BmMailFolder>*>(data);
	BmRef<BmMailFolder> folder(*folderRef);
	delete folderRef;
	try {
		BmRef<BmMailRefList> refList = folder->MailRefList();
		if (!refList)
			return B_OK;
		refList->LoadInThisThread();
		BmMailRefVect* refs = new BmMailRefVect();
		{
			BmAutolockCheckGlobal lock(refList->ModelLocker());
			if (!lock.IsLocked()) {
				delete refs;
				BM_THROW_RUNTIME(folder->Name() + ":MarkFolderRead(): Unable to get lock");
			}
			for (BmModelItemMap::const_iterator iter = refList->begin(); iter != refList->end();
				 ++iter) {
				BmMailRef* ref = dynamic_cast<BmMailRef*>(iter->second.Get());
				if (ref && ref->Status() == BM_MAIL_STATUS_NEW)
					refs->push_back(ref);
			}
		}
		BM_LOG(BM_LogApp, BmString("marking ") << (int32)refs->size() << " mail(s) in folder <"
											   << folder->Name() << "> as read");
		if (refs->empty()) {
			delete refs;
			return B_OK;
		}
		BMessage msg(BMM_MARK_AS);
		msg.AddString(BeamApplication::MSG_STATUS, BM_MAIL_STATUS_READ);
		msg.AddPointer(BeamApplication::MSG_MAILREF_VECT, static_cast<void*>(refs));
		if (be_app->PostMessage(&msg) != B_OK)
			delete refs;
	} catch (BM_error& err) {
		BM_SHOWERR(BmString("MarkFolderRead:\n\t") << err.what());
	}
	return B_OK;
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
BmMailFolderView*
BmMailFolderView::CreateInstance(int32 width, int32 height)
{
	if (theInstance)
		return theInstance;
	else
		return theInstance = new BmMailFolderView(width, height);
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
BmMailFolderView::BmMailFolderView(int32 width, int32 height)
	: inherited(BRect(0, 0, float(width - 1), float(height - 1)), "Beam_FolderView",
		  B_SINGLE_SELECTION_LIST, true, true),
	  mPartnerMailRefView(NULL),
	  mHaveSelectedFolder(false)
{
	AddColumn(new CLVColumn(NULL, 14.0,
		CLV_EXPANDER | CLV_LOCK_AT_BEGINNING | CLV_NOT_MOVABLE | CLV_COLTYPE_BITMAP, 14.0));
	AddColumn(new CLVColumn(NULL, 18.0,
		CLV_LOCK_AT_BEGINNING | CLV_NOT_MOVABLE | CLV_NOT_RESIZABLE | CLV_PUSH_PASS
			| CLV_MERGE_WITH_RIGHT | CLV_COLTYPE_BITMAP,
		18.0));
	AddColumn(new CLVColumn(
		"Folders", 100.0, CLV_SORT_KEYABLE | CLV_LOCK_AT_BEGINNING | CLV_NOT_MOVABLE, 50.0));
	AddColumn(new CLVColumn("New", 35.0, CLV_RIGHT_JUSTIFIED, 20.0));
	AddColumn(new CLVColumn("Mails", 35.0, CLV_RIGHT_JUSTIFIED, 20.0));
	SetSortFunction(BmMailFolderItem::CompareItems);
	SetSortKey(COL_NAME);
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
BmMailFolderView::~BmMailFolderView()
{
	theInstance = NULL;
}

/*------------------------------------------------------------------------------*\
	Archive()
		-
\*------------------------------------------------------------------------------*/
status_t
BmMailFolderView::Archive(BMessage* archive, bool deep) const
{
	status_t ret = inherited::Archive(archive, deep);
	if (ret == B_OK) {
		archive->AddInt16(MSG_VERSION, nArchiveVersion);
		BmRef<BmMailFolder> currFolder = CurrentFolder();
		if (currFolder)
			archive->AddString(MSG_CURR_FOLDER, currFolder->Key().String());
	}
	return ret;
}

/*------------------------------------------------------------------------------*\
	Unarchive()
		-
\*------------------------------------------------------------------------------*/
status_t
BmMailFolderView::Unarchive(const BMessage* archive, bool deep)
{
	status_t err = inherited::Unarchive(archive, deep);
	if (err == B_OK) {
		int16 version = 0;
		archive->FindInt16(MSG_VERSION, &version);
		if (version < 1) {
			// make room for (and show) 'New'- and 'Mails'-columns:
			ColumnAt(2)->SetWidth(100);
			ColumnAt(3)->SetWidth(30);
			ColumnAt(4)->SetWidth(30);
			ShowColumn(3);
			ShowColumn(4);
		}
		mLastActiveKey = archive->FindString(MSG_CURR_FOLDER);
	}
	return err;
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
BmListViewItem*
BmMailFolderView::CreateListViewItem(BmListModelItem* item, BMessage* archive)
{
	if (ThePrefs->GetBool("RestoreFolderStates"))
		return new BmMailFolderItem(this, item, true, archive);
	else
		return new BmMailFolderItem(this, item, true, NULL);
}

/*------------------------------------------------------------------------------*\
	AcceptsDropOf( msg)
		-
\*------------------------------------------------------------------------------*/
bool
BmMailFolderView::AcceptsDropOf(const BMessage* msg)
{
	return (msg && msg->what == B_SIMPLE_DATA);
}

/*------------------------------------------------------------------------------*\
	HandleDrop( msg)
		-
\*------------------------------------------------------------------------------*/
void
BmMailFolderView::HandleDrop(BMessage* msg)
{
	static int jobNum = 1;
	type_code tc;
	int32 refCount;
	if (msg && mCurrHighlightItem && (msg->what == B_SIMPLE_DATA)
		&& msg->GetInfo("refs", &tc, &refCount) == B_OK) {
		BmRef<BmMailFolder> folder(dynamic_cast<BmMailFolder*>(mCurrHighlightItem->ModelItem()));
		if (folder) {
			BMessage tmpMsg(BM_JOBWIN_MOVEMAILS);
			entry_ref* refs = new entry_ref[refCount];
			int i = 0;
			for (; i < refCount; ++i) {
				if (msg->FindRef("refs", i, &refs[i]) != B_OK)
					break;
			}
			tmpMsg.AddPointer(BmMailMover::MSG_REFS, (void*)refs);
			tmpMsg.AddInt32(BmMailMover::MSG_REF_COUNT, i);
			BmString jobName = folder->Name();
			jobName << jobNum++;
			tmpMsg.AddString(BmJobModel::MSG_JOB_NAME, jobName.String());
			tmpMsg.AddString(BmJobModel::MSG_MODEL, folder->Key().String());
			TheJobStatusWin->PostMessage(&tmpMsg);
		}
	}
	inherited::HandleDrop(msg);
}

/*------------------------------------------------------------------------------*\
	MouseDown( point)
		-
\*------------------------------------------------------------------------------*/
void
BmMailFolderView::MouseDown(BPoint point)
{
	int32 clickIndex = IndexOf(point);
	// a click below the last folder would deselect and empty the mail list:
	if (clickIndex >= 0)
		inherited::MouseDown(point);
	if (ThePrefs->GetBool("FolderViewPassesFocusToRefView", true)) {
		if (mPartnerMailRefView)
			mPartnerMailRefView->MakeFocus(true);
	}
	BMessage* msg = Looper()->CurrentMessage();
	int32 buttons;
	if (clickIndex >= 0 && msg->FindInt32("buttons", &buttons) == B_OK
		&& buttons == B_SECONDARY_MOUSE_BUTTON) {
		Select(clickIndex);
		ShowMenu(point);
	}
}

/*------------------------------------------------------------------------------*\
	JobIsDone( completed)
		-	Hook function that is called whenever the jobmodel associated to this
			controller indicates that it is done (meaning: the list has been
			fetched and is now ready to be displayed).
\*------------------------------------------------------------------------------*/
void
BmMailFolderView::JobIsDone(bool completed)
{
	inherited::JobIsDone(completed);
	BmString startFolder = ThePrefs->GetString("StartFolder", "");
	if (startFolder.Length() && TheMailFolderList) {
		BmRef<BmMailFolder> folder = TheMailFolderList->FindMailFolderBySubPath(startFolder);
		if (folder && SelectFolder(folder.Get()))
			return;
	}
	if (mLastActiveKey.Length()) {
		BmRef<BmDataModel> modelRef(DataModel());
		BmListModel* listModel = dynamic_cast<BmListModel*>(modelRef.Get());
		if (listModel) {
			BmRef<BmListModelItem> item = listModel->FindItemByKey(mLastActiveKey);
			SelectFolder(item.Get());
		}
	}
}

/*------------------------------------------------------------------------------*\
	SelectFolder( folder)
		-	expands the collapsed parents of the folder first, as a hidden item
			cannot be selected
\*------------------------------------------------------------------------------*/
bool
BmMailFolderView::SelectFolder(BmListModelItem* folder)
{
	if (!folder)
		return false;
	std::vector<BmListModelItem*> parents;
	for (BmListModelItem* p = folder->Parent().Get(); p; p = p->Parent().Get())
		parents.push_back(p);
	for (auto it = parents.rbegin(); it != parents.rend(); ++it) {
		BmListViewItem* parentItem = FindViewItemFor(*it);
		if (parentItem && !parentItem->IsExpanded())
			Expand(parentItem);
	}
	BmListViewItem* viewItem = FindViewItemFor(folder);
	int32 index = viewItem ? IndexOf(viewItem) : -1;
	if (index < 0)
		return false;
	Select(index);
	ScrollToSelection();
	return true;
}

/*------------------------------------------------------------------------------*\
	KeyDown()
		-
\*------------------------------------------------------------------------------*/
void
BmMailFolderView::KeyDown(const char* bytes, int32 numBytes)
{
	if (numBytes == 1) {
		switch (bytes[0]) {
			// implement remote navigation within ref-/mail-view
			// (via cursor-keys with modifiers):
			case B_PAGE_UP:
			case B_PAGE_DOWN:
			case B_UP_ARROW:
			case B_DOWN_ARROW:
			{
				int32 mods = Window()->CurrentMessage()->FindInt32("modifiers");
				if (mods & (B_LEFT_CONTROL_KEY | B_RIGHT_OPTION_KEY)) {
					// leave in modifiers to address mailview:
					if (mPartnerMailRefView)
						mPartnerMailRefView->KeyDown(bytes, numBytes);
				} else if (mods & (B_SHIFT_KEY)) {
					// remove modifiers to address mailrefview:
					Window()->CurrentMessage()->ReplaceInt32("modifiers", 0);
					if (mPartnerMailRefView)
						mPartnerMailRefView->KeyDown(bytes, numBytes);
				} else
					inherited::KeyDown(bytes, numBytes);
				break;
			}
			case B_SPACE:
			{
				if (mPartnerMailRefView)
					mPartnerMailRefView->KeyDown(bytes, numBytes);
				else
					inherited::KeyDown(bytes, numBytes);
				return;
			}
			default:
				inherited::KeyDown(bytes, numBytes);
				break;
		}
	}
}

/*------------------------------------------------------------------------------*\
	MessageReceived( msg)
		-
\*------------------------------------------------------------------------------*/
void
BmMailFolderView::MessageReceived(BMessage* msg)
{
	try {
		BmRef<BmMailFolder> folder;
		int32 buttonPressed;
		switch (msg->what) {
			case BMM_NEW_MAILFOLDER:
			{
				folder = CurrentFolder();
				if (!folder)
					return;
				if (msg->FindInt32("which", &buttonPressed) != B_OK) {
					// first step, ask user about it:
					TextEntryAlert* alert = new TextEntryAlert(
						"New Mail-Folder", "Enter name of new folder:", "", "Cancel", "OK");
					alert->SetShortcut(0, B_ESCAPE);
					alert->Go(new BInvoker(new BMessage(BMM_NEW_MAILFOLDER), BMessenger(this)));
				} else {
					// second step, do it if user said ok:
					if (buttonPressed == 1) {
						BmString newName = msg->FindString("entry_text");
						BmImapFolderInfo imapInfo = BmReadImapFolderInfo(folder.Get());
						BmString complaint;
						if (!BmImapCheckNewFolder(imapInfo, newName, complaint))
							ShowAlertWithType(complaint, B_WARNING_ALERT);
						else if (newName.Length() > 0 && folder->CreateSubFolder(newName.String()))
							BmImapFolderCreated(imapInfo, newName);
					}
				}
				break;
			}
			case BMM_RENAME_MAILFOLDER:
			{
				folder = CurrentFolder();
				if (!folder)
					return;
				if (msg->FindInt32("which", &buttonPressed) != B_OK) {
					// first step, ask user about it:
					TextEntryAlert* alert = new TextEntryAlert("Rename Mail-Folder",
						"Enter new name for folder:", folder->Name().String(), "Cancel", "OK");
					alert->SetShortcut(0, B_ESCAPE);
					alert->Go(new BInvoker(new BMessage(BMM_RENAME_MAILFOLDER), BMessenger(this)));
				} else {
					// second step, do it if user said ok:
					if (buttonPressed == 1) {
						BmString newName = msg->FindString("entry_text");
						BmImapFolderInfo imapInfo = BmReadImapFolderInfo(folder.Get());
						BmString complaint;
						if (!BmImapCheckRenameFolder(imapInfo, newName, complaint))
							ShowAlertWithType(complaint, B_WARNING_ALERT);
						else if (newName.Length() > 0 && folder->Rename(newName.String()))
							BmImapFolderRenamed(imapInfo, newName);
					}
				}
				break;
			}
			case BMM_DELETE_MAILFOLDER:
			{
				folder = CurrentFolder();
				if (!folder)
					return;
				if (msg->FindInt32("which", &buttonPressed) != B_OK) {
					// first step, ask user about it:
					BmImapFolderInfo imapInfo = BmReadImapFolderInfo(folder.Get());
					BmString question;
					const char* action = "Move to Trash";
					if (imapInfo.IsMailbox()) {
						int32 children = BmImapCountSubMailboxes(imapInfo);
						question << "Delete the folder <" << folder->Name() << ">";
						if (children)
							question << " and its " << children << " sub-folder(s)";
						question << " on the server of account <" << imapInfo.account
								 << ">?\n\nTheir messages are deleted permanently on the "
									"server. The local copies are moved to the Trash.";
						action = "Delete on server";
					} else
						question << "Are you sure about trashing the folder <" << folder->Name()
								 << ">?";
					BAlert* alert = new BAlert("Trash mail folder", question.String(), action,
						"Cancel", NULL, B_WIDTH_AS_USUAL, B_WARNING_ALERT);
					alert->SetShortcut(1, B_ESCAPE);
					alert->Go(new BInvoker(new BMessage(BMM_DELETE_MAILFOLDER), BMessenger(this)));
				} else {
					// second step, do it if user said ok:
					BmImapFolderInfo imapInfo = BmReadImapFolderInfo(folder.Get());
					BmString complaint;
					if (buttonPressed == 0 && !BmImapCheckDeleteFolder(imapInfo, complaint))
						ShowAlertWithType(complaint, B_WARNING_ALERT);
					else if (buttonPressed == 0 && folder->MoveToTrash())
						BmImapFolderDeleted(imapInfo);
				}
				break;
			}
			case BMM_IMAP_FOLDERS:
			{
				folder = CurrentFolder();
				if (folder) {
					BmImapFolderInfo info = BmReadImapFolderInfo(folder.Get());
					if (info.account.Length())
						BmImapFoldersWin::Show(info.account);
				}
				break;
			}
			case BMM_MARK_FOLDER_READ:
			{
				folder = CurrentFolder();
				if (!folder)
					return;
				BmRef<BmMailFolder>* data = new BmRef<BmMailFolder>(folder);
				thread_id tid = spawn_thread(&MarkFolderRead, "Folder-Marker", B_NORMAL_PRIORITY, data);
				if (tid < 0 || resume_thread(tid) != B_OK) {
					delete data;
					BM_THROW_RUNTIME("Could not spawn thread to mark folder as read");
				}
				break;
			}
			case BMM_RECACHE_MAILFOLDER:
			{
				folder = CurrentFolder();
				if (!folder)
					return;
				folder->RecreateCache(true);
				if (mPartnerMailRefView)
					mPartnerMailRefView->StartJob();
				break;
			}
			case BMM_CONNECT_LAYOUT:
			{
				folder = CurrentFolder();
				if (!folder)
					return;
				bool connected = folder->RefListStateInfoConnectedToParent();
				folder->RefListStateInfoConnectedToParent(!connected);
				if (mPartnerMailRefView)
					mPartnerMailRefView->ReadStateInfo();
				break;
			}
			case B_MOUSE_WHEEL_CHANGED:
			{
				if (modifiers() & (B_LEFT_CONTROL_KEY | B_RIGHT_OPTION_KEY)) {
					if (mPartnerMailRefView) {
						BMessage msg2(*msg);
						Looper()->PostMessage(&msg2, mPartnerMailRefView);
						return;
					}
				}
				if (modifiers() & B_SHIFT_KEY) {
					if (mPartnerMailRefView) {
						BMessage msg2(*msg);
						msg2.AddBool("bm:passed_on", true);
						Looper()->PostMessage(&msg2, mPartnerMailRefView);
						return;
					}
				}
				inherited::MessageReceived(msg);
				break;
			}
			default:
				inherited::MessageReceived(msg);
		}
	} catch (BM_error& err) {
		// a problem occurred, we tell the user:
		BM_SHOWERR(BmString("MailFolderView:\n\t") << err.what());
	}
}

/*------------------------------------------------------------------------------*\
	SelectionChanged()
		-
\*------------------------------------------------------------------------------*/
void
BmMailFolderView::SelectionChanged(void)
{
	if (!mPartnerMailRefView)
		return;
	BmRef<BmMailFolder> folder = CurrentFolder();
	if (folder)
		mPartnerMailRefView->ShowFolder(folder.Get());
	else
		mPartnerMailRefView->ShowFolder(NULL);
	SendNoticesIfNeeded(folder ? true : false);
}


/*------------------------------------------------------------------------------*\
	SendNoticesIfNeeded()
		-
\*------------------------------------------------------------------------------*/
void
BmMailFolderView::SendNoticesIfNeeded(bool haveSelectedFolder)
{
	if (haveSelectedFolder != mHaveSelectedFolder) {
		mHaveSelectedFolder = haveSelectedFolder;
		BMessage msg(BM_NTFY_MAILFOLDER_SELECTION);
		msg.AddBool(MSG_HAVE_SELECTED_FOLDER, mHaveSelectedFolder);
		SendNotices(BM_NTFY_MAILFOLDER_SELECTION, &msg);
	}
}

/*------------------------------------------------------------------------------*\
	ItemInvoked( index)
		-
\*------------------------------------------------------------------------------*/
void
BmMailFolderView::ItemInvoked(int32 index)
{
	BmMailFolderItem* folderItem;
	folderItem = dynamic_cast<BmMailFolderItem*>(ItemAt(index));
	if (folderItem) {
		BmMailFolder* folder(folderItem->ModelItem());
		if (folder) {
			// open current mail-folder in tracker:
			BMessenger tracker("application/x-vnd.Be-TRAK");
			BMessage msg(B_REFS_RECEIVED);
			msg.AddRef("refs", folder->EntryRefPtr());
			tracker.SendMessage(&msg);
		}
	}
}

/*------------------------------------------------------------------------------*\
	CurrentFolder()
		-
\*------------------------------------------------------------------------------*/
BmRef<BmMailFolder>
BmMailFolderView::CurrentFolder(void) const
{
	int32 selection = CurrentSelection();
	if (selection >= 0) {
		BmMailFolderItem* folderItem;
		folderItem = dynamic_cast<BmMailFolderItem*>(ItemAt(selection));
		if (folderItem)
			return folderItem->ModelItem();
	}
	return NULL;
}

/*------------------------------------------------------------------------------*\
	( )
		-
\*------------------------------------------------------------------------------*/
void
BmMailFolderView::ShowMenu(BPoint point)
{
	BmRef<BmMailFolder> folder = CurrentFolder();

	BPopUpMenu* theMenu = new BPopUpMenu("MailFolderViewMenu", false, false);
	BFont font(*be_plain_font);
	theMenu->SetFont(&font);

	BMenuItem* item;
	if (folder) {
		item = new BMenuItem("New folder" B_UTF8_ELLIPSIS, new BMessage(BMM_NEW_MAILFOLDER));
		item->SetTarget(this);
		theMenu->AddItem(item);

		item = new BMenuItem("Rename folder" B_UTF8_ELLIPSIS, new BMessage(BMM_RENAME_MAILFOLDER));
		item->SetTarget(this);
		theMenu->AddItem(item);

		item = new BMenuItem("Delete folder" B_UTF8_ELLIPSIS, new BMessage(BMM_DELETE_MAILFOLDER));
		item->SetTarget(this);
		theMenu->AddItem(item);

		theMenu->AddSeparatorItem();
		item = new BMenuItem("Mark folder as read", new BMessage(BMM_MARK_FOLDER_READ));
		item->SetTarget(this);
		theMenu->AddItem(item);

		if (BmReadImapFolderInfo(folder.Get()).account.Length()) {
			theMenu->AddSeparatorItem();
			item = new BMenuItem("IMAP folders" B_UTF8_ELLIPSIS, new BMessage(BMM_IMAP_FOLDERS));
			item->SetTarget(this);
			theMenu->AddItem(item);
		}

		theMenu->AddSeparatorItem();

		item = new BMenuItem("Connect listview-layout to parent", new BMessage(BMM_CONNECT_LAYOUT));
		folder = CurrentFolder();
		if (folder && folder->RefListStateInfoConnectedToParent())
			item->SetMarked(true);
		item->SetTarget(this);
		theMenu->AddItem(item);

		theMenu->AddSeparatorItem();

		item = new BMenuItem("Recreate cache", new BMessage(BMM_RECACHE_MAILFOLDER));
		item->SetTarget(this);
		theMenu->AddItem(item);
	}

	ConvertToScreen(&point);
	BRect openRect;
	openRect.top = point.y - 5;
	openRect.bottom = point.y + 5;
	openRect.left = point.x - 5;
	openRect.right = point.x + 5;
	theMenu->SetAsyncAutoDestruct(true);
	theMenu->Go(point, true, false, openRect, true);
}
