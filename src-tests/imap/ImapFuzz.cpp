/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 *
 * libFuzzer target: the input is what a hostile server sends. The client
 * runs a fixed sequence of commands against it. imap::Error is the expected
 * way to reject bad input; any other exception or a sanitizer report is a bug.
 *   make fuzz && ./ImapFuzz -dict=fuzz.dict fuzz-corpus
 */
#include <stddef.h>
#include <stdint.h>

#include <functional>
#include <string>

#include "ImapConnection.h"
#include "ImapUtil.h"
#include "TestTransports.h"

using namespace imap;

static void
Step(const std::function<void()>& f)
{
	try {
		f();
	} catch (Error&) {
	}
}

extern "C" int
LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
	std::string in((const char*)data, size);

	Step([&] { DecodeMailboxName(in); });
	Step([&] { Base64Decode(in); });
	Step([&] { ParseSequenceSet(in, 100000); });

	MemoryTransport t(in);
	Connection c(t);
	c.SetUnsolicitedHandler([](const Response& r) { Connection::ParseFetch(r); });
	Step([&] { c.ReadGreeting(); });
	Step([&] { c.Capabilities(); });
	Step([&] { c.ListMailboxes(); });
	Step([&] { c.Select("INBOX", false, 1, 1); });
	Step([&] {
		std::vector<uint32_t> vanished;
		c.UidFetch("1:*", "(UID FLAGS RFC822.SIZE BODY.PEEK[])", [](const FetchItem&) {}, 5,
			&vanished);
	});
	Step([&] { c.UidMove("1:3", "Archive"); });
	Step([&] { c.UidExpunge("1:3"); });
	Step([&] { c.UidSearch("ALL"); });
	Step([&] { c.Append("Sent", std::vector<std::string>(1, "\\Seen"), "", "x\r\n"); });
	Step([&] { c.Status("INBOX", "(MESSAGES UIDNEXT)"); });
	Step([&] {
		c.IdleStart();
		c.IdleWait(0);
		c.IdleDone();
	});
	Step([&] { c.Logout(); });
	return 0;
}
