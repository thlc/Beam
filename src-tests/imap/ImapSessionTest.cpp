/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 *
 * Live tests of imap::Session against a Dovecot test server with an in-memory
 * LocalStore. Requires IMAP_TEST_HOST; uses the testuser2 account.
 */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <map>
#include <string>
#include <thread>

#include "ImapConnection.h"
#include "ImapSession.h"
#include "ImapState.h"
#include "ImapStore.h"
#include "ImapUtil.h"
#include "TestTransports.h"

using namespace imap;

static int sFailures = 0;
static int sChecks = 0;

#define CHECK(cond)                                                                  \
	do {                                                                             \
		++sChecks;                                                                   \
		if (!(cond)) {                                                               \
			++sFailures;                                                             \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
		}                                                                            \
	} while (0)

static std::string sHost;
static int sPort = 1143;
static const char* kUser = "testuser2";

struct FakeMessage {
	std::string mailbox;
	uint32_t uidValidity;
	uint32_t uid;
	unsigned flags;
	std::string data;
};

class FakeStore : public LocalStore {
public:
	FakeStore() : mNextId(1), mAdds(0) {}

	void Load(LocalIndex& index)
	{
		for (std::map<std::string, FakeMessage>::const_iterator it = mMessages.begin();
			 it != mMessages.end(); ++it) {
			if (!it->second.uid)
				continue;
			LocalMessage m;
			m.uidValidity = it->second.uidValidity;
			m.flags = it->second.flags;
			m.localId = it->first;
			index[it->second.mailbox][it->second.uid] = m;
		}
	}
	void EnsureMailbox(const MailboxInfo& info) { mMailboxes.insert(info.name); }
	void RemoveMailbox(const std::string& wire)
	{
		mMailboxes.erase(wire);
		for (std::map<std::string, FakeMessage>::iterator it = mMessages.begin();
			 it != mMessages.end();) {
			if (it->second.mailbox == wire)
				mMessages.erase(it++);
			else
				++it;
		}
	}
	void RenameMailbox(const std::string& oldWire, const MailboxInfo& renamed)
	{
		mMailboxes.erase(oldWire);
		mMailboxes.insert(renamed.name);
		for (std::map<std::string, FakeMessage>::iterator it = mMessages.begin();
			 it != mMessages.end(); ++it) {
			if (it->second.mailbox == oldWire)
				it->second.mailbox = renamed.name;
		}
	}
	std::string AddMessage(const std::string& wire, uint32_t validity, uint32_t uid, unsigned flags,
		const std::string& data, const std::string&)
	{
		FakeMessage m;
		m.mailbox = wire;
		m.uidValidity = validity;
		m.uid = uid;
		m.flags = flags & FLAGS_MANAGED;
		m.data = data;
		std::string id = "m" + std::to_string(mNextId++);
		mMessages[id] = m;
		++mAdds;
		return id;
	}
	void SetFlags(const LocalMessage& msg, unsigned flags) { mMessages[msg.localId].flags = flags & FLAGS_MANAGED; }
	void RemoveMessage(const LocalMessage& msg) { mMessages.erase(msg.localId); }
	void QuarantineMessage(const std::string&, const LocalMessage& msg)
	{
		mQuarantined.push_back(mMessages[msg.localId]);
		mMessages.erase(msg.localId);
	}
	std::vector<FakeMessage> mQuarantined;
	void Renumber(const LocalMessage& msg, const std::string& wire, uint32_t validity, uint32_t uid)
	{
		FakeMessage& m = mMessages[msg.localId];
		m.mailbox = wire;
		m.uidValidity = validity;
		m.uid = uid;
	}
	void AssignUid(const std::string& id, const std::string& wire, uint32_t validity, uint32_t uid)
	{
		FakeMessage& m = mMessages[id];
		m.mailbox = wire;
		m.uidValidity = validity;
		m.uid = uid;
	}
	bool ReadMessage(const std::string& id, std::string& data)
	{
		if (id == "breaks-connection")
			throw ProtocolError("simulated");
		if (!mMessages.count(id))
			return false;
		data = mMessages[id].data;
		return true;
	}

