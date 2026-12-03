/*
 * Copyright 2026, Thomas Lecomte.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */

#include <Button.h>
#include <File.h>
#include <StringView.h>

#include "BmHtmlBodyView.h"
#include "BmHtmlRenderer.h"
#include "BmHtmlRendererLoader.h"
#include "BmRemoteContentAllowlist.h"

enum {
	BM_HTML_LOAD_REMOTE = 'bmHR',
	BM_HTML_TRUST_SENDER = 'bmHT',
	BM_HTML_TRUST_DOMAIN = 'bmHO',
	BM_HTML_DISTRUST = 'bmHD'
};

static const float kBarInset = 2.0f;
static const float kButtonGap = 4.0f;
// the bar's buttons use a smaller font than its label, to keep the line low
static const float kButtonFontScale = 0.85f;

BmHtmlBodyView::BmHtmlBodyView(BmHtmlRenderer* renderer, const BMessenger& target)
	: inherited(BRect(0, 0, 100, 100), "HtmlBodyView", B_FOLLOW_NONE, B_FRAME_EVENTS),
	  mRenderer(renderer),
	  mTarget(target),
	  mRendererRestricted(false),
	  mAllowRemote(false),
	  mRemoteCount(0)
{
	SetViewUIColor(B_DOCUMENT_BACKGROUND_COLOR);
	mBar = new BView(BRect(0, 0, 100, 20), "RemoteContentBar", B_FOLLOW_NONE, B_WILL_DRAW);
	mBar->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
	mBarText = new BStringView(BRect(0, 0, 10, 10), "text", "");
	mLoadButton = new BButton(
		BRect(0, 0, 10, 10), "load", "Load remote content", new BMessage(BM_HTML_LOAD_REMOTE));
	mTrustButton = new BButton(BRect(0, 0, 10, 10), "trust", "", new BMessage(BM_HTML_TRUST_SENDER));
	mTrustDomainButton = new BButton(
		BRect(0, 0, 10, 10), "trustDomain", "", new BMessage(BM_HTML_TRUST_DOMAIN));
	BFont buttonFont(be_plain_font);
	buttonFont.SetSize(buttonFont.Size() * kButtonFontScale);
	mLoadButton->SetFont(&buttonFont);
	mTrustButton->SetFont(&buttonFont);
	mTrustDomainButton->SetFont(&buttonFont);
	mBar->AddChild(mBarText);
	mBar->AddChild(mLoadButton);
	mBar->AddChild(mTrustButton);
	mBar->AddChild(mTrustDomainButton);
	AddChild(mBar);
	mBar->Hide();
	AddChild(mRenderer->View());
}

BmHtmlBodyView::~BmHtmlBodyView()
{
	delete mRenderer;
}

void
BmHtmlBodyView::AttachedToWindow()
{
	inherited::AttachedToWindow();
	mLoadButton->SetTarget(this);
	mTrustButton->SetTarget(this);
	mTrustDomainButton->SetTarget(this);
	LayoutChildren();
}

void
BmHtmlBodyView::ShowHtml(
	const std::string& html, const mailhtml::InlinePartMap& parts, const BmString& sender)
{
	mHtml = html;
	mParts = parts;
	mSender = sender;
	mSender.ToLower();
	mTrustEntry = BmRemoteContentAllowlist::Match(mSender);
	mAllowRemote = mTrustEntry.Length() > 0;
	Render();
}

// WebKit ignores Select All on a read-only page unless a range is already
// selected, so select the first word of the text with Find first
void
BmHtmlBodyView::SelectAll()
{
	std::string text = mailhtml::ToText(mHtml);
	size_t pos = 0;
	while (pos < text.size()) {
		size_t start = text.find_first_not_of(" \t\r\n", pos);
		if (start == std::string::npos)
			break;
		size_t end = text.find_first_of(" \t\r\n", start);
		if (end == std::string::npos)
			end = text.size();
		// "[alt]" stands for an image and cannot be found in the page
		if (text[start] != '[') {
			mRenderer->Find(text.substr(start, end - start).c_str(), true);
			break;
		}
		pos = end;
	}
	mRenderer->SelectAll();
}

void
BmHtmlBodyView::Render()
{
	if (mAllowRemote && mRendererRestricted) {
		BmHtmlRenderer* fresh = BmHtmlRendererLoader::Create(mTarget);
		if (fresh) {
			delete mRenderer;
			mRenderer = fresh;
			AddChild(mRenderer->View());
			mRendererRestricted = false;
		}
	}
	if (!mAllowRemote)
		mRendererRestricted = true;
	mailhtml::Prepared prepared = mailhtml::Prepare(mHtml, mParts, mAllowRemote);
	mRemoteCount = prepared.remoteCount;
	mRenderer->SetContent(BString(prepared.html.data(), int32(prepared.html.size())));
	UpdateBar();
}

