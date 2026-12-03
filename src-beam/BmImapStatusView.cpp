/*
 * Copyright 2026, Thomas Lecomte.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */

#include <algorithm>
#include <cmath>

#include <ControlLook.h>
#include <InterfaceDefs.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <Window.h>

#include "BmImapStatusView.h"
#include "ImapSession.h"

static const uint32 BM_SPINNER_TICK = 'bmST';
static const bigtime_t kSpinnerInterval = 100 * 1000;
static const int32 kSpinnerFrames = 8;
static const char* const kSeparator = "  \xC2\xB7  ";  // middle dot
static const float kIconGap = 4.0f;
static const float kRightInset = 6.0f;
static const float kLeftInset = 6.0f;
static const float kMenuGap = 12.0f;

BmImapStatusView::BmImapStatusView()
	: BView(BRect(0, 0, 0, 0), "ImapStatusView", B_FOLLOW_NONE, B_WILL_DRAW | B_FRAME_EVENTS),
	  mSpinnerRunner(NULL),
	  mSpinnerFrame(0),
	  mMouseInside(false)
{
	SetViewColor(B_TRANSPARENT_COLOR);
	SetFont(be_plain_font);
}

BmImapStatusView::~BmImapStatusView()
{
	delete mSpinnerRunner;
}

BmImapStatusView::Icon
BmImapStatusView::IconFor(int32 state)
{
	switch (state) {
		case imap::Session::IDLE:
		case imap::Session::WAITING:
			return ICON_OK;
		case imap::Session::CONNECTING:
		case imap::Session::SYNCING:
			return ICON_BUSY;
		case imap::Session::FAILED:
		case imap::Session::AUTH_FAILED:
			return ICON_FAILED;
		default:
			return ICON_OFFLINE;
	}
}

void
BmImapStatusView::SetStatus(const BmString& account, int32 state, const BmString& text)
{
	if (state == imap::Session::STOPPED)
		mEntries.erase(account);
	else {
		Entry& entry = mEntries[account];
		entry.icon = IconFor(state);
		entry.text = text;
	}
	UpdateSpinner();
	BmStatusMenuBar* menuBar = dynamic_cast<BmStatusMenuBar*>(Parent());
	if (menuBar)
		menuBar->PlaceStatusView();
	Invalidate();
	UpdateToolTip();
}

float
BmImapStatusView::PreferredWidth() const
{
	if (mEntries.empty())
		return 0;
	return kLeftInset + EntriesWidth(true) + kRightInset;
}

void
BmImapStatusView::UpdateSpinner()
{
	bool busy = false;
	for (EntryMap::const_iterator it = mEntries.begin(); it != mEntries.end(); ++it) {
		if (it->second.icon == ICON_BUSY)
			busy = true;
	}
	if (busy && !mSpinnerRunner && Window()) {
		BMessage tick(BM_SPINNER_TICK);
		mSpinnerRunner = new BMessageRunner(BMessenger(this), &tick, kSpinnerInterval);
	} else if (!busy && mSpinnerRunner) {
		delete mSpinnerRunner;
		mSpinnerRunner = NULL;
	}
}

float
BmImapStatusView::IconSize() const
{
	font_height fh;
	GetFontHeight(&fh);
	return std::ceil(fh.ascent);
}

float
BmImapStatusView::EntriesWidth(bool withNames) const
{
	float width = 0;
	for (EntryMap::const_iterator it = mEntries.begin(); it != mEntries.end(); ++it) {
		if (it != mEntries.begin())
			width += StringWidth(kSeparator);
		width += IconSize();
		if (withNames)
			width += kIconGap + StringWidth(it->first.String());
	}
	return width;
}

void
BmImapStatusView::AttachedToWindow()
{
	inherited::AttachedToWindow();
	UpdateSpinner();
}

void
BmImapStatusView::FrameResized(float width, float height)
{
	inherited::FrameResized(width, height);
	Invalidate();
}

void
BmImapStatusView::MessageReceived(BMessage* msg)
{
	if (msg->what == BM_SPINNER_TICK) {
		mSpinnerFrame = (mSpinnerFrame + 1) % kSpinnerFrames;
		for (EntryMap::const_iterator it = mEntries.begin(); it != mEntries.end(); ++it) {
			if (it->second.icon == ICON_BUSY)
				Invalidate(it->second.frame);
		}
		return;
	}
	inherited::MessageReceived(msg);
}