	// test helpers
	std::string AddLocalOnly(const std::string& data, unsigned flags)
	{
		FakeMessage m;
		m.uidValidity = 0;
		m.uid = 0;
		m.flags = flags;
		m.data = data;
		std::string id = "m" + std::to_string(mNextId++);
		mMessages[id] = m;
		return id;
	}
	size_t Count(const std::string& wire) const
	{
		size_t n = 0;
		for (std::map<std::string, FakeMessage>::const_iterator it = mMessages.begin();
			 it != mMessages.end(); ++it)
			n += it->second.mailbox == wire && it->second.uid ? 1 : 0;
		return n;
	}
	const FakeMessage* BySubject(const std::string& subject) const
	{
		for (std::map<std::string, FakeMessage>::const_iterator it = mMessages.begin();
			 it != mMessages.end(); ++it) {
			if (it->second.data.find("Subject: " + subject + "\r\n") != std::string::npos)
				return &it->second;
		}
		return NULL;
	}
	std::string IdOf(const FakeMessage* m) const
	{
		for (std::map<std::string, FakeMessage>::const_iterator it = mMessages.begin();
			 it != mMessages.end(); ++it)
			if (&it->second == m)
				return it->first;
		return "";
	}

	std::set<std::string> mMailboxes;
	std::map<std::string, FakeMessage> mMessages;
	int mNextId;
	int mAdds;
};

class TestLink : public Link {
public:
	TestLink()
		: mTransport(sHost, sPort),
		  mConn(mTransport)
	{
		mConn.ReadGreeting();
		mConn.Authenticate(kUser, "testpass", "");
	}
	Connection& Conn() { return mConn; }

private:
	PosixTransport mTransport;
	Connection mConn;
};

static std::unique_ptr<Link>
Connect()
{
	return std::unique_ptr<Link>(new TestLink());
}

// independent "other client"
struct Other {
	Other() : t(sHost, sPort), c(t)
	{
		c.ReadGreeting();
		c.Authenticate(kUser, "testpass", "LOGIN");
	}
	~Other() { c.Logout(); }
	uint32_t Count(const std::string& wire) { return (uint32_t)c.Status(wire, "MESSAGES")["MESSAGES"]; }
	uint32_t UidOf(const std::string& wire, const std::string& subject)
	{
		c.Select(wire);
		std::vector<uint32_t> found = c.UidSearch("SUBJECT " + Quote(subject));
		return found.empty() ? 0 : found.back();
	}
	unsigned Flags(const std::string& wire, uint32_t uid)
	{
		c.Select(wire);
		unsigned flags = 0;
		c.UidFetch(std::to_string(uid), "(FLAGS)",
			[&](const FetchItem& item) { flags = FlagsFromNames(item.flags); });
		return flags;
	}
	void Append(const std::string& wire, const std::string& subject)
	{
		c.Append(wire, std::vector<std::string>(), "",
			"Message-ID: <" + subject + "." + std::to_string(time(NULL)) + "@test>\r\nSubject: "
				+ subject + "\r\n\r\nbody\r\n");
	}
	PosixTransport t;
	Connection c;
};

static void
Cleanup()
{
	Other o;
	std::vector<MailboxInfo> boxes = o.c.ListMailboxes();
	for (size_t i = 0; i < boxes.size(); ++i) {
		if (boxes[i].utf8Name.compare(0, 7, "Session") == 0) {
			try {
				o.c.Delete(boxes[i].name);
			} catch (CommandError&) {
			}
		}
	}
	const char* boxesToEmpty[] = {"INBOX", "Drafts", "Trash", "Archive"};
	for (size_t i = 0; i < 4; ++i) {
		o.c.Select(boxesToEmpty[i]);
		std::vector<uint32_t> all = o.c.UidSearch("ALL");
		if (!all.empty()) {
			o.c.UidStore(SequenceSet(all), "+FLAGS.SILENT", std::vector<std::string>(1, "\\Deleted"));
			o.c.UidExpunge(SequenceSet(all));
		}
	}
	o.Append("INBOX", "first");
	o.Append("INBOX", "second");
}

