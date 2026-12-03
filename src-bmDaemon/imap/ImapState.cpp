/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#include "ImapState.h"

#include <stdio.h>
#include <stdlib.h>

#include <fstream>
#include <sstream>

#include "ImapStore.h"
#include "ImapUtil.h"

namespace imap {

// ---------------------------------------------------------------- flags

unsigned
FlagsFromNames(const std::vector<std::string>& names)
{
	unsigned flags = 0;
	for (size_t i = 0; i < names.size(); ++i) {
		std::string f = ToUpper(names[i]);
		if (f == "\\SEEN")
			flags |= FLAG_SEEN;
		else if (f == "\\ANSWERED")
			flags |= FLAG_ANSWERED;
		else if (f == "\\FLAGGED")
			flags |= FLAG_FLAGGED;
		else if (f == "\\DELETED")
			flags |= FLAG_DELETED;
		else if (f == "\\DRAFT")
			flags |= FLAG_DRAFT;
	}
	return flags;
}

std::vector<std::string>
FlagNames(unsigned flags)
{
	std::vector<std::string> out;
	if (flags & FLAG_SEEN)
		out.push_back("\\Seen");
	if (flags & FLAG_ANSWERED)
		out.push_back("\\Answered");
	if (flags & FLAG_FLAGGED)
		out.push_back("\\Flagged");
	if (flags & FLAG_DELETED)
		out.push_back("\\Deleted");
	if (flags & FLAG_DRAFT)
		out.push_back("\\Draft");
	return out;
}

// ---------------------------------------------------------------- escaping

// Fields are tab separated; escape %, tab, CR and LF.
static std::string
Esc(const std::string& s)
{
	std::string out;
	for (size_t i = 0; i < s.size(); ++i) {
		char c = s[i];
		if (c == '%' || c == '\t' || c == '\n' || c == '\r') {
			char buf[4];
			snprintf(buf, sizeof(buf), "%%%02X", (unsigned char)c);
			out += buf;
		} else
			out += c;
	}
	return out;
}

static std::string
Unesc(const std::string& s)
{
	std::string out;
	for (size_t i = 0; i < s.size(); ++i) {
		if (s[i] == '%' && i + 2 < s.size()) {
			out += (char)strtol(s.substr(i + 1, 2).c_str(), NULL, 16);
			i += 2;
		} else
			out += s[i];
	}
	return out;
}

static std::vector<std::string>
Fields(const std::string& line)
{
	std::vector<std::string> out;
	size_t pos = 0;
	for (;;) {
		size_t tab = line.find('\t', pos);
		out.push_back(Unesc(line.substr(pos, tab == std::string::npos ? std::string::npos : tab - pos)));
		if (tab == std::string::npos)
			return out;
		pos = tab + 1;
	}
}

static std::string
UidList(const std::vector<uint32_t>& uids)
{
	return SequenceSet(uids);
}

static void
WriteAtomically(const std::string& path, const std::string& content)
{
	std::string tmp = path + ".tmp";
	{
		std::ofstream out(tmp.c_str(), std::ios::binary | std::ios::trunc);
		if (!out)
			throw Error("cannot write " + tmp);
		out << content;
		out.flush();
		if (!out)
			throw Error("cannot write " + tmp);
	}
	if (rename(tmp.c_str(), path.c_str()) != 0)
		throw Error("cannot replace " + path);
}

// ---------------------------------------------------------------- StateFile

StateFile::StateFile(const std::string& path)
	: mPath(path)
{
}

bool
StateFile::Load()
{
	std::lock_guard<std::mutex> lock(mLock);
	std::ifstream in(mPath.c_str(), std::ios::binary);
	if (!in)
		return false;
	mStates.clear();
	mMailboxes.clear();
	std::string line;
	while (std::getline(in, line)) {
		std::vector<std::string> f = Fields(line);
		if (f[0] == "S" && f.size() >= 5) {
			MailboxState st;
			st.uidValidity = (uint32_t)strtoul(f[2].c_str(), NULL, 10);
			st.highestModSeq = strtoull(f[3].c_str(), NULL, 10);
			st.uidNext = (uint32_t)strtoul(f[4].c_str(), NULL, 10);
			mStates[f[1]] = st;
		} else if (f[0] == "L" && f.size() >= 6) {
			MailboxInfo info;
			info.name = f[1];
			info.utf8Name = DecodeMailboxName(f[1]);
			info.delimiter = f[2].empty() ? 0 : f[2][0];
			info.subscribed = f[3] == "1";
			info.specialUse = f[4];
			std::istringstream flags(f[5]);
			std::string flag;
			while (flags >> flag)
				info.flags.insert(flag);
			mMailboxes.push_back(info);
		}
	}
	return true;
}

void
StateFile::Save()
{
	if (mPath.empty())
		return;
	std::string content = "# Beam IMAP state v1\n";
	{
		std::lock_guard<std::mutex> lock(mLock);
		for (std::map<std::string, MailboxState>::const_iterator it = mStates.begin();
			 it != mStates.end(); ++it) {
			char nums[96];
			snprintf(nums, sizeof(nums), "\t%u\t%llu\t%u\n", it->second.uidValidity,
				(unsigned long long)it->second.highestModSeq, it->second.uidNext);
			content += "S\t" + Esc(it->first) + nums;
		}
		for (size_t i = 0; i < mMailboxes.size(); ++i) {
			const MailboxInfo& info = mMailboxes[i];
			std::string flags;
			for (std::set<std::string>::const_iterator f = info.flags.begin(); f != info.flags.end();
				 ++f)
				flags += (flags.empty() ? "" : " ") + *f;
			content += "L\t" + Esc(info.name) + "\t"
					   + (info.delimiter ? std::string(1, info.delimiter) : std::string()) + "\t"
					   + (info.subscribed ? "1" : "0") + "\t" + Esc(info.specialUse) + "\t"
					   + Esc(flags) + "\n";
		}
	}
	WriteAtomically(mPath, content);
}

MailboxState
StateFile::Get(const std::string& wireName)
{
	std::lock_guard<std::mutex> lock(mLock);
	std::map<std::string, MailboxState>::const_iterator it = mStates.find(wireName);
	return it == mStates.end() ? MailboxState() : it->second;
}

void
StateFile::Set(const std::string& wireName, const MailboxState& state)
{
	std::lock_guard<std::mutex> lock(mLock);
	mStates[wireName] = state;
}

void
StateFile::Forget(const std::string& wireName)
{
	std::lock_guard<std::mutex> lock(mLock);
	mStates.erase(wireName);
}

std::vector<MailboxInfo>
StateFile::Mailboxes()
{
	std::lock_guard<std::mutex> lock(mLock);
	return mMailboxes;
}

void
StateFile::SetMailboxes(const std::vector<MailboxInfo>& boxes)
{
	std::lock_guard<std::mutex> lock(mLock);
	mMailboxes = boxes;
}

// ---------------------------------------------------------------- Op / OpQueue

static const char* const kOpNames[]
	= {"FLAGS", "MOVE", "EXPUNGE", "APPEND", "CREATE", "DELETE", "RENAME", "SUBSCRIBE", "UNSUBSCRIBE"};

std::string
Op::Describe() const
{
	std::string out = kOpNames[type];
	if (!mailbox.empty())
		out += " " + DecodeMailboxName(mailbox);
	if (!uids.empty())
		out += " uid " + UidList(uids);
	if (!target.empty())
		out += " -> " + DecodeMailboxName(target);
	return out;
}

OpQueue::OpQueue(const std::string& path)
	: mPath(path),
	  mNextId(1)
{
}

bool
OpQueue::Load()
{
	std::lock_guard<std::mutex> lock(mLock);
	std::ifstream in(mPath.c_str(), std::ios::binary);
	if (!in)
		return false;
	mOps.clear();
	std::string line;
	while (std::getline(in, line)) {
		std::vector<std::string> f = Fields(line);
		if (f[0] != "O" || f.size() < 10)
			continue;
		Op op;
		op.id = strtoull(f[1].c_str(), NULL, 10);
		int type = atoi(f[2].c_str());
		if (type < Op::FLAGS || type > Op::UNSUBSCRIBE)
			continue;
		op.type = (Op::Type)type;
		op.mailbox = f[3];
		op.target = f[4];
		if (!f[5].empty())
			op.uids = ParseSequenceSet(f[5]);
		op.flags = (unsigned)strtoul(f[6].c_str(), NULL, 10);
		op.localId = f[7];
		op.messageId = f[8];
		op.attempts = atoi(f[9].c_str());
		if (f.size() >= 14) {
			op.thenAccount = f[10];
			op.thenMailbox = f[11];
			op.thenUid = (uint32_t)strtoul(f[12].c_str(), NULL, 10);
			op.thenFlags = (unsigned)strtoul(f[13].c_str(), NULL, 10);
		}
		if (f.size() >= 16) {
			op.uidValidity = (uint32_t)strtoul(f[14].c_str(), NULL, 10);
			op.thenUidValidity = (uint32_t)strtoul(f[15].c_str(), NULL, 10);
		}
		mOps.push_back(op);
		if (op.id >= mNextId)
			mNextId = op.id + 1;
	}
	return true;
}

void
OpQueue::SaveLocked()
{
	if (mPath.empty())
		return;
	std::string content = "# Beam IMAP pending operations v1\n";
	for (size_t i = 0; i < mOps.size(); ++i) {
		const Op& op = mOps[i];
		char head[64];
		snprintf(head, sizeof(head), "O\t%llu\t%d\t", (unsigned long long)op.id, (int)op.type);
		content += head + Esc(op.mailbox) + "\t" + Esc(op.target) + "\t" + UidList(op.uids) + "\t"
				   + std::to_string(op.flags) + "\t" + Esc(op.localId) + "\t" + Esc(op.messageId)
				   + "\t" + std::to_string(op.attempts) + "\t" + Esc(op.thenAccount) + "\t"
				   + Esc(op.thenMailbox) + "\t" + std::to_string(op.thenUid) + "\t"
				   + std::to_string(op.thenFlags) + "\t" + std::to_string(op.uidValidity) + "\t"
				   + std::to_string(op.thenUidValidity) + "\n";
	}
	WriteAtomically(mPath, content);
}

uint64_t
OpQueue::Enqueue(Op op)
{
	std::lock_guard<std::mutex> lock(mLock);
	if (op.type == Op::FLAGS && op.uids.size() == 1) {
		for (std::deque<Op>::iterator it = mOps.begin(); it != mOps.end(); ++it) {
			if (it->type == Op::FLAGS && it->mailbox == op.mailbox && it->uids == op.uids) {
				it->flags = op.flags;
				SaveLocked();
				return it->id;
			}
		}
	}
	op.id = mNextId++;
	mOps.push_back(op);
	SaveLocked();
	return op.id;
}

bool
OpQueue::Front(Op& op)
{
	std::lock_guard<std::mutex> lock(mLock);
	if (mOps.empty())
		return false;
	op = mOps.front();
	return true;
}

void
OpQueue::Done(uint64_t id)
{
	std::lock_guard<std::mutex> lock(mLock);
	for (std::deque<Op>::iterator it = mOps.begin(); it != mOps.end(); ++it) {
		if (it->id == id) {
			mOps.erase(it);
			break;
		}
	}
	SaveLocked();
}

int
OpQueue::CountAttempt(uint64_t id)
{
	std::lock_guard<std::mutex> lock(mLock);
	for (std::deque<Op>::iterator it = mOps.begin(); it != mOps.end(); ++it) {
		if (it->id == id) {
			int attempts = ++it->attempts;
			SaveLocked();
			return attempts;
		}
	}
	return 0;
}

void
OpQueue::Redirect(const std::string& mailbox, uint32_t uidValidity, uint32_t uid,
	const std::string& newMailbox, uint32_t newUidValidity, uint32_t newUid)
{
	std::lock_guard<std::mutex> lock(mLock);
	bool changed = false;
	for (std::deque<Op>::iterator it = mOps.begin(); it != mOps.end(); ++it) {
		if (it->type != Op::APPEND && it->mailbox == mailbox && it->uids.size() == 1
			&& it->uids[0] == uid && (!it->uidValidity || it->uidValidity == uidValidity)) {
			it->mailbox = newMailbox;
			it->uids[0] = newUid;
			it->uidValidity = newUidValidity;
			changed = true;
		}
		if (it->type == Op::APPEND && it->thenMailbox == mailbox && it->thenUid == uid
			&& (!it->thenUidValidity || it->thenUidValidity == uidValidity)) {
			it->thenMailbox = newMailbox;
			it->thenUid = newUid;
			it->thenUidValidity = newUidValidity;
			changed = true;
		}
	}
	if (changed)
		SaveLocked();
}

size_t
OpQueue::Size()
{
	std::lock_guard<std::mutex> lock(mLock);
	return mOps.size();
}

std::vector<Op>
OpQueue::Snapshot()
{
	std::lock_guard<std::mutex> lock(mLock);
	return std::vector<Op>(mOps.begin(), mOps.end());
}

bool
OpQueue::PendingFlags(const std::string& mailbox, uint32_t uid, unsigned& flags)
{
	std::lock_guard<std::mutex> lock(mLock);
	for (std::deque<Op>::const_reverse_iterator it = mOps.rbegin(); it != mOps.rend(); ++it) {
		if (it->type == Op::FLAGS && it->mailbox == mailbox && it->uids.size() == 1
			&& it->uids[0] == uid) {
			flags = it->flags;
			return true;
		}
	}
	return false;
}

}  // namespace imap
