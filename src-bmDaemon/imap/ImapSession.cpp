/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#include "ImapSession.h"

#include <stdio.h>
#include <time.h>

#include <algorithm>
#include <chrono>

#include "ImapUtil.h"

namespace imap {

static int64_t
NowMs()
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now().time_since_epoch())
		.count();
}

static std::string
Num(uint64_t n)
{
	return std::to_string(n);
}

Session::Session(LocalStore& store, StateFile& state, OpQueue& ops, const Connector& connector,
	const Config& config)
	: mStore(store),
	  mState(state),
	  mOps(ops),
	  mConnector(connector),
	  mConfig(config),
	  mIndexLoaded(false),
	  mSyncFailuresReset(false),
	  mListDirty(true),
	  mStop(false),
	  mWake(false),
	  mFullSyncRequested(false),
	  mMailboxChanged(false)
{
	mMailboxes = mState.Mailboxes();
}

Session::~Session()
{
	Disconnect();
}

void
Session::Log(const std::string& line)
{
	if (mLogger)
		mLogger(line);
}

void
Session::SetStatus(
	State state, const std::string& message, const std::string& mailbox, uint32_t done, uint32_t total)
{
	if (!mStatusHandler)
		return;
	Status s;
	s.state = state;
	s.message = message;
	s.mailbox = mailbox;
	s.done = done;
	s.total = total;
	mStatusHandler(s);
}

void
Session::Wake()
{
	{
		// under the lock: a waiter between its predicate check and its wait
		// would otherwise miss the notification
		std::lock_guard<std::mutex> lock(mWaitLock);
		mWake = true;
	}
	mWaitCond.notify_all();
}

void
Session::RequestFullSync()
{
	mSyncFailuresReset = true;
	mFullSyncRequested = true;
	Wake();
}

void
Session::Stop()
{
	{
		std::lock_guard<std::mutex> lock(mWaitLock);
		mStop = true;
	}
	Wake();
}

bool
Session::SleepInterruptible(int ms)
{
	std::unique_lock<std::mutex> lock(mWaitLock);
	mWaitCond.wait_for(lock, std::chrono::milliseconds(ms), [this] { return mStop || mWake; });
	return mStop;
}

Connection&
Session::Conn()
{
	if (!mLink.get())
		throw NetworkError("not connected");
	return mLink->Conn();
}

const MailboxInfo*
Session::FindMailbox(const std::string& wireName) const
{
	for (size_t i = 0; i < mMailboxes.size(); ++i) {
		if (mMailboxes[i].name == wireName)
			return &mMailboxes[i];
	}
	return NULL;
}

// ---------------------------------------------------------------- connection

void
Session::Connect()
{
	Disconnect();
	SetStatus(CONNECTING, "connecting");
	mLink = mConnector();
	Connection& c = mLink->Conn();
	c.SetUnsolicitedHandler([this](const Response& r) {
		if (r.name == "EXISTS" || r.name == "EXPUNGE" || r.name == "VANISHED" || r.name == "FETCH")
			mMailboxChanged = true;
	});
	if (mConfig.useQresync && c.HasCapability("QRESYNC"))
		c.Enable("QRESYNC");
	else if (c.HasCapability("CONDSTORE"))
		c.Enable("CONDSTORE");
	if (!mIndexLoaded) {
		mIndex.clear();
		mStore.Load(mIndex);
		mIndexLoaded = true;
	}
	mListDirty = true;
	Log("connected");
}

void
Session::Disconnect()
{
	if (!mLink.get())
		return;
	try {
		if (mLink->Conn().IsIdling())
			mLink->Conn().IdleDone();
		mLink->Conn().Logout();
	} catch (Error&) {
	}
	mLink.reset();
}

void
Session::EnsureSelected(const std::string& wireName)
{
	if (Conn().SelectedMailbox() != wireName)
		Conn().Select(wireName);
}

