/*
 * Copyright 2026, Thomas Lecomte.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */

#ifndef _BmHtmlRenderer_h
#define _BmHtmlRenderer_h

#include <Messenger.h>
#include <String.h>
#include <View.h>

/*------------------------------------------------------------------------------*\
	BmHtmlRenderer
		-	interface of the HtmlView add-on (add-ons/HtmlView), which wraps
			the system WebKit; only Haiku types cross the add-on boundary
		-	content is a complete document, already passed through
			mailhtml::Prepare() (Content-Security-Policy in front)
		-	link clicks never navigate: the renderer sends
			BM_HTML_LINK_CLICKED ("url") to its target instead; a secondary
			click sends BM_HTML_CONTEXT_MENU ("where" in screen coordinates,
			"url" when over a link)
\*------------------------------------------------------------------------------*/
enum {
	BM_HTML_LINK_CLICKED = 'bmHL',
	BM_HTML_CONTEXT_MENU = 'bmHM'
};

class BmHtmlRenderer {
public:
	virtual ~BmHtmlRenderer() {}

	// the renderer's view; never delete it: deleting the renderer detaches
	// the view and shuts it down
	virtual BView* View() = 0;
	virtual void SetContent(const BString& html) = 0;
	virtual void Find(const char* text, bool forward) = 0;
	virtual void SelectAll() = 0;
	virtual void Copy() = 0;
	virtual void ScrollPage(bool down) = 0;
};

// exported by the add-on:
//	void init_html_renderer()	once, in the application thread
//	BmHtmlRenderer* instantiate_html_renderer(const BMessenger& target)
//	void shutdown_html_renderer()	at application exit
typedef void (*init_html_renderer_func)();
typedef BmHtmlRenderer* (*instantiate_html_renderer_func)(const BMessenger& target);
typedef void (*shutdown_html_renderer_func)();

#endif