static void
RunScenario(bool qresync)
{
	printf("scenario qresync=%d\n", qresync);
	Cleanup();
	FakeStore store;
	std::string dir = "/tmp/beam-imap-test-" + std::to_string(getpid());
	system(("mkdir -p " + dir).c_str());
	StateFile state(dir + "/state");
	OpQueue ops(dir + "/ops");
	Session::Config cfg;
	cfg.useQresync = qresync;
	cfg.fetchBatch = 1;	 // exercise batching
	Session s(store, state, ops, Connect, cfg);
	std::vector<std::string> log;
	s.SetLogger([&](const std::string& l) { log.push_back(l); });

	s.Connect();
	s.FullSync();
	CHECK(store.Count("INBOX") == 2);
	CHECK(store.mMailboxes.count("Trash") == 1);
	CHECK(store.mAdds == 2);

	// no re-download on second sync
	s.FullSync();
	CHECK(store.mAdds == 2);

	// server-side changes by another client
	{
		Other o;
		o.Append("INBOX", "third");
		uint32_t uid = o.UidOf("INBOX", "first");
		o.c.UidStore(std::to_string(uid), "+FLAGS", std::vector<std::string>(1, "\\Seen"));
		uint32_t second = o.UidOf("INBOX", "second");
		o.c.UidStore(std::to_string(second), "+FLAGS.SILENT", std::vector<std::string>(1, "\\Deleted"));
		o.c.UidExpunge(std::to_string(second));
	}
	s.SyncMailbox("INBOX");
	CHECK(store.Count("INBOX") == 2);
	CHECK(store.BySubject("third") != NULL);
	CHECK(store.BySubject("second") == NULL);
	CHECK(store.BySubject("first") && (store.BySubject("first")->flags & FLAG_SEEN));

	// local flag change pushed to the server
	{
		const FakeMessage* m = store.BySubject("third");
		Op op;
		op.type = Op::FLAGS;
		op.mailbox = "INBOX";
		op.uids.push_back(m->uid);
		op.flags = FLAG_SEEN | FLAG_FLAGGED;
		store.mMessages[store.IdOf(m)].flags = op.flags;
		ops.Enqueue(op);
		s.RunOps();
		Other o;
		CHECK(o.Flags("INBOX", m->uid) == (FLAG_SEEN | FLAG_FLAGGED));
		// unflag again: -FLAGS path
		op.flags = FLAG_SEEN;
		ops.Enqueue(op);
		s.RunOps();
		CHECK(o.Flags("INBOX", m->uid) == FLAG_SEEN);
	}

	// move to Archive keeps the local copy and retags it
	{
		const FakeMessage* m = store.BySubject("first");
		std::string id = store.IdOf(m);
		Op op;
		op.type = Op::MOVE;
		op.mailbox = "INBOX";
		op.target = "Archive";
		op.uids.push_back(m->uid);
		ops.Enqueue(op);
		s.RunOps();
		CHECK(store.mMessages.count(id) == 1);
		CHECK(store.mMessages[id].mailbox == "Archive");
		Other o;
		CHECK(o.UidOf("Archive", "first") == store.mMessages[id].uid);
		CHECK(o.UidOf("INBOX", "first") == 0);
		int adds = store.mAdds;
		s.FullSync();
		CHECK(store.mAdds == adds);	 // no duplicate download
	}

	// APPEND a locally created draft, no duplicate afterwards
	{
		std::string id = store.AddLocalOnly(
			"Message-ID: <draft." + std::to_string(time(NULL)) + "@test>\r\nSubject: my draft\r\n\r\nx\r\n",
			FLAG_DRAFT | FLAG_SEEN);
		Op op;
		op.type = Op::APPEND;
		op.target = "Drafts";
		op.localId = id;
		op.flags = FLAG_DRAFT | FLAG_SEEN;
		op.thenAccount = "source";
		op.thenUid = 9;
		std::vector<Op> appended;
		s.SetAppendedHandler([&](const Op& done) { appended.push_back(done); });
		Op gone = op;
		gone.localId = "no-such-message";
		ops.Enqueue(gone);
		ops.Enqueue(op);
		s.RunOps();
		s.SetAppendedHandler(nullptr);
		CHECK(store.mMessages[id].uid != 0);
		CHECK(appended.size() == 1 && appended[0].localId == id && appended[0].thenUid == 9);
		int adds = store.mAdds;
		s.SyncMailbox("Drafts");
		CHECK(store.mAdds == adds);
		Other o;
		CHECK(o.Count("Drafts") == 1);

		// permanent delete
		Op del;
		del.type = Op::EXPUNGE;
		del.mailbox = "Drafts";
		del.uids.push_back(store.mMessages[id].uid);
		ops.Enqueue(del);
		s.RunOps();
		CHECK(o.Count("Drafts") == 0);
		CHECK(store.mMessages.count(id) == 0);
	}

	// folder management: create, rename (with a message inside), delete
	{
		std::string a = EncodeMailboxName("Session é");
		std::string b = EncodeMailboxName("Session renamed");
		Op op;
		op.type = Op::CREATE;
		op.mailbox = a;
		ops.Enqueue(op);
		s.RunOps();
		CHECK(store.mMailboxes.count(a) == 1);
		{
			Other o;
			o.Append(a, "in folder");
		}
		s.SyncMailbox(a);
		CHECK(store.Count(a) == 1);
		// sibling whose wire name starts with a's: not part of the rename
		std::string sibling = EncodeMailboxName("Session éxtra");
		CHECK(sibling.compare(0, a.size(), a) == 0);
		{
			Other o;
			o.c.Create(sibling);
			o.c.Subscribe(sibling, true);
			o.Append(sibling, "sibling");
		}
		s.FullSync();
		CHECK(store.Count(sibling) == 1);
		Op ren;
		ren.type = Op::RENAME;
		ren.mailbox = a;
		ren.target = b;
		ops.Enqueue(ren);
		s.RunOps();
		CHECK(store.mMailboxes.count(b) == 1 && store.mMailboxes.count(a) == 0);
		CHECK(store.Count(b) == 1);
		int adds = store.mAdds;
		s.FullSync();
		CHECK(store.mAdds == adds);
		CHECK(store.Count(sibling) == 1);
		Op del;
		del.type = Op::DELETE_MAILBOX;
		del.mailbox = b;
		ops.Enqueue(del);
		s.RunOps();
		CHECK(store.mMailboxes.count(b) == 0);
		CHECK(store.Count(b) == 0);
	}

	// moved twice before the first move reached the server: the second op
	// follows the first (INBOX -> Archive -> Trash, INBOX -> Archive -> INBOX)
	{
		const char* finals[] = {"Trash", "INBOX"};
		for (int round = 0; round < 2; ++round) {
			std::string subject = std::string("twice ") + finals[round];
			{
				Other o;
				o.Append("INBOX", subject);
			}
			s.SyncMailbox("INBOX");
			uint32_t uid, validity;
			{
				Other o;
				uid = o.UidOf("INBOX", subject);
				validity = o.c.Select("INBOX").uidValidity;
			}
			Op first;
			first.type = Op::MOVE;
			first.mailbox = "INBOX";
			first.uidValidity = validity;
			first.uids.push_back(uid);
			first.target = "Archive";
			ops.Enqueue(first);
			Op second = first;
			second.target = finals[round];
			ops.Enqueue(second);
			s.RunOps();
			Other o;
			CHECK(o.UidOf(finals[round], subject) != 0);
			CHECK(o.UidOf("Archive", subject) == 0);
			const FakeMessage* m = store.BySubject(subject);
			CHECK(m != NULL && m->mailbox == finals[round] && m->uid == o.UidOf(finals[round], subject));
		}
	}

	// an op that keeps failing with something else than NO/BAD is retried,
	// then dropped, so it cannot block the queue forever
	{
		Op poison;
		poison.type = Op::APPEND;
		poison.target = "INBOX";
		poison.localId = "breaks-connection";
		ops.Enqueue(poison);
		int thrown = 0;
		for (int i = 0; i < 10 && !ops.Empty(); ++i) {
			try {
				s.RunOps();
			} catch (Error&) {
				++thrown;
			}
		}
		CHECK(thrown == 5);
		CHECK(ops.Empty());
	}

	// unsubscribed mailbox: mirror dropped; failing op does not block queue
	{
		Op bad;
		bad.type = Op::MOVE;
		bad.mailbox = "INBOX";
		bad.target = "DoesNotExist";
		bad.uids.push_back(store.BySubject("third")->uid);
		ops.Enqueue(bad);
		// (special-use folders are auto-subscribed by the fixture, use our own)
		std::string box = EncodeMailboxName("Session sub");
		{
			Other o;
			o.c.Create(box);
			o.c.Subscribe(box, true);
			o.Append(box, "in subscribed");
		}
		s.SyncMailboxList();
		CHECK(store.mMailboxes.count(box) == 1);
		Op sub;
		sub.type = Op::UNSUBSCRIBE;
		sub.mailbox = box;
		ops.Enqueue(sub);
		s.RunOps();
		CHECK(ops.Empty());
		CHECK(store.mMailboxes.count(box) == 0);
		sub.type = Op::SUBSCRIBE;
		ops.Enqueue(sub);
		s.RunOps();
		CHECK(store.mMailboxes.count(box) == 1);
		CHECK(store.Count(box) == 1);  // synced right away
	}

	// UIDVALIDITY change: mailbox recreated by another client
	{
		std::string box = EncodeMailboxName("Session validity");
		{
			Other o;
			o.c.Create(box);
			o.c.Subscribe(box, true);
			o.Append(box, "v1");
		}
		s.FullSync();
		CHECK(store.Count(box) == 1);
		uint32_t oldValidity = state.Get(box).uidValidity;
		sleep(1);  // Dovecot derives UIDVALIDITY from the clock
		{
			Other o;
			o.c.Delete(box);
			o.c.Create(box);
			o.c.Subscribe(box, true);
			o.Append(box, "v2");
		}
		// queued before the reset: uid 1 now names "v2", which must survive
		Op stale;
		stale.type = Op::EXPUNGE;
		stale.mailbox = box;
		stale.uidValidity = oldValidity;
		stale.uids.push_back(1);
		ops.Enqueue(stale);
		s.RunOps();
		{
			Other o;
			CHECK(o.Count(box) == 1);
		}
		s.SyncMailbox(box);
		CHECK(state.Get(box).uidValidity != oldValidity);
		CHECK(store.Count(box) == 1);
		CHECK(store.BySubject("v2") != NULL && store.BySubject("v1") == NULL);
		CHECK(store.mQuarantined.size() == 1 && store.mQuarantined[0].uidValidity == oldValidity);
	}

	// IDLE notices a new message
	{
		bool changed = false;
		std::thread other([] {
			usleep(500 * 1000);
			Other o;
			o.Append("INBOX", "pushed");
		});
		changed = s.WaitForChanges(10000);
		other.join();
		CHECK(changed);
		s.SyncMailbox("INBOX");
		CHECK(store.BySubject("pushed") != NULL);
	}

	// Wake interrupts IDLE promptly
	{
		std::thread waker([&] {
			usleep(300 * 1000);
			s.Wake();
		});
		time_t start = time(NULL);
		s.WaitForChanges(20000);
		waker.join();
		CHECK(time(NULL) - start < 3);
	}

	// persistence round trip
	{
		StateFile reloaded(dir + "/state");
		CHECK(reloaded.Load());
		CHECK(reloaded.Get("INBOX").uidValidity == state.Get("INBOX").uidValidity);
		CHECK(!reloaded.Mailboxes().empty());
		Op op;
		op.type = Op::MOVE;
		op.mailbox = "INBOX";
		op.target = "Tab\there";
		op.uids.push_back(3);
		op.uids.push_back(4);
		op.messageId = "<x@y>";
		op.thenAccount = "other\taccount";
		op.thenMailbox = "INBOX";
		op.thenUid = 77;
		op.thenFlags = Op::EXPUNGE_KEEP_LOCAL;
		ops.Enqueue(op);
		OpQueue q2(dir + "/ops");
		CHECK(q2.Load());
		Op back;
		CHECK(q2.Front(back) && back.target == "Tab\there" && back.uids.size() == 2
			  && back.messageId == "<x@y>");
		CHECK(back.thenAccount == "other\taccount" && back.thenMailbox == "INBOX"
			  && back.thenUid == 77 && back.thenFlags == Op::EXPUNGE_KEEP_LOCAL);
		ops.Done(back.id);
	}

	s.Disconnect();
	system(("rm -rf " + dir).c_str());
	if (sFailures) {
		for (size_t i = 0; i < log.size(); ++i)
			fprintf(stderr, "  log: %s\n", log[i].c_str());
	}
}