// ---------------------------------------------------------------- mailbox list

void
Session::SyncMailboxList()
{
	std::vector<MailboxInfo> boxes = Conn().ListMailboxes();
	mMailboxes = boxes;
	mState.SetMailboxes(boxes);

	std::vector<std::string> synced;
	for (size_t i = 0; i < boxes.size(); ++i) {
		const MailboxInfo& b = boxes[i];
		if (b.IsSelectable() && (b.subscribed || b.name == "INBOX"))
			synced.push_back(b.name);
	}
	// INBOX first, the rest alphabetically
	std::sort(synced.begin(), synced.end(), [](const std::string& a, const std::string& b) {
		if (a == "INBOX" || b == "INBOX")
			return a == "INBOX" && b != "INBOX";
		return a < b;
	});
	for (size_t i = 0; i < boxes.size(); ++i) {
		if (std::find(synced.begin(), synced.end(), boxes[i].name) != synced.end())
			mStore.EnsureMailbox(boxes[i]);
	}

	// mailboxes no longer on the server (or unsubscribed): drop the mirror
	std::set<std::string> gone;
	for (LocalIndex::const_iterator it = mIndex.begin(); it != mIndex.end(); ++it) {
		if (std::find(synced.begin(), synced.end(), it->first) == synced.end())
			gone.insert(it->first);
	}
	for (size_t i = 0; i < mSynced.size(); ++i) {
		if (std::find(synced.begin(), synced.end(), mSynced[i]) == synced.end())
			gone.insert(mSynced[i]);
	}
	for (std::set<std::string>::const_iterator it = gone.begin(); it != gone.end(); ++it) {
		Log("mailbox " + DecodeMailboxName(*it) + " is gone or unsubscribed, removing local copy");
		mStore.RemoveMailbox(*it);
		mIndex.erase(*it);
		mState.Forget(*it);
	}
	mSynced = synced;
	mState.Save();
	mListDirty = false;
}

// ---------------------------------------------------------------- message sync

void
Session::RemoveLocal(const std::string& wireName, uint32_t uid)
{
	LocalIndex::iterator box = mIndex.find(wireName);
	if (box == mIndex.end())
		return;
	LocalMailbox::iterator it = box->second.find(uid);
	if (it == box->second.end())
		return;
	mStore.RemoveMessage(it->second);
	box->second.erase(it);
}

void
Session::QuarantineLocal(const std::string& wireName, uint32_t uid)
{
	LocalIndex::iterator box = mIndex.find(wireName);
	if (box == mIndex.end())
		return;
	LocalMailbox::iterator it = box->second.find(uid);
	if (it == box->second.end())
		return;
	mStore.QuarantineMessage(wireName, it->second);
	box->second.erase(it);
}

void
Session::ApplyServerFlags(const std::string& wireName, uint32_t uid, unsigned flags)
{
	LocalIndex::iterator box = mIndex.find(wireName);
	if (box == mIndex.end())
		return;
	LocalMailbox::iterator it = box->second.find(uid);
	if (it == box->second.end())
		return;
	unsigned pending;
	if (mOps.PendingFlags(wireName, uid, pending))
		return;	 // local change not pushed yet: it wins
	unsigned canonical = mStore.Canonical(flags);
	if (canonical == it->second.flags)
		return;
	mStore.SetFlags(it->second, flags);
	it->second.flags = canonical;
}

