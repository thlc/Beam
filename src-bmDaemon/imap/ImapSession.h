/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#ifndef _ImapSession_h
#define _ImapSession_h

#include <stdint.h>

#include <atomic>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "ImapConnection.h"
#include "ImapState.h"
#include "ImapStore.h"

namespace imap {

// An opened, authenticated connection together with whatever owns its
// transport.
class Link {
public:
	virtual ~Link() {}
	virtual Connection& Conn() = 0;
};

/*
 * Keeps one account's local mirror in sync with the server: replays the
 * operation queue, synchronizes subscribed mailboxes (QRESYNC fast path or
 * full UID/FLAGS diff) and waits for changes with IDLE. Run() is meant to
 * be executed on a dedicated thread; Wake()/RequestFullSync()/Stop() may
 * be called from any thread.
 */
class Session {
public:
	typedef std::function<std::unique_ptr<Link>()> Connector;

	enum State { OFFLINE, CONNECTING, SYNCING, IDLE, WAITING, FAILED, AUTH_FAILED, STOPPED };

	struct Status {
		Status() : state(OFFLINE), done(0), total(0) {}
		State state;
		std::string message;
		std::string mailbox;  // UTF-8
		uint32_t done;
		uint32_t total;
	};

	struct Config {
		Config()
			: useQresync(true),
			  useIdle(true),
			  idleRefreshSec(25 * 60),
			  fullSyncSec(10 * 60),
			  pollSec(60),
			  maxBackoffSec(300),
			  fetchBatch(50),
			  fetchBatchBytes(16 * 1024 * 1024),
			  idleMailbox("INBOX")
		{
		}
		bool useQresync;
		bool useIdle;
		int idleRefreshSec;
		int fullSyncSec;	// periodic sync of all mailboxes
		int pollSec;		// INBOX poll interval when IDLE is unavailable
		int maxBackoffSec;
		size_t fetchBatch;
		size_t fetchBatchBytes;
		std::string idleMailbox;
	};

	Session(LocalStore& store, StateFile& state, OpQueue& ops, const Connector& connector,
		const Config& config = Config());
	~Session();

	void SetStatusHandler(const std::function<void(const Status&)>& h) { mStatusHandler = h; }
	void SetLogger(const std::function<void(const std::string&)>& l) { mLogger = l; }
	// called on the session thread once an APPEND op has succeeded
	void SetAppendedHandler(const std::function<void(const Op&)>& h) { mAppendedHandler = h; }

	// thread-safe triggers
	void Wake();
	void RequestFullSync();
	void Stop();
	bool IsStopping() const { return mStop; }
	const std::atomic<bool>& StopFlag() const { return mStop; }

	// Blocking main loop, returns after Stop().
	void Run();

	// Building blocks (single thread):
	void Connect();
	void Disconnect();
	bool IsConnected() const { return mLink.get() != NULL; }
	void RunOps();
	void SyncMailboxList();
	void SyncMailbox(const std::string& wireName);
	void FullSync();
	// IDLE (or poll) until something happens or maxMs elapse; returns true
	// if the watched mailbox changed.
	bool WaitForChanges(int maxMs);

	const LocalIndex& Index() const { return mIndex; }
	std::vector<std::string> SyncedMailboxes() const { return mSynced; }
	Connection& Conn();

private:
	void SetStatus(State state, const std::string& message, const std::string& mailbox = "",
		uint32_t done = 0, uint32_t total = 0);
	void Log(const std::string& line);
	void EnsureSelected(const std::string& wireName);
	void ExecOp(const Op& op);
	bool SelectForUidOp(const Op& op);
	void ApplyServerFlags(const std::string& wireName, uint32_t uid, unsigned flags);
	void RemoveLocal(const std::string& wireName, uint32_t uid);
	void QuarantineLocal(const std::string& wireName, uint32_t uid);
	void Download(const std::string& wireName, uint32_t uidValidity,
		const std::vector<std::pair<uint32_t, uint32_t> >& uidsWithSize);
	bool FindByMessageId(const std::string& wireName, const std::string& messageId, uint32_t& uid);
	void RenameIndex(const std::string& oldWire, const std::string& newWire, char delimiter);
	bool SleepInterruptible(int ms);
	const MailboxInfo* FindMailbox(const std::string& wireName) const;

	LocalStore& mStore;
	StateFile& mState;
	OpQueue& mOps;
	Connector mConnector;
	Config mConfig;
	std::unique_ptr<Link> mLink;
	LocalIndex mIndex;
	bool mIndexLoaded;
	std::vector<MailboxInfo> mMailboxes;
	std::vector<std::string> mSynced;
	static const int kMaxOpAttempts = 5;
	static const int kMaxSyncFailures = 3;
	std::map<std::string, int> mSyncFailures;  // session thread only
	std::atomic<bool> mSyncFailuresReset;
	bool mListDirty;

	std::atomic<bool> mStop;
	std::atomic<bool> mWake;
	std::atomic<bool> mFullSyncRequested;
	std::atomic<bool> mMailboxChanged;
	std::mutex mWaitLock;
	std::condition_variable mWaitCond;

	std::function<void(const Status&)> mStatusHandler;
	std::function<void(const std::string&)> mLogger;
	std::function<void(const Op&)> mAppendedHandler;
};

}  // namespace imap

#endif
