/*
 * Copyright 2026, Thomas Lecomte.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */

#ifndef _BmHtmlBodyView_h
#define _BmHtmlBodyView_h

#include <Messenger.h>
#include <View.h>

#include "BmMailHtml.h"
#include "BmString.h"

class BButton;
class BStringView;
class BmHtmlRenderer;

/*------------------------------------------------------------------------------*\
	BmHtmlBodyView
		-	shows the HTML body of a mail inside the mail view: a bar about
			remote content (only when there is some) above the WebKit renderer
		-	remote content stays blocked unless the user loads it for this
			mail or trusts the sender or its domain (BmRemoteContentAllowlist)
\*------------------------------------------------------------------------------*/
class BmHtmlBodyView : public BView {
	typedef BView inherited;

public:
	// takes ownership of renderer; target receives the renderer's link and
	// context-menu messages
	BmHtmlBodyView(BmHtmlRenderer* renderer, const BMessenger& target);
	~BmHtmlBodyView();

	void ShowHtml(const std::string& html, const mailhtml::InlinePartMap& parts,
		const BmString& sender);
	inline BmHtmlRenderer* Renderer() const { return mRenderer; }
	void SelectAll();

	void AttachedToWindow();
	void FrameResized(float width, float height);
	void MessageReceived(BMessage* msg);

private:
	void Render();
	void UpdateBar();
	void LayoutChildren();

	BmHtmlRenderer* mRenderer;
	BMessenger mTarget;
	// WebKit keeps the policy of a blocked document for all later documents
	// of the same view, so loading remote content takes a fresh view
	bool mRendererRestricted;
	BView* mBar;
	BStringView* mBarText;
	BButton* mLoadButton;
	BButton* mTrustButton;
	BButton* mTrustDomainButton;

	std::string mHtml;
	mailhtml::InlinePartMap mParts;
	BmString mSender;
	bool mAllowRemote;
	BmString mTrustEntry;  // allowlist entry that trusts mSender, or ""
	int mRemoteCount;

	BmHtmlBodyView(const BmHtmlBodyView&);
	BmHtmlBodyView operator=(const BmHtmlBodyView&);
};

#endif