void
BmImapStatusView::DrawIcon(Icon icon, BRect rect)
{
	BRect circle = rect.InsetByCopy(1, 1);
	SetPenSize(1.0f);
	switch (icon) {
		case ICON_OK:
			SetHighColor(46, 170, 70);
			FillEllipse(circle);
			SetHighColor(tint_color(HighColor(), B_DARKEN_2_TINT));
			StrokeEllipse(circle);
			break;
		case ICON_OFFLINE:
			SetHighColor(tint_color(ui_color(B_MENU_BACKGROUND_COLOR), B_DARKEN_3_TINT));
			StrokeEllipse(circle);
			break;
		case ICON_FAILED: {
			BRect cross = rect.InsetByCopy(2, 2);
			SetHighColor(210, 40, 40);
			SetPenSize(2.0f);
			StrokeLine(cross.LeftTop(), cross.RightBottom());
			StrokeLine(cross.LeftBottom(), cross.RightTop());
			SetPenSize(1.0f);
			break;
		}
		case ICON_BUSY: {
			SetHighColor(tint_color(ui_color(B_MENU_BACKGROUND_COLOR), B_DARKEN_1_TINT));
			StrokeEllipse(circle);
			SetHighColor(40, 110, 210);
			SetPenSize(2.0f);
			float start = 360.0f - float(mSpinnerFrame) * (360.0f / kSpinnerFrames);
			StrokeArc(circle, start, 120.0f);
			SetPenSize(1.0f);
			break;
		}
	}
}

void
BmImapStatusView::Draw(BRect updateRect)
{
	BRect bounds = Bounds();
	rgb_color background = ui_color(B_MENU_BACKGROUND_COLOR);
	// same calls as BMenuBar::Draw(), on the menu bar's rect, so the
	// gradient and the bevels continue across the view's edges
	BMenuBar* menuBar = dynamic_cast<BMenuBar*>(Parent());
	if (menuBar) {
		background = menuBar->LowColor();
		BRect rect = ConvertFromParent(menuBar->Bounds());
		be_control_look->DrawBorder(this, rect, updateRect, background, B_PLAIN_BORDER, 0,
			BControlLook::B_BOTTOM_BORDER);
		be_control_look->DrawMenuBarBackground(
			this, rect, updateRect, background, 0, menuBar->Borders());
	} else {
		BRect rect = bounds;
		be_control_look->DrawMenuBarBackground(this, rect, updateRect, background);
	}

	if (mEntries.empty())
		return;

	float available = bounds.Width() - kRightInset;
	bool withNames = EntriesWidth(true) <= available;
	float iconSize = IconSize();
	font_height fh;
	GetFontHeight(&fh);
	float baseline = std::floor((bounds.Height() + fh.ascent - fh.descent) / 2);
	float x = bounds.right - kRightInset - EntriesWidth(withNames);

	SetDrawingMode(B_OP_ALPHA);
	SetLowColor(background);
	for (EntryMap::iterator it = mEntries.begin(); it != mEntries.end(); ++it) {
		if (it != mEntries.begin()) {
			SetHighColor(tint_color(ui_color(B_MENU_ITEM_TEXT_COLOR), B_LIGHTEN_1_TINT));
			DrawString(kSeparator, BPoint(x, baseline));
			x += StringWidth(kSeparator);
		}
		Entry& entry = it->second;
		float left = x;
		BRect iconRect(x, baseline - iconSize + 1, x + iconSize - 1, baseline);
		DrawIcon(entry.icon, iconRect);
		x += iconSize;
		if (withNames) {
			x += kIconGap;
			SetHighColor(ui_color(B_MENU_ITEM_TEXT_COLOR));
			DrawString(it->first.String(), BPoint(x, baseline));
			x += StringWidth(it->first.String());
		}
		entry.frame = BRect(left, bounds.top, x, bounds.bottom);
	}
	SetDrawingMode(B_OP_COPY);
}

void
BmImapStatusView::MouseMoved(BPoint point, uint32 transit, const BMessage* dragMessage)
{
	mMousePos = point;
	mMouseInside = transit != B_EXITED_VIEW && transit != B_OUTSIDE_VIEW;
	UpdateToolTip();
	inherited::MouseMoved(point, transit, dragMessage);
}

void
BmImapStatusView::UpdateToolTip()
{
	BmString text;
	if (mMouseInside) {
		for (EntryMap::const_iterator it = mEntries.begin(); it != mEntries.end(); ++it) {
			if (it->second.frame.Contains(mMousePos)) {
				text = it->first + ": " + it->second.text;
				break;
			}
		}
	}
	if (text == mToolTipText)
		return;
	mToolTipText = text;
	SetToolTip(text.Length() ? text.String() : (const char*)NULL);
}

BmStatusMenuBar::BmStatusMenuBar()
	: inherited(),
	  mStatusView(new BmImapStatusView())
{
	AddChild(mStatusView);
}

void
BmStatusMenuBar::PlaceStatusView()
{
	BRect bounds = Bounds();
	float minLeft = bounds.left;
	if (CountItems() > 0)
		minLeft = ItemAt(CountItems() - 1)->Frame().right + kMenuGap;
	float width = std::min(mStatusView->PreferredWidth(), bounds.right - minLeft);
	if (width < 0)
		width = 0;
	mStatusView->MoveTo(bounds.right - width, bounds.top);
	mStatusView->ResizeTo(width, bounds.Height());
}

void
BmStatusMenuBar::AllAttached()
{
	inherited::AllAttached();
	PlaceStatusView();
}

void
BmStatusMenuBar::FrameResized(float width, float height)
{
	inherited::FrameResized(width, height);
	PlaceStatusView();
}
