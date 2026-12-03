/*
 * Copyright 2026, Thomas Lecomte.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */

#include <Alert.h>
#include <ListItem.h>

#include <algorithm>

#include <HGroup.h>
#include <LayeredGroup.h>
#include <MListView.h>
#include <MScrollView.h>
#include <MStringView.h>
#include <Space.h>
#include <VGroup.h>

#include "BetterButton.h"
#include "BubbleHelper.h"
#include "BmTextControl.h"

#include "BmBasics.h"
#include "BmLogHandler.h"
#include "BmPrefsRemoteContentView.h"
#include "BmRemoteContentAllowlist.h"

BmPrefsRemoteContentView::BmPrefsRemoteContentView()
	: inherited("Remote content")
{
	mListView = new MListView(B_MULTIPLE_SELECTION_LIST, minimax(200, 150, 1E5, 1E5));
	MView* view = new VGroup(new Space(minimax(0, 10, 0, 10)),
		new MBorder(M_LABELED_BORDER, 10,
			(char*)"Senders and domains whose remote content is loaded",
			new VGroup(new MStringView("HTML mails from these addresses, or from any address "
									   "of these @domains, load images and styles from the "
									   "internet without asking."),
				new Space(minimax(0, 5, 0, 5)), new MScrollView(mListView, false, true),
				new Space(minimax(0, 5, 0, 5)),
				new HGroup(mEntryControl = new BmTextControl("Address or @domain:"),
					new Space(minimax(5, 0, 5, 0)),
					mAddButton = new BetterButton("Add", new BMessage(BM_ADD_ENTRY), this, minimax(-1, -1, -1, -1)),
					new Space(minimax(5, 0, 5, 0)),
					mRemoveButton
					= new BetterButton(
						"Remove", new BMessage(BM_REMOVE_ENTRY), this, minimax(-1, -1, -1, -1)),
					0),
				0)),
		new Space(), 0);
	mGroupView->AddChild(dynamic_cast<BView*>(view));
}

BmPrefsRemoteContentView::~BmPrefsRemoteContentView()
{
	TheBubbleHelper->SetHelp(mEntryControl, NULL);
	TheBubbleHelper->SetHelp(mListView, NULL);
	for (int32 i = mListView->CountItems() - 1; i >= 0; --i)
		delete mListView->RemoveItem(i);
}

void
BmPrefsRemoteContentView::Initialize()
{
	inherited::Initialize();
	TheBubbleHelper->SetHelp(mEntryControl,
		"Enter an address (news@shop.example) or a whole domain\n"
		"(@shop.example, that domain only, not its subdomains).\n"
		"The sender address of a mail is easily forged: only trust\n"
		"senders whose tracking you do not mind.");
	TheBubbleHelper->SetHelp(mListView,
		"Entries are also added from the bar above an HTML mail\n"
		"('Always load from ...'). Select entries and press\n"
		"'Remove' to revoke them.");
	mEntryControl->SetMessage(new BMessage(BM_ADD_ENTRY));
	mEntryControl->SetTarget(this);
	mListView->SetSelectionMessage(new BMessage(BM_ENTRY_SELECTED));
	mListView->SetTarget(this);
	Reload();
}

// the bar above HTML mails may have changed the list since it was shown
void
BmPrefsRemoteContentView::Activated()
{
	bool wasInitialized = InitDone();
	inherited::Activated();
	if (wasInitialized && !mChanged)
		Reload();
}

void
BmPrefsRemoteContentView::Update()
{
	if (InitDone())
		FillList();
}

void
BmPrefsRemoteContentView::Reload()
{
	mEntries = BmRemoteContentAllowlist::Entries();
	FillList();
}

void
BmPrefsRemoteContentView::FillList()
{
	for (int32 i = mListView->CountItems() - 1; i >= 0; --i)
		delete mListView->RemoveItem(i);
	for (size_t i = 0; i < mEntries.size(); ++i)
		mListView->AddItem(new BStringItem(mEntries[i].String()));
	UpdateButtons();
}

void
BmPrefsRemoteContentView::UpdateButtons()
{
	mRemoveButton->SetEnabled(mListView->CurrentSelection(0) >= 0);
}

void
BmPrefsRemoteContentView::SaveData()
{
	if (mChanged)
		BmRemoteContentAllowlist::SetEntries(mEntries);
}

void
BmPrefsRemoteContentView::UndoChanges()
{
	if (InitDone())
		Reload();
}

void
BmPrefsRemoteContentView::MessageReceived(BMessage* msg)
{
	try {
		switch (msg->what) {
			case BM_ADD_ENTRY:
			{
				BmString entry = BmRemoteContentAllowlist::Normalize(mEntryControl->Text());
				if (!entry.Length()) {
					BAlert* alert = new BAlert("Remote content",
						"Please enter an address (name@example.com) or a domain (@example.com).",
						"OK", NULL, NULL, B_WIDTH_AS_USUAL, B_WARNING_ALERT);
					alert->Go(NULL);
					break;
				}
				if (std::find(mEntries.begin(), mEntries.end(), entry) == mEntries.end()) {
					mEntries.push_back(entry);
					std::sort(mEntries.begin(), mEntries.end());
					FillList();
					NoticeChange();
				}
				mEntryControl->SetText("");
				break;
			}
			case BM_REMOVE_ENTRY:
			{
				std::vector<BmString> kept;
				for (int32 i = 0; i < mListView->CountItems(); ++i) {
					if (!mListView->IsItemSelected(i))
						kept.push_back(mEntries[size_t(i)]);
				}
				if (kept.size() != mEntries.size()) {
					mEntries = kept;
					FillList();
					NoticeChange();
				}
				break;
			}
			case BM_ENTRY_SELECTED:
				UpdateButtons();
				break;
			default:
				inherited::MessageReceived(msg);
		}
	} catch (BM_error& err) {
		BM_SHOWERR(BmString("PrefsView_") << Name() << ":\n\t" << err.what());
	}
}