void
Session::Download(const std::string& wireName, uint32_t uidValidity,
	const std::vector<std::pair<uint32_t, uint32_t> >& uidsWithSize)
{
	std::string utf8 = DecodeMailboxName(wireName);
	uint32_t total = (uint32_t)uidsWithSize.size();
	uint32_t done = 0;
	size_t i = 0;
	while (i < uidsWithSize.size() && !mStop) {
		std::vector<uint32_t> batch;
		size_t bytes = 0;
		while (i < uidsWithSize.size() && batch.size() < mConfig.fetchBatch
			   && (batch.empty() || bytes + uidsWithSize[i].second <= mConfig.fetchBatchBytes)) {
			batch.push_back(uidsWithSize[i].first);
			bytes += uidsWithSize[i].second;
			++i;
		}
		SetStatus(SYNCING, "downloading", utf8, done, total);
		Conn().UidFetch(SequenceSet(batch), "(UID FLAGS INTERNALDATE BODY.PEEK[])",
			[&](const FetchItem& item) {
				if (!item.uid || !item.hasBody)
					return;
				LocalMailbox& box = mIndex[wireName];
				if (box.count(item.uid))
					return;
				unsigned flags = FlagsFromNames(item.flags);
				LocalMessage msg;
				msg.uidValidity = uidValidity;
				msg.flags = mStore.Canonical(flags);
				msg.localId = mStore.AddMessage(
					wireName, uidValidity, item.uid, flags, item.body, item.internalDate);
				box[item.uid] = msg;
				++done;
				SetStatus(SYNCING, "downloading", utf8, done, total);
			});
	}
}

void
Session::SyncMailbox(const std::string& wireName)
{
	std::string utf8 = DecodeMailboxName(wireName);
	SetStatus(SYNCING, "synchronizing", utf8);
	MailboxState st = mState.Get(wireName);
	LocalMailbox& local = mIndex[wireName];

	bool qresync = mConfig.useQresync && Conn().IsEnabled("QRESYNC") && st.uidValidity
				   && st.highestModSeq && !local.empty();
	SelectInfo si = qresync ? Conn().Select(wireName, false, st.uidValidity, st.highestModSeq)
							: Conn().Select(wireName);

	if (st.uidValidity && si.uidValidity != st.uidValidity) {
		Log("UIDVALIDITY of " + utf8 + " changed, re-fetching all messages");
		std::vector<uint32_t> uids;
		for (LocalMailbox::const_iterator it = local.begin(); it != local.end(); ++it)
			uids.push_back(it->first);
		for (size_t i = 0; i < uids.size(); ++i)
			QuarantineLocal(wireName, uids[i]);
		qresync = false;
		// from now on the local copies belong to the new UIDVALIDITY: an
		// interrupted download must not quarantine them next time
		MailboxState reset;
		reset.uidValidity = si.uidValidity;
		mState.Set(wireName, reset);
		mState.Save();
		mStore.Commit();
	}
	// messages tagged with another uidvalidity (e.g. restored from backup)
	{
		std::vector<uint32_t> stale;
		for (LocalMailbox::const_iterator it = local.begin(); it != local.end(); ++it) {
			if (it->second.uidValidity && it->second.uidValidity != si.uidValidity)
				stale.push_back(it->first);
		}
		for (size_t i = 0; i < stale.size(); ++i)
			QuarantineLocal(wireName, stale[i]);
	}

	std::vector<std::pair<uint32_t, uint32_t> > toFetch;
	if (qresync && si.uidValidity == st.uidValidity) {
		for (size_t i = 0; i < si.vanished.size(); ++i)
			RemoveLocal(wireName, si.vanished[i]);
		std::set<uint32_t> seen;
		for (size_t i = 0; i < si.changed.size(); ++i) {
			const FetchItem& item = si.changed[i];
			if (!item.uid)
				continue;
			unsigned flags = FlagsFromNames(item.flags);
			if (flags & FLAG_DELETED)
				RemoveLocal(wireName, item.uid);
			else if (local.count(item.uid))
				ApplyServerFlags(wireName, item.uid, flags);
			else
				seen.insert(item.uid);
		}
		if (si.uidNext > st.uidNext && si.exists) {
			Conn().UidFetch(Num(std::max<uint32_t>(st.uidNext, 1)) + ":*", "(UID FLAGS RFC822.SIZE)",
				[&](const FetchItem& item) {
					if (item.uid >= st.uidNext && !local.count(item.uid)
						&& !(FlagsFromNames(item.flags) & FLAG_DELETED)) {
						toFetch.push_back(std::make_pair(item.uid, item.size));
						seen.erase(item.uid);
					}
				});
		}
		// new messages reported only through the QRESYNC change list
		for (std::set<uint32_t>::const_iterator it = seen.begin(); it != seen.end(); ++it)
			toFetch.push_back(std::make_pair(*it, 0u));
	} else {
		std::map<uint32_t, unsigned> server;
		std::map<uint32_t, uint32_t> sizes;
		if (si.exists) {
			Conn().UidFetch("1:*", "(UID FLAGS RFC822.SIZE)", [&](const FetchItem& item) {
				if (!item.uid)
					return;
				server[item.uid] = FlagsFromNames(item.flags);
				sizes[item.uid] = item.size;
			});
		}
		std::vector<uint32_t> vanished;
		for (LocalMailbox::const_iterator it = local.begin(); it != local.end(); ++it) {
			std::map<uint32_t, unsigned>::const_iterator s = server.find(it->first);
			if (s == server.end() || (s->second & FLAG_DELETED))
				vanished.push_back(it->first);
		}
		for (size_t i = 0; i < vanished.size(); ++i)
			RemoveLocal(wireName, vanished[i]);
		for (std::map<uint32_t, unsigned>::const_iterator s = server.begin(); s != server.end(); ++s) {
			if (s->second & FLAG_DELETED)
				continue;
			if (local.count(s->first))
				ApplyServerFlags(wireName, s->first, s->second);
			else
				toFetch.push_back(std::make_pair(s->first, sizes[s->first]));
		}
	}

	std::sort(toFetch.begin(), toFetch.end());
	if (!toFetch.empty())
		Download(wireName, si.uidValidity, toFetch);

	MailboxState newState;
	newState.uidValidity = si.uidValidity;
	newState.highestModSeq = si.noModSeq ? 0 : si.highestModSeq;
	newState.uidNext = si.uidNext;
	if (!newState.uidNext && !local.empty())
		newState.uidNext = local.rbegin()->first + 1;
	mState.Set(wireName, newState);
	mState.Save();
	mStore.Commit();
}

