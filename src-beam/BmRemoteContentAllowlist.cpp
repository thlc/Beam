/*
 * Copyright 2026, Thomas Lecomte.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */

#include <File.h>

#include <set>

#include "BmLogHandler.h"
#include "BmRemoteContentAllowlist.h"
#include "BmRosterBase.h"

namespace BmRemoteContentAllowlist {

static BmString
FilePath()
{
	return BmString(BeamRoster->SettingsPath()) << "/RemoteContentSenders";
}

static std::set<BmString>
Load()
{
	std::set<BmString> entries;
	BFile file(FilePath().String(), B_READ_ONLY);
	off_t size = 0;
	if (file.InitCheck() != B_OK || file.GetSize(&size) != B_OK || size <= 0 || size > 1 << 20)
		return entries;
	BmString content;
	char* buf = content.LockBuffer(int32(size));
	ssize_t read = file.Read(buf, size_t(size));
	content.UnlockBuffer(read > 0 ? int32(read) : 0);
	int32 start = 0;
	while (start < content.Length()) {
		int32 end = content.FindFirst('\n', start);
		if (end < 0)
			end = content.Length();
		BmString entry = Normalize(BmString(content.String() + start, end - start));
		if (entry.Length())
			entries.insert(entry);
		start = end + 1;
	}
	return entries;
}

static void
Save(const std::set<BmString>& entries)
{
	BmString content;
	for (std::set<BmString>::const_iterator it = entries.begin(); it != entries.end(); ++it)
		content << *it << "\n";
	BFile file(FilePath().String(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
	if (file.InitCheck() != B_OK
		|| file.Write(content.String(), size_t(content.Length())) != content.Length())
		BM_LOGERR(BmString("Could not write <") << FilePath() << ">");
}

BmString
Normalize(const BmString& text)
{
	BmString entry(text);
	entry.Trim();
	entry.ToLower();
	int32 at = -1;
	for (int32 i = 0; i < entry.Length(); ++i) {
		char c = entry[i];
		if (c == ' ' || c == '\t' || (c == '@' && at >= 0))
			return "";
		if (c == '@')
			at = i;
	}
	if (at < 0 || at == entry.Length() - 1)
		return "";
	return entry;
}

std::vector<BmString>
Entries()
{
	std::set<BmString> entries = Load();
	return std::vector<BmString>(entries.begin(), entries.end());
}

void
SetEntries(const std::vector<BmString>& list)
{
	std::set<BmString> entries;
	for (size_t i = 0; i < list.size(); ++i) {
		BmString entry = Normalize(list[i]);
		if (entry.Length())
			entries.insert(entry);
	}
	Save(entries);
}

BmString
DomainEntry(const BmString& addrSpec)
{
	BmString addr = Normalize(addrSpec);
	int32 at = addr.FindFirst('@');
	if (at <= 0)
		return "";
	return BmString(addr.String() + at);
}

BmString
Match(const BmString& addrSpec)
{
	BmString addr = Normalize(addrSpec);
	if (!addr.Length())
		return "";
	std::set<BmString> entries = Load();
	if (entries.count(addr))
		return addr;
	BmString domain = DomainEntry(addr);
	if (domain.Length() && entries.count(domain))
		return domain;
	return "";
}

void
Add(const BmString& entry)
{
	BmString key = Normalize(entry);
	if (!key.Length())
		return;
	std::set<BmString> entries = Load();
	if (entries.insert(key).second)
		Save(entries);
}

void
Remove(const BmString& entry)
{
	std::set<BmString> entries = Load();
	if (entries.erase(Normalize(entry)))
		Save(entries);
}

}  // namespace BmRemoteContentAllowlist