// Hide()/Show() nest, and IsHidden() without argument also reports hidden
// parents: only toggle a view whose own state differs
static void
SetVisible(BView* view, bool visible)
{
	if (view->IsHidden(view) == visible) {
		if (visible)
			view->Show();
		else
			view->Hide();
	}
}

void
BmHtmlBodyView::UpdateBar()
{
	bool trusted = mTrustEntry.Length() > 0;
	BmString domain = BmRemoteContentAllowlist::DomainEntry(mSender);
	bool show = mRemoteCount > 0 && (!mAllowRemote || trusted);
	if (show) {
		BmString text;
		if (trusted) {
			text << "Remote content loaded: " << mTrustEntry << " is trusted.";
			mTrustButton->SetLabel(mTrustEntry == domain
					? (BmString("Stop trusting ") << domain).String()
					: "Stop trusting this sender");
			mTrustButton->SetMessage(new BMessage(BM_HTML_DISTRUST));
		} else {
			text << "Remote content blocked (" << int32(mRemoteCount)
				 << (mRemoteCount == 1 ? " item)." : " items).");
			mTrustButton->SetLabel((BmString("Always load from ") << mSender).String());
			mTrustButton->SetMessage(new BMessage(BM_HTML_TRUST_SENDER));
			mTrustDomainButton->SetLabel((BmString("Always load from ") << domain).String());
		}
		mBarText->SetText(text.String());
		SetVisible(mLoadButton, !trusted);
		SetVisible(mTrustButton, trusted || mSender.Length() > 0);
		SetVisible(mTrustDomainButton, !trusted && domain.Length() > 0);
	}
	SetVisible(mBar, show);
	LayoutChildren();
}

void
BmHtmlBodyView::LayoutChildren()
{
	BRect bounds = Bounds();
	float top = 0;
	if (!mBar->IsHidden(mBar)) {
		float buttonWidth, buttonHeight;
		mLoadButton->GetPreferredSize(&buttonWidth, &buttonHeight);
		float textWidth, textHeight;
		mBarText->GetPreferredSize(&textWidth, &textHeight);
		float barHeight = MAX(buttonHeight, textHeight) + 2 * kBarInset;
		mBar->MoveTo(0, 0);
		mBar->ResizeTo(bounds.Width(), barHeight);
		float x = bounds.Width() - kBarInset;
		BButton* buttons[] = {mTrustDomainButton, mTrustButton, mLoadButton};
		for (int i = 0; i < 3; ++i) {
			if (buttons[i]->IsHidden(buttons[i]))
				continue;
			float w, h;
			buttons[i]->GetPreferredSize(&w, &h);
			x -= w;
			buttons[i]->MoveTo(x, (barHeight - h) / 2);
			buttons[i]->ResizeTo(w, h);
			x -= kButtonGap;
		}
		mBarText->MoveTo(kBarInset * 2, (barHeight - textHeight) / 2);
		mBarText->ResizeTo(MAX(0, x - kBarInset * 2), textHeight);
		top = barHeight + 1;
	}
	BView* view = mRenderer->View();
	view->MoveTo(0, top);
	view->ResizeTo(bounds.Width(), MAX(0, bounds.Height() - top));
}

void
BmHtmlBodyView::FrameResized(float width, float height)
{
	inherited::FrameResized(width, height);
	LayoutChildren();
}

void
BmHtmlBodyView::MessageReceived(BMessage* msg)
{
	switch (msg->what) {
		case BM_HTML_LOAD_REMOTE:
			mAllowRemote = true;
			Render();
			break;
		case BM_HTML_TRUST_SENDER:
		case BM_HTML_TRUST_DOMAIN:
		{
			BmString entry = msg->what == BM_HTML_TRUST_DOMAIN
				? BmRemoteContentAllowlist::DomainEntry(mSender)
				: BmRemoteContentAllowlist::Normalize(mSender);
			if (!entry.Length())
				break;
			BmRemoteContentAllowlist::Add(entry);
			mTrustEntry = entry;
			mAllowRemote = true;
			Render();
			break;
		}
		case BM_HTML_DISTRUST:
			BmRemoteContentAllowlist::Remove(mTrustEntry);
			// a broader entry may still trust the sender
			mTrustEntry = BmRemoteContentAllowlist::Match(mSender);
			mAllowRemote = mTrustEntry.Length() > 0;
			Render();
			break;
		default:
			inherited::MessageReceived(msg);
	}
}