void
Session::FullSync()
{
	if (mSyncFailuresReset.exchange(false))
		mSyncFailures.clear();
	SyncMailboxList();
	for (size_t i = 0; i < mSynced.size() && !mStop; ++i) {
		RunOps();
		const std::string& box = mSynced[i];
		if (mSyncFailures[box] >= kMaxSyncFailures)
			continue;
		try {
			SyncMailbox(box);
			mSyncFailures.erase(box);
		} catch (CommandError& e) {
			Log("sync of " + DecodeMailboxName(box) + " failed: " + e.what());
		} catch (Error& e) {
			// the connection is reset; a mailbox that keeps breaking it is
			// left alone until the next requested full sync
			if (++mSyncFailures[box] >= kMaxSyncFailures)
				Log("skipping " + DecodeMailboxName(box) + " until the next check: " + e.what());
			throw;
		}
	}
}

// ---------------------------------------------------------------- operations

bool
Session::FindByMessageId(const std::string& wireName, const std::string& messageId, uint32_t& uid)
{
	if (messageId.empty())
		return false;
	EnsureSelected(wireName);
	std::vector<uint32_t> found = Conn().UidSearch("HEADER Message-ID " + Quote(messageId));
	if (found.empty())
		return false;
	uid = *std::max_element(found.begin(), found.end());
	return true;
}

