/*
 * Copyright 2026, Thomas Lecomte.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */

#ifndef _BmRemoteContentAllowlist_h
#define _BmRemoteContentAllowlist_h

#include <vector>

#include "BmString.h"

/*------------------------------------------------------------------------------*\
	BmRemoteContentAllowlist
		-	senders whose HTML mails load remote content: an address
			("news@shop.example") or a whole domain ("@shop.example", that
			domain only, not its subdomains); lower case, one per line in
			<settings>/RemoteContentSenders
		-	From is easily forged: this is a convenience, not a security
			boundary
\*------------------------------------------------------------------------------*/
namespace BmRemoteContentAllowlist {

// sorted
std::vector<BmString> Entries();
void SetEntries(const std::vector<BmString>& entries);

// the entry that trusts the given address (the address itself before its
// domain), or "" if none does
BmString Match(const BmString& addrSpec);

// "@domain" of an address, or "" when it has none
BmString DomainEntry(const BmString& addrSpec);

// lower case and trimmed; "" if text is neither an address nor "@domain"
BmString Normalize(const BmString& text);

void Add(const BmString& entry);
void Remove(const BmString& entry);

}  // namespace BmRemoteContentAllowlist

#endif
