/*
 * Copyright 2026, Thomas Lecomte.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */

#include <cstring>

#include <UrlContext.h>
#include <Window.h>
#include <WebPage.h>
#include <WebView.h>
#include <WebViewConstants.h>

#include "BmHtmlRenderer.h"

/*------------------------------------------------------------------------------*\
	BmMailWebView
		-	BWebView that never navigates away from the mail: link clicks are
			swallowed (the hovered link is known from the page's status
			messages) and handed to the target
\*------------------------------------------------------------------------------*/
class BmMailWebView : public BWebView {
	typedef BWebView inherited;

public:
	BmMailWebView(const BMessenger& target);

	void SetContent(const BString& html);

	void AttachedToWindow();
	void KeyDown(const char* bytes, int32 numBytes);
	void MessageReceived(BMessage* msg);
	void MouseDown(BPoint where);
	void MouseUp(BPoint where);

private:
	static bool IsInternalUrl(const BString& url);
	void SendLink(const BString& url);

	BMessenger fTarget;
	BString fContentUrl;
	BString fHoveredLink;
	BString fPressedLink;
};

// without a context WebKit loads nothing from the network, not even content
// the user asked for; one context (cookie jar) is shared by all mail views
static BPrivate::Network::BUrlContext*
SharedContext()
{
	static BPrivate::Network::BUrlContext* context = NULL;
	if (!context) {
		context = new BPrivate::Network::BUrlContext();
		context->AcquireReference();
	}
	return context;
}

BmMailWebView::BmMailWebView(const BMessenger& target)
	: inherited("HtmlMailView", SharedContext()),
	  fTarget(target)
{
}

bool
BmMailWebView::IsInternalUrl(const BString& url)
{
	return url.StartsWith("data:") || url.StartsWith("#") || url.StartsWith("about:");
}

void
BmMailWebView::SetContent(const BString& html)
{
	static const char* const kAlphabet
		= "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	const unsigned char* src = reinterpret_cast<const unsigned char*>(html.String());
	int32 length = html.Length();
	BString url("data:text/html;charset=utf-8;base64,");
	int32 prefixLength = url.Length();
	char* out = url.LockBuffer(prefixLength + (length + 2) / 3 * 4) + prefixLength;
	for (int32 i = 0; i < length; i += 3) {
		uint32 v = uint32(src[i]) << 16;
		if (i + 1 < length)
			v |= uint32(src[i + 1]) << 8;
		if (i + 2 < length)
			v |= src[i + 2];
		*out++ = kAlphabet[(v >> 18) & 63];
		*out++ = kAlphabet[(v >> 12) & 63];
		*out++ = (i + 1 < length) ? kAlphabet[(v >> 6) & 63] : '=';
		*out++ = (i + 2 < length) ? kAlphabet[v & 63] : '=';
	}
	url.UnlockBuffer(prefixLength + (length + 2) / 3 * 4);
	fContentUrl = url;
	fHoveredLink = "";
	LoadURL(fContentUrl.String(), false);
}

void
BmMailWebView::AttachedToWindow()
{
	inherited::AttachedToWindow();
	WebPage()->SetListener(BMessenger(this));
}

void
BmMailWebView::SendLink(const BString& url)
{
	BMessage msg(BM_HTML_LINK_CLICKED);
	msg.AddString("url", url);
	fTarget.SendMessage(&msg);
}

void
BmMailWebView::KeyDown(const char* bytes, int32 numBytes)
{
	// keys the mail view uses for mail navigation and deletion
	if (numBytes == 1 && Parent()) {
		int32 mods = 0;
		if (Window() && Window()->CurrentMessage())
			Window()->CurrentMessage()->FindInt32("modifiers", &mods);
		bool navModifier = (mods & (B_CONTROL_KEY | B_OPTION_KEY | B_SHIFT_KEY)) != 0;
		switch (bytes[0]) {
			case B_DELETE:
				Parent()->KeyDown(bytes, numBytes);
				return;
			case B_PAGE_UP:
			case B_PAGE_DOWN:
			case B_UP_ARROW:
			case B_DOWN_ARROW:
				if (navModifier) {
					Parent()->KeyDown(bytes, numBytes);
					return;
				}
				break;
		}
	}
	inherited::KeyDown(bytes, numBytes);
}