void
Session::RenameIndex(const std::string& oldWire, const std::string& newWire, char delimiter)
{
	std::vector<std::string> keys;
	for (LocalIndex::const_iterator it = mIndex.begin(); it != mIndex.end(); ++it) {
		const std::string& k = it->first;
		if (k == oldWire
			|| (delimiter && k.size() > oldWire.size() && k.compare(0, oldWire.size(), oldWire) == 0
				&& k[oldWire.size()] == delimiter))
			keys.push_back(k);
	}
	for (size_t i = 0; i < keys.size(); ++i) {
		std::string renamed = newWire + keys[i].substr(oldWire.size());
		mIndex[renamed] = mIndex[keys[i]];
		mIndex.erase(keys[i]);
		mState.Forget(keys[i]);
	}
}

/*
 * Selects the op's mailbox and tells whether its uids still designate the
 * messages they were taken from: after a UIDVALIDITY change the same uids
 * may name other messages.
 */
bool
Session::SelectForUidOp(const Op& op)
{
	EnsureSelected(op.mailbox);
	uint32_t validity = op.uidValidity;
	if (!validity && !op.uids.empty()) {
		const LocalMailbox& box = mIndex[op.mailbox];
		LocalMailbox::const_iterator it = box.find(op.uids[0]);
		if (it != box.end())
			validity = it->second.uidValidity;
	}
	if (validity && validity == Conn().SelectedUidValidity())
		return true;
	Log("skipped, UIDVALIDITY of " + DecodeMailboxName(op.mailbox) + " changed or unknown: "
		+ op.Describe());
	return false;
}

