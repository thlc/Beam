/*
 * Copyright 2026, Thomas Lecomte.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */

#include <Application.h>
#include <Autolock.h>
#include <Locker.h>
#include <image.h>

#include "BmHtmlRendererLoader.h"
#include "BmLogHandler.h"
#include "BmRosterBase.h"

namespace BmHtmlRendererLoader {

static BLocker sLock("HtmlRendererLoader");
static bool sTriedLoading = false;
static bool sInitialized = false;
static image_id sImage = -1;
static init_html_renderer_func sInit = NULL;
static instantiate_html_renderer_func sInstantiate = NULL;
static shutdown_html_renderer_func sShutdown = NULL;

static bool
Load()
{
	BAutolock lock(sLock);
	if (sTriedLoading)
		return sInstantiate != NULL;
	sTriedLoading = true;
	BmString path = BmString(BeamRoster->AppPath()) + "/add-ons/HtmlView";
	sImage = load_add_on(path.String());
	if (sImage < 0) {
		BM_LOGERR(BmString("HTML view unavailable, cannot load <") << path
															   << ">: " << strerror(sImage));
		return false;
	}
	if (get_image_symbol(sImage, "init_html_renderer", B_SYMBOL_TYPE_TEXT, (void**)&sInit) != B_OK
		|| get_image_symbol(
			   sImage, "instantiate_html_renderer", B_SYMBOL_TYPE_TEXT, (void**)&sInstantiate)
			!= B_OK
		|| get_image_symbol(
			   sImage, "shutdown_html_renderer", B_SYMBOL_TYPE_TEXT, (void**)&sShutdown)
			!= B_OK) {
		BM_LOGERR(BmString("HTML view unavailable, <") << path << "> lacks its entry points");
		unload_add_on(sImage);
		sImage = -1;
		sInit = NULL;
		sInstantiate = NULL;
		sShutdown = NULL;
		return false;
	}
	return true;
}

static BmHtmlRenderer*
CreateInAppThread(const BMessenger& target)
{
	if (!Load())
		return NULL;
	BAutolock lock(sLock);
	if (!sInitialized) {
		sInit();
		sInitialized = true;
	}
	return sInstantiate(target);
}

void
HandleCreateRequest(BMessage* request)
{
	BMessenger target;
	request->FindMessenger("target", &target);
	BMessage reply(B_REPLY);
	reply.AddPointer("renderer", CreateInAppThread(target));
	request->SendReply(&reply);
}

BmHtmlRenderer*
Create(const BMessenger& target)
{
	if (find_thread(NULL) == be_app->Thread())
		return CreateInAppThread(target);
	BMessage request(BM_HTML_RENDERER_CREATE);
	request.AddMessenger("target", target);
	BMessage reply;
	BmHtmlRenderer* renderer = NULL;
	if (BMessenger(be_app).SendMessage(&request, &reply) == B_OK)
		reply.FindPointer("renderer", (void**)&renderer);
	return renderer;
}

void
Shutdown()
{
	BAutolock lock(sLock);
	if (sInitialized && sShutdown)
		sShutdown();
	sInitialized = false;
}

}  // namespace BmHtmlRendererLoader