static void
RunLoopTest()
{
	// Run() on a thread: picks up ops via Wake, stops cleanly
	Cleanup();
	FakeStore store;
	StateFile state("");
	OpQueue ops("");
	Session::Config cfg;
	Session s(store, state, ops, Connect, cfg);
	std::thread runner([&] { s.Run(); });
	for (int i = 0; i < 50 && store.Count("INBOX") < 2; ++i)
		usleep(100 * 1000);
	CHECK(store.Count("INBOX") == 2);
	{
		Other o;
		o.Append("INBOX", "while running");
	}
	for (int i = 0; i < 50 && !store.BySubject("while running"); ++i)
		usleep(100 * 1000);
	CHECK(store.BySubject("while running") != NULL);
	time_t start = time(NULL);
	s.Stop();
	runner.join();
	CHECK(time(NULL) - start < 3);
}

int
main()
{
	const char* host = getenv("IMAP_TEST_HOST");
	if (!host || !*host) {
		printf("IMAP_TEST_HOST not set, session tests skipped\n");
		return 0;
	}
	sHost = host;
	if (getenv("IMAP_TEST_PORT"))
		sPort = atoi(getenv("IMAP_TEST_PORT"));
	try {
		RunScenario(true);
		RunScenario(false);
		RunLoopTest();
	} catch (std::exception& e) {
		++sFailures;
		fprintf(stderr, "aborted: %s\n", e.what());
	}
	printf("%d checks, %d failures\n", sChecks, sFailures);
	return sFailures ? 1 : 0;
}