void
Session::ExecOp(const Op& op)
{
	Connection& c = Conn();
	switch (op.type) {
		case Op::FLAGS:
		{
			if (!SelectForUidOp(op))
				break;
			std::string set = SequenceSet(op.uids);
			std::vector<std::string> add = FlagNames(op.flags & FLAGS_MANAGED);
			std::vector<std::string> remove = FlagNames(~op.flags & FLAGS_MANAGED);
			if (!add.empty())
				c.UidStore(set, "+FLAGS.SILENT", add);
			if (!remove.empty())
				c.UidStore(set, "-FLAGS.SILENT", remove);
			for (size_t i = 0; i < op.uids.size(); ++i) {
				LocalMailbox& box = mIndex[op.mailbox];
				if (box.count(op.uids[i]))
					box[op.uids[i]].flags = mStore.Canonical(op.flags);
			}
			break;
		}
		case Op::MOVE:
		{
			// e.g. moved away and back before the first move was pushed
			if (op.mailbox == op.target)
				break;
			if (!SelectForUidOp(op))
				break;
			LocalMailbox& src = mIndex[op.mailbox];
			std::vector<uint32_t> uids;
			for (size_t i = 0; i < op.uids.size(); ++i) {
				if (src.count(op.uids[i]))
					uids.push_back(op.uids[i]);
			}
			if (uids.empty())
				break;
			CopyUid cu = c.UidMove(SequenceSet(uids), op.target);
			LocalMailbox& dst = mIndex[op.target];
			for (size_t i = 0; i < uids.size(); ++i) {
				LocalMessage msg = src[uids[i]];
				src.erase(uids[i]);
				uint32_t newUid = 0;
				uint32_t validity = cu.uidValidity;
				if (cu.valid) {
					std::vector<uint32_t>::const_iterator pos
						= std::find(cu.sourceUids.begin(), cu.sourceUids.end(), uids[i]);
					if (pos != cu.sourceUids.end())
						newUid = cu.destUids[pos - cu.sourceUids.begin()];
				} else if (uids.size() == 1 && FindByMessageId(op.target, op.messageId, newUid))
					validity = c.Select(op.target).uidValidity;
				if (newUid) {
					mOps.Redirect(op.mailbox, msg.uidValidity, uids[i], op.target, validity, newUid);
					mStore.Renumber(msg, op.target, validity, newUid);
					msg.uidValidity = validity;
					dst[newUid] = msg;
				} else {
					// cannot identify the server copy: let the next sync
					// download it instead of keeping an orphan
					mStore.RemoveMessage(msg);
				}
			}
			break;
		}
		case Op::EXPUNGE:
		{
			if (!SelectForUidOp(op))
				break;
			std::string set = SequenceSet(op.uids);
			c.UidStore(set, "+FLAGS.SILENT", std::vector<std::string>(1, "\\Deleted"));
			c.UidExpunge(set);
			for (size_t i = 0; i < op.uids.size(); ++i) {
				if (op.flags & Op::EXPUNGE_KEEP_LOCAL)
					mIndex[op.mailbox].erase(op.uids[i]);
				else
					RemoveLocal(op.mailbox, op.uids[i]);
			}
			break;
		}
		case Op::APPEND:
		{
			std::string data;
			if (!mStore.ReadMessage(op.localId, data)) {
				Log("APPEND skipped, local message is gone: " + op.localId);
				break;
			}
			AppendUid au;
			try {
				au = c.Append(op.target, FlagNames(op.flags & FLAGS_MANAGED), "", data);
			} catch (CommandError& e) {
				if (e.code != "TRYCREATE")
					throw;
				c.Create(op.target);
				c.Subscribe(op.target, true);
				mListDirty = true;
				au = c.Append(op.target, FlagNames(op.flags & FLAGS_MANAGED), "", data);
			}
			uint32_t uid = au.valid ? au.uid : 0;
			uint32_t validity = au.uidValidity;
			// the message is on the server now: whatever happens next, the
			// APPEND must not be repeated
			if (!uid) {
				try {
					if (FindByMessageId(op.target, op.messageId, uid))
						validity = c.Select(op.target).uidValidity;
				} catch (Error& e) {
					Log("appended, but its uid is unknown: " + std::string(e.what()));
					uid = 0;
				}
			}
			if (uid) {
				mStore.AssignUid(op.localId, op.target, validity, uid);
				LocalMessage msg;
				msg.uidValidity = validity;
				msg.flags = mStore.Canonical(op.flags);
				msg.localId = op.localId;
				mIndex[op.target][uid] = msg;
			}
			if (mAppendedHandler)
				mAppendedHandler(op);
			break;
		}
		case Op::CREATE:
			try {
				c.Create(op.mailbox);
			} catch (CommandError& e) {
				if (e.code != "ALREADYEXISTS")
					throw;
			}
			c.Subscribe(op.mailbox, true);
			mListDirty = true;
			break;
		case Op::DELETE_MAILBOX:
			c.Delete(op.mailbox);
			mStore.RemoveMailbox(op.mailbox);
			mIndex.erase(op.mailbox);
			mState.Forget(op.mailbox);
			mListDirty = true;
			break;
		case Op::RENAME:
		{
			c.Rename(op.mailbox, op.target);
			const MailboxInfo* old = FindMailbox(op.mailbox);
			MailboxInfo info = old ? *old : MailboxInfo();
			info.name = op.target;
			info.utf8Name = DecodeMailboxName(op.target);
			c.Subscribe(op.target, true);
			RenameIndex(op.mailbox, op.target, info.delimiter);
			mStore.RenameMailbox(op.mailbox, info);
			mListDirty = true;
			break;
		}
		case Op::SUBSCRIBE:
		case Op::UNSUBSCRIBE:
			c.Subscribe(op.mailbox, op.type == Op::SUBSCRIBE);
			mListDirty = true;
			break;
	}
}

