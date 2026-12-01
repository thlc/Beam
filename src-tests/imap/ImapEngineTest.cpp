/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 *
 * Tests for the portable IMAP engine (src-bmDaemon/imap). Builds and runs
 * on Linux and Haiku: see Makefile. Live tests run against the Dovecot test
 * fixture (testing/dovecot) if IMAP_TEST_HOST is set.
 */
#include <stdio.h>
#include <stdlib.h>

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

#include "ImapConnection.h"
#include "ImapParser.h"
#include "ImapUtil.h"
#include "TestTransports.h"

using namespace imap;

static int sFailures = 0;
static int sChecks = 0;

#define CHECK(cond)                                                             \
	do {                                                                        \
		++sChecks;                                                              \
		if (!(cond)) {                                                          \
			++sFailures;                                                        \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
		}                                                                       \
	} while (0)

#define CHECK_EQ(a, b)                                                                    \
	do {                                                                                  \
		++sChecks;                                                                        \
		if (!((a) == (b))) {                                                              \
			++sFailures;                                                                  \
			fprintf(stderr, "%s:%d: CHECK_EQ failed: %s != %s\n", __FILE__, __LINE__, #a, #b); \
		}                                                                                 \
	} while (0)

#define CHECK_THROWS(expr, type)        \
	do {                                \
		++sChecks;                      \
		bool thrown = false;            \
		try {                           \
			expr;                       \
		} catch (type&) {               \
			thrown = true;              \
		}                               \
		if (!thrown) {                  \
			++sFailures;                \
			fprintf(stderr, "%s:%d: expected %s from %s\n", __FILE__, __LINE__, #type, #expr); \
		}                               \
	} while (0)

static Response
Parse(const std::string& data)
{
	MemoryTransport t(data);
	Parser p(t);
	return p.ReadResponse();
}

// ---------------------------------------------------------------- unit tests

static void
TestParserBasics()
{
	Response r = Parse("* OK [UIDVALIDITY 3857529045] UIDs valid\r\n");
	CHECK(r.kind == Response::UNTAGGED);
	CHECK_EQ(r.status, "OK");
	CHECK_EQ(r.CodeName(), "UIDVALIDITY");
	CHECK_EQ(r.CodeArgs()[0].AsNumber(), 3857529045ULL);
	CHECK_EQ(r.text, "UIDs valid");

	r = Parse("a1 NO [TRYCREATE] Mailbox doesn't exist: Foo\r\n");
	CHECK(r.kind == Response::TAGGED);
	CHECK_EQ(r.tag, "a1");
	CHECK_EQ(r.status, "NO");
	CHECK_EQ(r.CodeName(), "TRYCREATE");

	r = Parse("* 172 EXISTS\r\n");
	CHECK(r.hasNumber);
	CHECK_EQ(r.number, 172u);
	CHECK_EQ(r.name, "EXISTS");

	r = Parse("+ Ready for literal data\r\n");
	CHECK(r.kind == Response::CONTINUATION);
	CHECK_EQ(r.text, "Ready for literal data");

	r = Parse("* OK [PERMANENTFLAGS (\\Deleted \\Seen \\*)] Limited\r\n");
	CHECK_EQ(r.CodeName(), "PERMANENTFLAGS");
	CHECK_EQ(r.CodeArgs()[0].Size(), 3u);
	CHECK_EQ(r.CodeArgs()[0][2].Str(), "\\*");

	r = Parse("* CAPABILITY IMAP4rev1 LITERAL+ AUTH=PLAIN IDLE\r\n");
	CHECK_EQ(r.name, "CAPABILITY");
	CHECK_EQ(r.args.size(), 4u);

	// text containing brackets and quotes must stay raw
	r = Parse("a2 OK [READ-WRITE] Select \"completed\" (0.001 + [x] secs).\r\n");
	CHECK_EQ(r.CodeName(), "READ-WRITE");
	CHECK_EQ(r.text, "Select \"completed\" (0.001 + [x] secs).");

	// bare LF tolerated
	r = Parse("* 3 EXPUNGE\n");
	CHECK_EQ(r.name, "EXPUNGE");
	CHECK_EQ(r.number, 3u);
}

static void
TestParserList()
{
	Response r = Parse("* LIST (\\HasNoChildren \\Sent) \"/\" Sent\r\n");
	CHECK_EQ(r.name, "LIST");
	CHECK_EQ(r.args[0].Size(), 2u);
	CHECK_EQ(r.args[1].Str(), "/");
	CHECK_EQ(r.args[2].Str(), "Sent");

	r = Parse("* LIST () NIL \"quoted \\\"name\\\" \\\\ x\"\r\n");
	CHECK(r.args[1].IsNil());
	CHECK_EQ(r.args[2].Str(), "quoted \"name\" \\ x");

	r = Parse("* LIST (\\Noselect) \"/\" {9}\r\nlit\r\nname\r\n");
	CHECK_EQ(r.args[2].Str(), "lit\r\nname");

	r = Parse("* LIST (\\HasChildren) \".\" \"Projects\" (\"CHILDINFO\" (\"SUBSCRIBED\"))\r\n");
	CHECK_EQ(r.args.size(), 4u);
	CHECK_EQ(r.args[3][1][0].Str(), "SUBSCRIBED");
}

static void
TestParserFetch()
{
	std::string body = "Subject: hi\r\n\r\nline1\r\n) not a paren\r\n";
	char head[128];
	snprintf(head, sizeof(head), "* 12 FETCH (UID 4827 FLAGS (\\Seen $Label1) MODSEQ (12345) "
		"RFC822.SIZE 44 BODY[] {%zu}\r\n", body.size());
	std::string data = std::string(head) + body + " INTERNALDATE \"17-Jul-1996 02:44:25 -0700\")\r\n";
	Response r = Parse(data);
	CHECK_EQ(r.name, "FETCH");
	CHECK_EQ(r.number, 12u);
	FetchItem item = Connection::ParseFetch(r);
	CHECK_EQ(item.uid, 4827u);
	CHECK(item.hasFlags);
	CHECK(item.HasFlag("\\seen"));
	CHECK(item.HasFlag("$Label1"));
	CHECK_EQ(item.modseq, 12345u);
	CHECK_EQ(item.size, 44u);
	CHECK(item.hasBody);
	CHECK_EQ(item.body, body);
	CHECK_EQ(item.internalDate, "17-Jul-1996 02:44:25 -0700");

	// section spec with a nested list and partial origin, two literals
	r = Parse("* 1 FETCH (BODY[HEADER.FIELDS (SUBJECT FROM)] {5}\r\nab\r\nc BODY[TEXT]<0> {3}\r\nxyz UID 7)\r\n");
	item = Connection::ParseFetch(r);
	CHECK_EQ(item.uid, 7u);
	CHECK_EQ(item.body, "ab\r\nc");
	CHECK(item.items.count("BODY[TEXT]<0>") == 1);
	CHECK_EQ(item.items["BODY[TEXT]<0>"].Str(), "xyz");

	r = Parse("* VANISHED (EARLIER) 300:310,405,411\r\n");
	CHECK_EQ(r.name, "VANISHED");
	CHECK_EQ(ParseSequenceSet(r.args.back().Str()).size(), 13u);

	r = Parse("* ESEARCH (TAG \"A282\") UID MIN 2 COUNT 3\r\n");
	CHECK_EQ(r.name, "ESEARCH");
	CHECK_EQ(r.args[0][1].Str(), "A282");
}

static void
TestParserErrors()
{
	CHECK_THROWS(Parse("* LIST (\\Noselect \"/\" x\r\n"), ProtocolError);
	CHECK_THROWS(Parse("* 1 FETCH (BODY[] {99999999999})\r\n"), ProtocolError);
	CHECK_THROWS(Parse("a1\r\n"), ProtocolError);
	CHECK_THROWS(Parse("* OK [ALERT"), NetworkError);
}

static void
TestUtf7()
{
	CHECK_EQ(EncodeMailboxName("Réunions"), "R&AOk-unions");
	CHECK_EQ(DecodeMailboxName("R&AOk-unions"), "Réunions");
	CHECK_EQ(EncodeMailboxName("A&B"), "A&-B");
	CHECK_EQ(DecodeMailboxName("A&-B"), "A&B");
	CHECK_EQ(EncodeMailboxName("~peter/mail/台北/日本語"), "~peter/mail/&U,BTFw-/&ZeVnLIqe-");
	CHECK_EQ(DecodeMailboxName("~peter/mail/&U,BTFw-/&ZeVnLIqe-"), "~peter/mail/台北/日本語");
	CHECK_EQ(EncodeMailboxName("plain"), "plain");
	std::string emoji = "Fun \xF0\x9F\x98\x80";
	CHECK_EQ(DecodeMailboxName(EncodeMailboxName(emoji)), emoji);
	// raw UTF-8 from a non-compliant server passes through
	CHECK_EQ(DecodeMailboxName("Réunions"), "Réunions");
}

static void
TestUtil()
{
	CHECK_EQ(Base64Encode(std::string("\0user\0pass", 10)), "AHVzZXIAcGFzcw==");
	CHECK_EQ(Base64Decode("AHVzZXIAcGFzcw=="), std::string("\0user\0pass", 10));
	// RFC 2195 example
	CHECK_EQ(HmacMd5Hex("tanstaaftanstaaf", "<1896.697170952@postoffice.reston.mci.net>"),
		"b913a602c7eda7a495b4e6e7334d3890");
	std::vector<uint32_t> uids;
	uids.push_back(5);
	uids.push_back(1);
	uids.push_back(2);
	uids.push_back(3);
	uids.push_back(9);
	uids.push_back(10);
	uids.push_back(3);
	CHECK_EQ(SequenceSet(uids), "1:3,5,9:10");
	CHECK_EQ(ParseSequenceSet("1:3,5,10:9").size(), 6u);
	CHECK_THROWS(ParseSequenceSet("1:*"), ProtocolError);
	CHECK(NeedsLiteral("caf\xC3\xA9"));
	CHECK(!NeedsLiteral("simple name"));
	CHECK_EQ(Quote("a\"b\\c"), "\"a\\\"b\\\\c\"");
}

static void
TestConnectionScripted()
{
	MemoryTransport t("* OK [CAPABILITY IMAP4rev1 SASL-IR AUTH=PLAIN] ready\r\n");
	Connection c(t);
	CHECK(!c.ReadGreeting());
	CHECK(c.HasCapability("sasl-ir"));

	// synchronizing literal: client must wait for "+" before sending data
	t.Feed("+ go ahead\r\nbm1 OK [APPENDUID 38505 3955] APPEND completed\r\n");
	std::vector<std::string> flags(1, "\\Seen");
	AppendUid au = c.Append("Sent", flags, "", "From: x\r\n\r\nbody\r\n");
	CHECK(au.valid);
	CHECK_EQ(au.uid, 3955u);
	CHECK_EQ(t.Output(), "bm1 APPEND \"Sent\" (\\Seen) {17}\r\nFrom: x\r\n\r\nbody\r\n\r\n");

	// mailbox names: UTF-8 is encoded, literal used only when needed
	t.ClearOutput();
	t.Feed("bm2 OK done\r\n");
	c.Create(EncodeMailboxName("Réunions/2026"));
	CHECK_EQ(t.Output(), "bm2 CREATE \"R&AOk-unions/2026\"\r\n");

	// MOVE reports COPYUID in an untagged OK, expunges are unsolicited
	t.ClearOutput();
	int unsolicited = 0;
	c.SetUnsolicitedHandler([&](const Response& r) {
		if (r.name == "EXPUNGE")
			++unsolicited;
	});
	t.Feed("* CAPABILITY IMAP4rev1 MOVE UIDPLUS\r\nbm3 OK\r\n");
	c.RefreshCapabilities();
	t.Feed("* OK [COPYUID 432432 42:43 11:12] moved\r\n* 3 EXPUNGE\r\n* 3 EXPUNGE\r\nbm4 OK done\r\n");
	CopyUid cu = c.UidMove("42:43", "Archive");
	CHECK(cu.valid);
	CHECK_EQ(cu.destUids[1], 12u);
	CHECK_EQ(unsolicited, 2);

	// NO raises CommandError carrying the response code
	t.Feed("bm5 NO [TRYCREATE] no such mailbox\r\n");
	bool caught = false;
	try {
		c.UidCopy("1", "Nope");
	} catch (CommandError& e) {
		caught = e.code == "TRYCREATE";
	}
	CHECK(caught);

	// unexpected BYE outside LOGOUT
	t.Feed("* BYE shutting down\r\n");
	CHECK_THROWS(c.Noop(), ByeError);
}

static void
TestExpungeWithoutUidplus()
{
	MemoryTransport t("* OK [CAPABILITY IMAP4rev1] ready\r\n");
	Connection c(t);
	c.ReadGreeting();

	// 7 was marked \\Deleted by another client: shielded, then restored
	t.ClearOutput();
	t.Feed("* SEARCH 5 7 9\r\nbm1 OK\r\nbm2 OK\r\n* 3 EXPUNGE\r\n* 4 EXPUNGE\r\nbm3 OK\r\nbm4 OK\r\n");
	c.UidExpunge("5,9");
	CHECK_EQ(t.Output(), "bm1 UID SEARCH DELETED\r\n"
		"bm2 UID STORE 7 -FLAGS.SILENT (\\Deleted)\r\n"
		"bm3 EXPUNGE\r\n"
		"bm4 UID STORE 7 +FLAGS.SILENT (\\Deleted)\r\n");

	// only ours deleted: plain EXPUNGE
	t.ClearOutput();
	t.Feed("* SEARCH 5\r\nbm5 OK\r\nbm6 OK\r\n");
	c.UidExpunge("5");
	CHECK_EQ(t.Output(), "bm5 UID SEARCH DELETED\r\nbm6 EXPUNGE\r\n");

	// EXPUNGE refused: the other client's \\Deleted is restored anyway
	t.ClearOutput();
	t.Feed("* SEARCH 5 7\r\nbm7 OK\r\nbm8 OK\r\nbm9 NO [EXPUNGEISSUED] no\r\nbm10 OK\r\n");
	CHECK_THROWS(c.UidExpunge("5"), CommandError);
	CHECK_EQ(t.Output(), "bm7 UID SEARCH DELETED\r\n"
		"bm8 UID STORE 7 -FLAGS.SILENT (\\Deleted)\r\n"
		"bm9 EXPUNGE\r\n"
		"bm10 UID STORE 7 +FLAGS.SILENT (\\Deleted)\r\n");

	// none of ours deleted: no EXPUNGE at all
	t.ClearOutput();
	t.Feed("* SEARCH 7\r\nbm11 OK\r\n");
	c.UidExpunge("5");
	CHECK_EQ(t.Output(), "bm11 UID SEARCH DELETED\r\n");
}

// inputs found by ImapFuzz
static void
TestFuzzRegressions()
{
	MemoryTransport t("* OK ready\r\n* VANISHED\r\nbm1 OK\r\n");
	Connection c(t);
	c.ReadGreeting();
	CHECK_THROWS(c.Select("INBOX"), ProtocolError);

	// numbers beyond 32 bits, ranges overflowing the size check
	CHECK_THROWS(ParseSequenceSet("1:18446744073709551615"), ProtocolError);
	CHECK_THROWS(ParseSequenceSet("4294967296"), ProtocolError);
	CHECK_THROWS(ParseSequenceSet("1:4294967295", 1000), ProtocolError);
	CHECK_EQ(ParseSequenceSet("4294967295").size(), 1u);
}

static void
TestAuthScripted()
{
	MemoryTransport t("* OK [CAPABILITY IMAP4rev1 AUTH=CRAM-MD5 AUTH=PLAIN] ready\r\n"
		"+ PDE4OTYuNjk3MTcwOTUyQHBvc3RvZmZpY2UucmVzdG9uLm1jaS5uZXQ+\r\n"
		"bm1 OK [CAPABILITY IMAP4rev1 IDLE] logged in\r\n");
	Connection c(t);
	c.ReadGreeting();
	c.Authenticate("tim", "tanstaaftanstaaf", "");
	CHECK_EQ(t.Output(), "bm1 AUTHENTICATE CRAM-MD5\r\n"
		"dGltIGI5MTNhNjAyYzdlZGE3YTQ5NWI0ZTZlNzMzNGQzODkw\r\n");
	CHECK(c.HasCapability("IDLE"));

	MemoryTransport t2("* OK [CAPABILITY IMAP4rev1 LOGINDISABLED] ready\r\n");
	Connection c2(t2);
	c2.ReadGreeting();
	CHECK_THROWS(c2.Authenticate("u", "p", "LOGIN"), CommandError);

	// LOGIN quotes credentials with special characters
	MemoryTransport t3("* OK [CAPABILITY IMAP4rev1] ready\r\nbm1 OK\r\n");
	Connection c3(t3);
	c3.ReadGreeting();
	c3.Authenticate("user name", "p\"w\\d", "LOGIN");
	CHECK_EQ(t3.Output(), "bm1 LOGIN \"user name\" \"p\\\"w\\\\d\"\r\n");
}

// ---------------------------------------------------------------- live tests

static std::string sHost;
static int sPort = 1143;

static void
LiveTest()
{
	PosixTransport t(sHost, sPort);
	Connection c(t);
	std::vector<std::string> log;
	c.SetTrafficLogger([&](bool out, const std::string& line) {
		log.push_back((out ? "C: " : "S: ") + line);
	});
	c.ReadGreeting();
	CHECK(c.HasCapability("IMAP4rev1"));
	c.Authenticate("testuser", "testpass", "");
	bool hidden = true;
	for (size_t i = 0; i < log.size(); ++i) {
		if (log[i].find("testpass") != std::string::npos)
			hidden = false;
	}
	CHECK(hidden);
	CHECK(c.HasCapability("IDLE"));
	c.Enable("QRESYNC");
	CHECK(c.IsEnabled("QRESYNC"));

	std::vector<MailboxInfo> boxes = c.ListMailboxes();
	const MailboxInfo* reunions = NULL;
	const MailboxInfo* sent = NULL;
	const MailboxInfo* unsub = NULL;
	for (size_t i = 0; i < boxes.size(); ++i) {
		if (boxes[i].utf8Name == "Réunions")
			reunions = &boxes[i];
		if (boxes[i].specialUse == "\\Sent")
			sent = &boxes[i];
		if (boxes[i].name == "Unsubscribed")
			unsub = &boxes[i];
	}
	CHECK(reunions && reunions->name == "R&AOk-unions" && reunions->subscribed);
	CHECK(sent && sent->name == "Sent");
	CHECK(unsub && !unsub->subscribed);
	CHECK(reunions && reunions->delimiter == '/');

	SelectInfo si = c.Select("INBOX");
	CHECK(si.exists >= 3);
	CHECK(si.uidValidity != 0);
	CHECK(si.highestModSeq != 0);

	int bodies = 0;
	std::string unicodeSubject;
	c.UidFetch("1:*", "(UID FLAGS RFC822.SIZE BODY.PEEK[])", [&](const FetchItem& item) {
		if (item.hasBody) {
			++bodies;
			if (item.body.find("café") != std::string::npos)
				unicodeSubject = "found";
		}
	});
	CHECK(bodies >= 3);
	CHECK_EQ(unicodeSubject, "found");

	// APPEND with an 8-bit literal into Drafts, then MOVE to Trash, then expunge
	std::string msg = "From: t@example.com\r\nSubject: engine test é\r\n\r\nbody\r\n";
	std::vector<std::string> flags(1, "\\Draft");
	AppendUid au = c.Append("Drafts", flags, "", msg);
	CHECK(au.valid);
	c.Select("Drafts");
	std::string fetched;
	c.UidFetch(SequenceSet(std::vector<uint32_t>(1, au.uid)), "(BODY.PEEK[])",
		[&](const FetchItem& item) { fetched = item.body; });
	CHECK_EQ(fetched, msg);
	CopyUid cu = c.UidMove(SequenceSet(std::vector<uint32_t>(1, au.uid)), "Trash");
	CHECK(cu.valid && cu.destUids.size() == 1);
	c.Select("Trash");
	std::vector<std::string> del(1, "\\Deleted");
	c.UidStore(SequenceSet(cu.destUids), "+FLAGS.SILENT", del);
	c.UidExpunge(SequenceSet(cu.destUids));
	CHECK(c.UidSearch("ALL").empty() || std::find(c.UidSearch("ALL").begin(),
		c.UidSearch("ALL").end(), cu.destUids[0]) == c.UidSearch("ALL").end());

	// folder management with a non-ASCII name
	std::string folder = EncodeMailboxName("Test é/Sub");
	c.Create(folder);
	c.Subscribe(folder, true);
	std::map<std::string, uint64_t> st = c.Status(folder, "MESSAGES UIDNEXT");
	CHECK(st.count("MESSAGES") && st["MESSAGES"] == 0);
	std::string renamed = EncodeMailboxName("Test é/Renamed");
	c.Rename(folder, renamed);
	c.Subscribe(renamed, false);
	c.Delete(renamed);
	try {
		c.Delete(EncodeMailboxName("Test é"));	// implicit parent may not exist
	} catch (CommandError&) {
	}

	// IDLE: a second connection appends to INBOX, we must see EXISTS
	c.Select("INBOX");
	uint32_t exists = 0;
	c.SetUnsolicitedHandler([&](const Response& r) {
		if (r.name == "EXISTS")
			exists = r.number;
	});
	c.IdleStart();
	{
		PosixTransport t2(sHost, sPort);
		Connection c2(t2);
		c2.ReadGreeting();
		c2.Authenticate("testuser", "testpass", "LOGIN");
		c2.Append("INBOX", std::vector<std::string>(), "", "Subject: idle test\r\n\r\nx\r\n");
		c2.Logout();
	}
	for (int i = 0; i < 20 && !exists; ++i)
		c.IdleWait(500);
	c.IdleDone();
	CHECK(exists > si.exists);

	c.Logout();
	CHECK(c.IsLoggedOut());
	if (sFailures) {
		for (size_t i = 0; i < log.size(); ++i)
			fprintf(stderr, "%s\n", log[i].c_str());
	}
}

int
main()
{
	TestParserBasics();
	TestParserList();
	TestParserFetch();
	TestParserErrors();
	TestUtf7();
	TestUtil();
	TestConnectionScripted();
	TestAuthScripted();
	TestExpungeWithoutUidplus();
	TestFuzzRegressions();
	const char* host = getenv("IMAP_TEST_HOST");
	if (host && *host) {
		sHost = host;
		if (getenv("IMAP_TEST_PORT"))
			sPort = atoi(getenv("IMAP_TEST_PORT"));
		try {
			LiveTest();
		} catch (std::exception& e) {
			++sFailures;
			fprintf(stderr, "live test aborted: %s\n", e.what());
		}
	} else
		printf("IMAP_TEST_HOST not set, live tests skipped\n");
	printf("%d checks, %d failures\n", sChecks, sFailures);
	return sFailures ? 1 : 0;
}
