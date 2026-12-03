/*
 * Copyright 2002-2006, project beam (http://sourceforge.net/projects/beam).
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 *
 * Authors:
 *		Oliver Tappe <beam@hirschkaefer.de>
 */

#ifdef BEAM_FOR_HAIKU
#include <sys/socket.h>
#else
#include <socket.h>
#endif
#include <netdb.h>
#include <unistd.h>
#if defined(BEAM_FOR_BONE) && !defined(BEAM_FOR_HAIKU)
#define GETHOSTNAME_OK 0
#else
#define GETHOSTNAME_OK 1
#endif

#include "BmBasics.h"
#include "BmLogHandler.h"
#include "BmNetUtil.h"
#include "BmRosterBase.h"

/*------------------------------------------------------------------------------*\
	OwnDomain()
		-	tries to find out our own domain
\*------------------------------------------------------------------------------*/
BmString
OwnDomain(BmString fqdn)
{
	if (!fqdn.Length())
		fqdn = BeamRoster->OwnFQDN();
	int32 firstDot = fqdn.FindFirst(".");
	if (firstDot != B_ERROR) {
		if (fqdn.FindFirst(".", firstDot + 1) != B_ERROR)
			return fqdn.Remove(0, firstDot + 1);
		else
			return fqdn;
	} else
		return "";
}