void
Session::RunOps()
{
	Op op;
	while (!mStop && mOps.Front(op)) {
		SetStatus(SYNCING, op.Describe());
		try {
			ExecOp(op);
			Log("done: " + op.Describe());
			mOps.Done(op.id);
			mStore.Commit();
		} catch (CommandError& e) {
			// the server refused, retrying will not help
			Log("failed: " + op.Describe() + ": " + e.what());
			mOps.Done(op.id);
		} catch (Error& e) {
			// usually the connection: retried after reconnecting, unless this
			// very op keeps breaking it (e.g. a message the server cuts off)
			if (mOps.CountAttempt(op.id) >= kMaxOpAttempts) {
				Log("giving up after " + std::to_string(kMaxOpAttempts)
					+ " attempts: " + op.Describe() + ": " + e.what());
				mOps.Done(op.id);
			}
			throw;
		}
	}
	if (mListDirty && !mStop) {
		SyncMailboxList();
		// mailboxes that just became mirrored (created, subscribed)
		for (size_t i = 0; i < mSynced.size() && !mStop; ++i) {
			if (mState.Get(mSynced[i]).uidValidity)
				continue;
			try {
				SyncMailbox(mSynced[i]);
			} catch (CommandError& e) {
				Log("sync of " + DecodeMailboxName(mSynced[i]) + " failed: " + e.what());
			}
		}
	}
}

// ---------------------------------------------------------------- waiting

bool
Session::WaitForChanges(int maxMs)
{
	Connection& c = Conn();
	mMailboxChanged = false;
	int64_t deadline = NowMs() + maxMs;
	if (mConfig.useIdle && c.HasCapability("IDLE")) {
		EnsureSelected(mConfig.idleMailbox);
		SetStatus(IDLE, "waiting for new mail");
		c.IdleStart();
		int64_t changedAt = 0;
		while (!mStop && !mWake && NowMs() < deadline && c.IsIdling()) {
			c.IdleWait(250);
			if (mMailboxChanged && !changedAt)
				changedAt = NowMs();
			// let bursts (EXISTS + FETCH ...) settle before syncing
			if (changedAt && NowMs() - changedAt > 300)
				break;
		}
		if (c.IsIdling())
			c.IdleDone();
	} else {
		SetStatus(WAITING, "waiting");
		std::unique_lock<std::mutex> lock(mWaitLock);
		mWaitCond.wait_for(lock, std::chrono::milliseconds(std::min(maxMs, mConfig.pollSec * 1000)),
			[this] { return mStop || mWake; });
		lock.unlock();
		if (!mStop && !mWake) {
			EnsureSelected(mConfig.idleMailbox);
			c.Noop();
			mMailboxChanged = true;
		}
	}
	return mMailboxChanged;
}

void
Session::Run()
{
	int backoff = 5;
	while (!mStop) {
		try {
			Connect();
			backoff = 5;
			int64_t lastFull = 0;
			while (!mStop) {
				mWake = false;
				RunOps();
				if (mFullSyncRequested || mListDirty || !lastFull
					|| NowMs() - lastFull >= (int64_t)mConfig.fullSyncSec * 1000) {
					mFullSyncRequested = false;
					FullSync();
					lastFull = NowMs();
				}
				if (mStop || mWake)
					continue;
				int64_t untilFull = (int64_t)mConfig.fullSyncSec * 1000 - (NowMs() - lastFull);
				int wait = (int)std::max<int64_t>(1000, std::min<int64_t>(untilFull,
					(int64_t)mConfig.idleRefreshSec * 1000));
				if (WaitForChanges(wait) && !mStop) {
					RunOps();
					SyncMailbox(mConfig.idleMailbox);
				}
			}
		} catch (AuthError& e) {
			Log(std::string("authentication failed: ") + e.what());
			Disconnect();
			SetStatus(AUTH_FAILED, e.what());
			// wait for the user to fix credentials (Wake) or quit
			while (!mStop && !mWake)
				SleepInterruptible(60 * 1000);
		} catch (Error& e) {
			Log(std::string("connection lost: ") + e.what());
			Disconnect();
			SetStatus(FAILED, e.what());
			mWake = false;
			SleepInterruptible(backoff * 1000);
			backoff = std::min(backoff * 2, mConfig.maxBackoffSec);
		}
	}
	Disconnect();
	SetStatus(STOPPED, "stopped");
}

}  // namespace imap
