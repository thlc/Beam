/*
 * Copyright 2026, Thomas Lecomte.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */

#ifndef _BmHtmlRendererLoader_h
#define _BmHtmlRendererLoader_h

#include "BmHtmlRenderer.h"

/*------------------------------------------------------------------------------*\
	BmHtmlRendererLoader
		-	loads the HtmlView add-on on first use; WebKit stays out of memory
			until a mail is shown as HTML
		-	Create() returns NULL when the add-on (or WebKit) is missing, the
			caller then falls back to plain text
\*------------------------------------------------------------------------------*/
namespace BmHtmlRendererLoader {

enum { BM_HTML_RENDERER_CREATE = 'bmHI' };

// WebKit objects must be created in the application thread: from any other
// thread this asks the application (BM_HTML_RENDERER_CREATE) and waits
BmHtmlRenderer* Create(const BMessenger& target);

// the application's handler for BM_HTML_RENDERER_CREATE
void HandleCreateRequest(BMessage* request);

// at application exit, after all renderers are gone
void Shutdown();

}  // namespace BmHtmlRendererLoader

#endif
