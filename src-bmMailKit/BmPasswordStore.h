/*
 * Copyright 2026, Thomas Lecomte.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */

#ifndef _BmPasswordStore_h
#define _BmPasswordStore_h

#include "BmMailKit.h"

#include <SupportDefs.h>

#include "BmString.h"

/*------------------------------------------------------------------------------*\
	BmPasswordStore
		-	remembered account passwords, kept in the Haiku keystore (master
			keyring) as network password keys named "Beamap/<kind>/<account>"
		-	kind is "imap" or "smtp"
		-	failures are logged; a missing password makes Beamap ask the user
\*------------------------------------------------------------------------------*/
namespace BmPasswordStore {

extern IMPEXPBMMAILKIT const char* const KIND_IMAP;
extern IMPEXPBMMAILKIT const char* const KIND_SMTP;

IMPEXPBMMAILKIT BmString Get(const char* kind, const BmString& account);
IMPEXPBMMAILKIT status_t Set(const char* kind, const BmString& account, const BmString& password);
IMPEXPBMMAILKIT status_t Remove(const char* kind, const BmString& account);

} // namespace BmPasswordStore

#endif
