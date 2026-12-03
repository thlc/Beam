/*
 * Copyright 2026, Thomas Lecomte.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */

#include <cstring>

#include <Key.h>
#include <KeyStore.h>

#include "BmLogHandler.h"
#include "BmPasswordStore.h"

namespace BmPasswordStore {

const char* const KIND_IMAP = "imap";
const char* const KIND_SMTP = "smtp";

static const char* const kPrefix = "Beamap/";

static BmString
Identifier(const char* kind, const BmString& account)
{
	return BmString(kPrefix) << kind << "/" << account;
}

BmString
Get(const char* kind, const BmString& account)
{
	BKeyStore store;
	BPasswordKey key;
	BmString id = Identifier(kind, account);
	status_t err = store.GetKey(B_KEY_TYPE_PASSWORD, id.String(), key);
	if (err != B_OK) {
		if (err != B_ENTRY_NOT_FOUND)
			BM_LOGERR(BmString("Keystore: cannot read <") << id << ">: " << strerror(err));
		return "";
	}
	return key.Password();
}

status_t
Remove(const char* kind, const BmString& account)
{
	BKeyStore store;
	BPasswordKey key;
	BmString id = Identifier(kind, account);
	status_t err = store.GetKey(B_KEY_TYPE_PASSWORD, id.String(), key);
	if (err == B_OK)
		err = store.RemoveKey(key);
	if (err == B_ENTRY_NOT_FOUND)
		return B_OK;
	if (err != B_OK)
		BM_LOGERR(BmString("Keystore: cannot remove <") << id << ">: " << strerror(err));
	return err;
}

status_t
Set(const char* kind, const BmString& account, const BmString& password)
{
	if (Get(kind, account) == password)
		return B_OK;
	Remove(kind, account);
	BKeyStore store;
	BmString id = Identifier(kind, account);
	BPasswordKey key(password.String(), B_KEY_PURPOSE_NETWORK, id.String());
	status_t err = store.AddKey(key);
	if (err != B_OK)
		BM_LOGERR(BmString("Keystore: cannot store <") << id << ">: " << strerror(err));
	return err;
}

} // namespace BmPasswordStore