void
BmMailWebView::MessageReceived(BMessage* msg)
{
	switch (msg->what) {
		case SET_STATUS_TEXT:
		{
			const char* text = NULL;
			fHoveredLink = (msg->FindString("text", &text) == B_OK) ? text : "";
			break;
		}
		case NAVIGATION_REQUESTED:
		case NEW_WINDOW_REQUESTED:
		{
			// a navigation that got past MouseDown (keyboard activation):
			// open it outside and put the mail back
			const char* url = NULL;
			if (msg->FindString("url", &url) == B_OK && fContentUrl != url
				&& !IsInternalUrl(url)) {
				SendLink(url);
				LoadURL(fContentUrl.String(), false);
			}
			break;
		}
		case LOAD_NEGOTIATING:
		case LOAD_COMMITTED:
		case LOAD_PROGRESS:
		case LOAD_DOC_COMPLETED:
		case LOAD_DL_COMPLETED:
		case LOAD_FAILED:
		case LOAD_FINISHED:
		case LOAD_STARTED:
		case LOAD_ONLOAD_HANDLE:
		case RESPONSE_RECEIVED:
		case TITLE_CHANGED:
		case UPDATE_HISTORY:
		case UPDATE_NAVIGATION_INTERFACE:
		case ICON_RECEIVED:
		case ICON_CHANGED:
		case MAIN_DOCUMENT_ERROR:
		case ADD_CONSOLE_MESSAGE:
		case NEW_PAGE_CREATED:
		case CLOSE_WINDOW_REQUESTED:
		case SSL_CERT_ERROR:
		case AUTHENTICATION_CHALLENGE:
		case TOOLBARS_VISIBILITY:
		case STATUSBAR_VISIBILITY:
		case MENUBAR_VISIBILITY:
		case SET_RESIZABLE:
		case RESIZING_REQUESTED:
		case SHOW_JS_ALERT:
		case SHOW_JS_CONFIRM:
			break;
		case B_SELECT_ALL:
			// the mail view knows how to make WebKit honour it
			fTarget.SendMessage(msg);
			break;
		default:
			inherited::MessageReceived(msg);
	}
}

void
BmMailWebView::MouseDown(BPoint where)
{
	int32 buttons = 0;
	if (Window() && Window()->CurrentMessage())
		Window()->CurrentMessage()->FindInt32("buttons", &buttons);
	if (buttons & B_SECONDARY_MOUSE_BUTTON) {
		BMessage msg(BM_HTML_CONTEXT_MENU);
		msg.AddPoint("where", ConvertToScreen(where));
		if (fHoveredLink.Length() && !IsInternalUrl(fHoveredLink))
			msg.AddString("url", fHoveredLink);
		fTarget.SendMessage(&msg);
		return;
	}
	if (fHoveredLink.Length() && !IsInternalUrl(fHoveredLink)) {
		fPressedLink = fHoveredLink;
		MakeFocus(true);
		return;
	}
	fPressedLink = "";
	inherited::MouseDown(where);
}

void
BmMailWebView::MouseUp(BPoint where)
{
	if (fPressedLink.Length()) {
		if (fPressedLink == fHoveredLink)
			SendLink(fPressedLink);
		fPressedLink = "";
		return;
	}
	inherited::MouseUp(where);
}

/*------------------------------------------------------------------------------*\
	BmWebKitRenderer
\*------------------------------------------------------------------------------*/
class BmWebKitRenderer : public BmHtmlRenderer {
public:
	BmWebKitRenderer(const BMessenger& target)
		: fView(new BmMailWebView(target))
	{
	}

	~BmWebKitRenderer()
	{
		// WebKit frees the view itself after Shutdown(), as WebPositive's
		// tabs rely on
		fView->RemoveSelf();
		fView->Shutdown();
	}

	BView* View() { return fView; }

	void SetContent(const BString& html) { fView->SetContent(html); }

	void Find(const char* text, bool forward) { fView->FindString(text, forward); }

	void SelectAll()
	{
		BMessage msg(B_SELECT_ALL);
		fView->BWebView::MessageReceived(&msg);
	}

	void Copy()
	{
		BMessage msg(B_COPY);
		fView->MessageReceived(&msg);
	}

	void ScrollPage(bool down)
	{
		if (!fView->Window())
			return;
		char key[2] = {char(down ? B_PAGE_DOWN : B_PAGE_UP), 0};
		BMessage msg(B_KEY_DOWN);
		msg.AddInt64("when", system_time());
		msg.AddInt32("modifiers", 0);
		msg.AddInt32("key", down ? 0x36 : 0x21);
		msg.AddInt32("raw_char", key[0]);
		msg.AddInt8("byte", key[0]);
		msg.AddString("bytes", key);
		fView->Window()->PostMessage(&msg, fView);
	}

private:
	BmMailWebView* fView;
};

extern "C" {

__attribute__((visibility("default"))) void
init_html_renderer()
{
	BWebPage::InitializeOnce();
	BWebPage::SetCacheModel(B_WEBKIT_CACHE_MODEL_DOCUMENT_VIEWER);
}

__attribute__((visibility("default"))) BmHtmlRenderer*
instantiate_html_renderer(const BMessenger& target)
{
	return new BmWebKitRenderer(target);
}

__attribute__((visibility("default"))) void
shutdown_html_renderer()
{
	BWebPage::ShutdownOnce();
}
}
