/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#include "BmImapFoldersWin.h"

#include <Application.h>
#include <Button.h>
#include <CheckBox.h>
#include <GroupView.h>
#include <LayoutBuilder.h>
#include <MessageRunner.h>
#include <ScrollView.h>
#include <StringView.h>

#include <algorithm>
#include <vector>

#include "BmImapBridge.h"

enum {
	BM_IMAP_TOGGLE_SUBSCRIPTION = 'bIts',
	BM_IMAP_REFRESH_FOLDERS = 'bIrf',
	BM_IMAP_RELOAD_FOLDERS = 'bIrl'
};

void
BmImapFoldersWin::Show(const BmString& account)
{
	// one window per account
	for (int32 i = 0; i < be_app->CountWindows(); ++i) {
		BmImapFoldersWin* win = dynamic_cast<BmImapFoldersWin*>(be_app->WindowAt(i));
		if (win && win->mAccount == account) {
			win->Activate();
			return;
		}
	}
	(new BmImapFoldersWin(account))->BWindow::Show();
}

BmImapFoldersWin::BmImapFoldersWin(const BmString& account)
	: inherited(BRect(100, 100, 520, 560), (BmString("IMAP folders: ") << account).String(),
		  B_TITLED_WINDOW, B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
	  mAccount(account)
{
	mList = new BGroupView(B_VERTICAL, 0);
	mList->GroupLayout()->SetInsets(B_USE_SMALL_SPACING);
	BScrollView* scroller = new BScrollView("folders", mList, 0, false, true);
	scroller->SetExplicitMinSize(BSize(320, 260));
	mStatus = new BStringView("status", "");
	BLayoutBuilder::Group<>(this, B_VERTICAL)
		.SetInsets(B_USE_WINDOW_SPACING)
		.Add(new BStringView("hint", "Checked folders are subscribed and kept in sync."))
		.Add(scroller)
		.AddGroup(B_HORIZONTAL)
			.Add(mStatus)
			.AddGlue()
			.Add(new BButton("Refresh", new BMessage(BM_IMAP_REFRESH_FOLDERS)))
		.End();
	Populate();
}

void
BmImapFoldersWin::Populate()
{
	while (mList->CountChildren() > 0) {
		BView* child = mList->ChildAt(0);
		child->RemoveSelf();
		delete child;
	}
	std::vector<BmImapBridge::MailboxEntry> boxes;
	if (TheImapBridge)
		boxes = TheImapBridge->Mailboxes(mAccount);
	std::sort(boxes.begin(), boxes.end(),
		[](const BmImapBridge::MailboxEntry& a, const BmImapBridge::MailboxEntry& b) {
			if (a.wireName == "INBOX" || b.wireName == "INBOX")
				return a.wireName == "INBOX" && b.wireName != "INBOX";
			return a.name.ICompare(b.name) < 0;
		});
	for (size_t i = 0; i < boxes.size(); ++i) {
		const BmImapBridge::MailboxEntry& box = boxes[i];
		BmString label = box.name;
		if (box.specialUse.Length())
			label << "   (" << BmString(box.specialUse.String() + 1) << ")";
		BMessage* msg = new BMessage(BM_IMAP_TOGGLE_SUBSCRIPTION);
		msg->AddString("mailbox", box.wireName.String());
		BCheckBox* check = new BCheckBox(box.wireName.String(), label.String(), msg);
		check->SetValue(box.subscribed ? B_CONTROL_ON : B_CONTROL_OFF);
		check->SetEnabled(box.selectable && box.wireName != "INBOX");
		mList->AddChild(check);
	}
	mList->GroupLayout()->AddItem(BSpaceLayoutItem::CreateGlue());
	BmString status;
	status << (int32)boxes.size() << " folders on the server";
	if (!boxes.size())
		status = "No folder list yet, connecting" B_UTF8_ELLIPSIS;
	mStatus->SetText(status.String());
}

void
BmImapFoldersWin::MessageReceived(BMessage* msg)
{
	switch (msg->what) {
		case BM_IMAP_TOGGLE_SUBSCRIPTION:
		{
			BCheckBox* source = NULL;
			msg->FindPointer("source", (void**)&source);
			BmString mailbox = msg->FindString("mailbox");
			if (TheImapBridge && source) {
				TheImapBridge->QueueMailboxOp(mAccount,
					source->Value() == B_CONTROL_ON ? BmImapBridge::MAILBOX_SUBSCRIBE
													: BmImapBridge::MAILBOX_UNSUBSCRIBE,
					mailbox);
			}
			break;
		}
		case BM_IMAP_REFRESH_FOLDERS:
		{
			if (TheImapBridge)
				TheImapBridge->SyncNow(mAccount);
			mStatus->SetText("Refreshing" B_UTF8_ELLIPSIS);
			BMessage reload(BM_IMAP_RELOAD_FOLDERS);
			BMessageRunner::StartSending(BMessenger(this), &reload, 2000 * 1000, 1);
			break;
		}
		case BM_IMAP_RELOAD_FOLDERS:
			Populate();
			break;
		default:
			inherited::MessageReceived(msg);
	}
}
