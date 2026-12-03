/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#include "ImapConnection.h"

#include <stdio.h>
#include <strings.h>

#include <algorithm>

#include "ImapUtil.h"

namespace imap {

// ---------------------------------------------------------------- helpers

static std::string
DumpShort(const Value& v)
{
	if (v.IsString() && v.str.size() > 120) {
		char buf[48];
		snprintf(buf, sizeof(buf), "{%zu bytes}", v.str.size());
		return buf;
	}
	if (!v.IsList())
		return v.Dump();
	std::string out = "(";
	for (size_t i = 0; i < v.list.size(); ++i) {
		if (i)
			out += ' ';
		out += DumpShort(v.list[i]);
	}
	return out + ")";
}

static std::string
NumberString(uint64_t n)
{
	char buf[32];
	snprintf(buf, sizeof(buf), "%llu", (unsigned long long)n);
	return buf;
}

static std::vector<std::string>
FlagList(const Value& v)
{
	std::vector<std::string> out;
	for (size_t i = 0; i < v.Size(); ++i)
		out.push_back(v[i].Str());
	return out;
}

static std::string
JoinFlags(const std::vector<std::string>& flags)
{
	std::string out = "(";
	for (size_t i = 0; i < flags.size(); ++i) {
		if (i)
			out += ' ';
		out += flags[i];
	}
	return out + ")";
}

static bool
IsSpecialUseFlag(const std::string& upper)
{
	return upper == "\\ALL" || upper == "\\ARCHIVE" || upper == "\\DRAFTS" || upper == "\\FLAGGED"
		   || upper == "\\JUNK" || upper == "\\SENT" || upper == "\\TRASH";
}

// ---------------------------------------------------------------- MailboxInfo / FetchItem

bool
MailboxInfo::HasFlag(const char* flag) const
{
	return flags.count(ToUpper(flag)) > 0;
}

bool
MailboxInfo::IsSelectable() const
{
	return !HasFlag("\\Noselect") && !HasFlag("\\NonExistent");
}

bool
FetchItem::HasFlag(const char* flag) const
{
	for (size_t i = 0; i < flags.size(); ++i) {
		if (strcasecmp(flags[i].c_str(), flag) == 0)
			return true;
	}
	return false;
}

// ---------------------------------------------------------------- Command

Command::Command(const std::string& name)
	: mName(name),
	  mSensitive(false)
{
}

void
Command::AppendText(const std::string& s)
{
	if (mSegments.empty() || mSegments.back().literal) {
		Segment seg;
		seg.literal = false;
		mSegments.push_back(seg);
	}
	mSegments.back().data += s;
}

Command&
Command::Atom(const std::string& s)
{
	AppendText(" " + s);
	return *this;
}

Command&
Command::String(const std::string& s)
{
	if (NeedsLiteral(s))
		return Literal(s);
	AppendText(" " + Quote(s));
	return *this;
}

Command&
Command::Mailbox(const std::string& utf8)
{
	return RawMailbox(EncodeMailboxName(utf8));
}

Command&
Command::RawMailbox(const std::string& wireName)
{
	if (strcasecmp(wireName.c_str(), "INBOX") == 0)
		return Atom("INBOX");
	return String(wireName);
}

Command&
Command::Literal(const std::string& data)
{
	AppendText(" ");
	Segment seg;
	seg.literal = true;
	seg.data = data;
	mSegments.push_back(seg);
	return *this;
}

Command&
Command::Sensitive()
{
	mSensitive = true;
	return *this;
}

// ---------------------------------------------------------------- Connection

Connection::Connection(Transport& transport)
	: mTransport(transport),
	  mParser(transport),
	  mCapsKnown(false),
	  mTagCounter(0),
	  mClosed(false),
	  mExpectBye(false),
	  mSelectedUidValidity(0)
{
}

std::string
Connection::NextTag()
{
	char buf[16];
	snprintf(buf, sizeof(buf), "bm%u", ++mTagCounter);
	return buf;
}

void
Connection::Send(const std::string& data, bool log, const std::string& logText)
{
	if (mLogger) {
		if (log) {
			std::string line = data;
			while (!line.empty() && (line[line.size() - 1] == '\n' || line[line.size() - 1] == '\r'))
				line.erase(line.size() - 1);
			mLogger(true, line);
		} else if (!logText.empty())
			mLogger(true, logText);
	}
	mTransport.Write(data.data(), data.size());
}

void
Connection::LogResponse(const Response& r)
{
	if (!mLogger)
		return;
	std::string line;
	if (r.kind == Response::CONTINUATION)
		line = "+ " + r.text;
	else {
		line = r.kind == Response::TAGGED ? r.tag : std::string("*");
		if (r.IsStatus()) {
			line += " " + r.status;
			if (r.code.IsList())
				line += " [" + DumpShort(r.code).substr(1, DumpShort(r.code).size() - 2) + "]";
			line += " " + r.text;
		} else {
			if (r.hasNumber)
				line += " " + NumberString(r.number);
			line += " " + r.name;
			for (size_t i = 0; i < r.args.size(); ++i)
				line += " " + DumpShort(r.args[i]);
		}
	}
	mLogger(false, line);
}

Response
Connection::ReadOne()
{
	Response r = mParser.ReadResponse();
	LogResponse(r);
	if (mProgress)
		mProgress(mParser.BytesRead());
	return r;
}

void
Connection::NoteCapabilities(const Response& r)
{
	std::vector<Value> caps;
	if (r.name == "CAPABILITY")
		caps = r.args;
	else if (r.CodeName() == "CAPABILITY")
		caps = r.CodeArgs();
	else
		return;
	mCaps.clear();
	for (size_t i = 0; i < caps.size(); ++i)
		mCaps.insert(caps[i].Upper());
	mCapsKnown = true;
}

void
Connection::Dispatch(const Response& r, const ResponseHandler& handler)
{
	NoteCapabilities(r);
	if (r.status == "BYE") {
		mClosed = true;
		if (!mExpectBye)
			throw ByeError("server closed connection: " + r.text);
		return;
	}
	if (r.name == "ENABLED") {
		for (size_t i = 0; i < r.args.size(); ++i)
			mEnabled.insert(r.args[i].Upper());
	}
	if (handler)
		handler(r);
	else if (mUnsolicited)
		mUnsolicited(r);
}

bool
Connection::ReadGreeting()
{
	Response r = ReadOne();
	if (r.kind != Response::UNTAGGED || !r.IsStatus())
		throw ProtocolError("unexpected greeting");
	if (r.status == "BYE") {
		mClosed = true;
		throw ByeError("server refused connection: " + r.text);
	}
	NoteCapabilities(r);
	return r.status == "PREAUTH";
}

const std::set<std::string>&
Connection::Capabilities()
{
	if (!mCapsKnown)
		RefreshCapabilities();
	return mCaps;
}

bool
Connection::HasCapability(const std::string& cap)
{
	return Capabilities().count(ToUpper(cap)) > 0;
}

std::vector<std::string>
Connection::AuthMechanisms()
{
	std::vector<std::string> out;
	const std::set<std::string>& caps = Capabilities();
	for (std::set<std::string>::const_iterator it = caps.begin(); it != caps.end(); ++it) {
		if (it->compare(0, 5, "AUTH=") == 0)
			out.push_back(it->substr(5));
	}
	return out;
}

void
Connection::RefreshCapabilities()
{
	mCapsKnown = false;
	Execute(Command("CAPABILITY"));
	if (!mCapsKnown)
		throw ProtocolError("server did not report capabilities");
}

Response
Connection::Execute(const Command& cmd, const ResponseHandler& handler, bool allowFailure)
{
	if (mClosed)
		throw NetworkError("connection is closed");
	const std::string tag = NextTag();
	std::string line = tag + " " + cmd.Name();
	std::string logLine = line + (cmd.IsSensitive() ? " <hidden>" : "");
	const std::vector<Command::Segment>& segs = cmd.Segments();
	// Capabilities are not fetched here: CAPABILITY itself goes through Execute.
	bool literalPlus = mCapsKnown && mCaps.count("LITERAL+");
	bool literalMinus = mCapsKnown && mCaps.count("LITERAL-");

	for (size_t i = 0; i < segs.size(); ++i) {
		if (!segs[i].literal) {
			line += segs[i].data;
			if (!cmd.IsSensitive())
				logLine += segs[i].data;
			continue;
		}
		const std::string& data = segs[i].data;
		bool nonSync = literalPlus || (literalMinus && data.size() <= 4096);
		std::string marker = "{" + NumberString(data.size()) + (nonSync ? "+" : "") + "}";
		line += marker + "\r\n";
		if (!cmd.IsSensitive())
			logLine += marker;
		Send(line, false, logLine);
		line.clear();
		logLine.clear();
		if (!nonSync) {
			for (;;) {
				Response r = ReadOne();
				if (r.kind == Response::CONTINUATION)
					break;
				if (r.kind == Response::TAGGED && r.tag == tag) {
					NoteCapabilities(r);
					if (!allowFailure)
						throw CommandError(r.status, r.CodeName(), r.text, cmd.Name());
					return r;
				}
				Dispatch(r, handler);
			}
		}
		Send(data, false,
			cmd.IsSensitive() ? std::string() : "<" + NumberString(data.size()) + " bytes>");
	}
	Send(line + "\r\n", false, logLine.empty() && line.empty() ? std::string() : logLine);

	for (;;) {
		Response r = ReadOne();
		if (r.kind == Response::TAGGED) {
			if (r.tag != tag)
				throw ProtocolError("unexpected tag " + r.tag + " (expected " + tag + ")");
			NoteCapabilities(r);
			if (!r.IsOk() && !allowFailure)
				throw CommandError(r.status, r.CodeName(), r.text, cmd.Name());
			return r;
		}
		if (r.kind == Response::CONTINUATION)
			throw ProtocolError("unexpected continuation request: " + r.text);
		Dispatch(r, handler);
	}
}

void
Connection::StartTls()
{
	Execute(Command("STARTTLS"));
	if (mParser.HasBufferedData())
		throw ProtocolError("unencrypted data received after STARTTLS");
	mParser.Reset();
	mTransport.StartTls();
	// RFC 3501 6.2.1: capabilities must be re-read after STARTTLS.
	mCapsKnown = false;
	mCaps.clear();
}

void
Connection::AuthenticateCramMd5(const std::string& user, const std::string& password)
{
	const std::string tag = NextTag();
	Send(tag + " AUTHENTICATE CRAM-MD5\r\n", true);
	for (;;) {
		Response r = ReadOne();
		if (r.kind == Response::CONTINUATION) {
			std::string challenge = Base64Decode(r.text);
			std::string answer = Base64Encode(user + " " + HmacMd5Hex(password, challenge));
			Send(answer + "\r\n", false, "<credentials>");
			continue;
		}
		if (r.kind == Response::TAGGED && r.tag == tag) {
			NoteCapabilities(r);
			if (!r.IsOk())
				throw CommandError(r.status, r.CodeName(), r.text, "AUTHENTICATE");
			return;
		}
		Dispatch(r, ResponseHandler());
	}
}

void
Connection::Authenticate(
	const std::string& user, const std::string& password, const std::string& mechanismIn)
{
	std::vector<std::string> mechs = AuthMechanisms();
	bool loginDisabled = HasCapability("LOGINDISABLED");
	std::string mechanism = ToUpper(mechanismIn);
	if (mechanism.empty() || mechanism == "<AUTO>") {
		if (std::find(mechs.begin(), mechs.end(), "CRAM-MD5") != mechs.end())
			mechanism = "CRAM-MD5";
		else if (std::find(mechs.begin(), mechs.end(), "PLAIN") != mechs.end())
			mechanism = "PLAIN";
		else
			mechanism = "LOGIN";
	}
	bool wasKnown = mCapsKnown;
	mCapsKnown = false;

	if (mechanism == "CRAM-MD5")
		AuthenticateCramMd5(user, password);
	else if (mechanism == "PLAIN") {
		std::string token = Base64Encode(std::string() + '\0' + user + '\0' + password);
		if (wasKnown && mCaps.count("SASL-IR"))
			Execute(Command("AUTHENTICATE").Atom("PLAIN").Atom(token).Sensitive());
		else {
			const std::string tag = NextTag();
			Send(tag + " AUTHENTICATE PLAIN\r\n", true);
			for (;;) {
				Response r = ReadOne();
				if (r.kind == Response::CONTINUATION) {
					Send(token + "\r\n", false, "<credentials>");
					continue;
				}
				if (r.kind == Response::TAGGED && r.tag == tag) {
					NoteCapabilities(r);
					if (!r.IsOk())
						throw CommandError(r.status, r.CodeName(), r.text, "AUTHENTICATE");
					break;
				}
				Dispatch(r, ResponseHandler());
			}
		}
	} else if (mechanism == "LOGIN") {
		if (loginDisabled)
			throw CommandError("NO", "PRIVACYREQUIRED", "server disables LOGIN on this connection",
				"LOGIN");
		Execute(Command("LOGIN").String(user).String(password).Sensitive());
	} else
		throw Error("unsupported authentication mechanism " + mechanism);
	// mCapsKnown was set again if the server sent [CAPABILITY ...] on success.
}

void
Connection::Logout()
{
	if (mClosed)
		return;
	mExpectBye = true;
	try {
		Execute(Command("LOGOUT"), ResponseHandler(), true);
	} catch (NetworkError&) {
	}
	mClosed = true;
	mTransport.Close();
}

// ---------------------------------------------------------------- typed helpers

std::vector<MailboxInfo>
Connection::ListMailboxes()
{
	std::vector<MailboxInfo> out;
	std::map<std::string, size_t> index;
	bool extended = HasCapability("LIST-EXTENDED");
	bool specialUse = HasCapability("SPECIAL-USE");

	ResponseHandler onList = [&](const Response& r) {
		if (r.name != "LIST" && r.name != "LSUB") {
			if (mUnsolicited)
				mUnsolicited(r);
			return;
		}
		if (r.args.size() < 3 || !r.args[0].IsList())
			throw ProtocolError("malformed " + r.name + " response");
		std::string name = r.args[2].Str();
		if (strcasecmp(name.c_str(), "INBOX") == 0)
			name = "INBOX";
		if (r.name == "LSUB") {
			std::map<std::string, size_t>::iterator it = index.find(name);
			if (it != index.end())
				out[it->second].subscribed = true;
			return;
		}
		MailboxInfo info;
		info.name = name;
		info.utf8Name = DecodeMailboxName(name);
		info.delimiter = r.args[1].IsNil() || r.args[1].Str().empty() ? 0 : r.args[1].Str()[0];
		for (size_t i = 0; i < r.args[0].Size(); ++i) {
			std::string flag = r.args[0][i].Str();
			std::string upper = ToUpper(flag);
			info.flags.insert(upper);
			if (upper == "\\SUBSCRIBED")
				info.subscribed = true;
			if (IsSpecialUseFlag(upper))
				info.specialUse = flag;
		}
		index[name] = out.size();
		out.push_back(info);
	};

	if (extended) {
		Command cmd("LIST");
		cmd.Atom("\"\"").Atom("\"*\"");
		cmd.Atom(specialUse ? "RETURN (SUBSCRIBED SPECIAL-USE)" : "RETURN (SUBSCRIBED)");
		Execute(cmd, onList);
	} else {
		Execute(Command("LIST").Atom("\"\"").Atom("\"*\""), onList);
		Execute(Command("LSUB").Atom("\"\"").Atom("\"*\""), onList);
	}
	return out;
}

FetchItem
Connection::ParseFetch(const Response& r)
{
	FetchItem item;
	item.seq = r.number;
	if (r.args.empty() || !r.args[0].IsList())
		throw ProtocolError("malformed FETCH response");
	const Value& kv = r.args[0];
	for (size_t i = 0; i + 1 < kv.Size(); i += 2) {
		std::string key = kv[i].Upper();
		const Value& val = kv[i + 1];
		item.items[key] = val;
		if (key == "UID")
			item.uid = (uint32_t)val.AsNumber();
		else if (key == "FLAGS") {
			item.hasFlags = true;
			item.flags = FlagList(val);
		} else if (key == "MODSEQ" && val.IsList() && val.Size() == 1)
			item.modseq = val[0].AsNumber();
		else if (key == "RFC822.SIZE")
			item.size = (uint32_t)val.AsNumber();
		else if (key == "INTERNALDATE")
			item.internalDate = val.Str();
		else if (!item.hasBody
				 && (key.compare(0, 5, "BODY[") == 0 || key.compare(0, 7, "BINARY[") == 0
					 || key == "RFC822")) {
			item.hasBody = true;
			item.body = val.Str();
		}
	}
	return item;
}

// "* VANISHED [(EARLIER)] <uid set>"
static std::vector<uint32_t>
VanishedUids(const Response& r)
{
	if (r.args.empty())
		throw ProtocolError("VANISHED without UIDs");
	return ParseSequenceSet(r.args.back().Str());
}

CopyUid
Connection::ParseCopyUid(const Response& r)
{
	CopyUid result;
	if (r.CodeName() != "COPYUID")
		return result;
	std::vector<Value> args = r.CodeArgs();
	if (args.size() < 3)
		return result;
	result.uidValidity = (uint32_t)args[0].AsNumber();
	result.sourceUids = ParseSequenceSet(args[1].Str());
	result.destUids = ParseSequenceSet(args[2].Str());
	result.valid = result.sourceUids.size() == result.destUids.size();
	return result;
}

SelectInfo
Connection::Select(
	const std::string& wireName, bool readOnly, uint32_t knownUidValidity, uint64_t knownModSeq)
{
	SelectInfo info;
	Command cmd(readOnly ? "EXAMINE" : "SELECT");
	cmd.RawMailbox(wireName);
	if (knownUidValidity && knownModSeq && mEnabled.count("QRESYNC")) {
		cmd.Atom("(QRESYNC (" + NumberString(knownUidValidity) + " " + NumberString(knownModSeq)
				 + "))");
	} else if (HasCapability("CONDSTORE"))
		cmd.Atom("(CONDSTORE)");

	mSelected.clear();
	ResponseHandler handler = [&](const Response& r) {
		if (r.name == "EXISTS")
			info.exists = r.number;
		else if (r.name == "FLAGS" && !r.args.empty())
			info.flags = FlagList(r.args[0]);
		else if (r.name == "VANISHED") {
			std::vector<uint32_t> uids = VanishedUids(r);
			info.vanished.insert(info.vanished.end(), uids.begin(), uids.end());
		} else if (r.name == "FETCH")
			info.changed.push_back(ParseFetch(r));
		else if (r.IsStatus()) {
			std::string code = r.CodeName();
			std::vector<Value> args = r.CodeArgs();
			if (code == "UIDVALIDITY" && !args.empty())
				info.uidValidity = (uint32_t)args[0].AsNumber();
			else if (code == "UIDNEXT" && !args.empty())
				info.uidNext = (uint32_t)args[0].AsNumber();
			else if (code == "HIGHESTMODSEQ" && !args.empty())
				info.highestModSeq = args[0].AsNumber();
			else if (code == "NOMODSEQ")
				info.noModSeq = true;
			else if (code == "PERMANENTFLAGS" && !args.empty())
				info.permanentFlags = FlagList(args[0]);
		} else if (mUnsolicited)
			mUnsolicited(r);
	};
	Response done = Execute(cmd, handler);
	info.readOnly = readOnly || done.CodeName() == "READ-ONLY";
	mSelected = wireName;
	mSelectedUidValidity = info.uidValidity;
	return info;
}

void
Connection::UidFetch(const std::string& uidSet, const std::string& items,
	const std::function<void(const FetchItem&)>& onItem, uint64_t changedSince,
	std::vector<uint32_t>* vanished)
{
	Command cmd("UID");
	cmd.Atom("FETCH").Atom(uidSet).Atom(items);
	if (changedSince) {
		std::string mod = "(CHANGEDSINCE " + NumberString(changedSince);
		if (vanished && mEnabled.count("QRESYNC"))
			mod += " VANISHED";
		cmd.Atom(mod + ")");
	}
	Execute(cmd, [&](const Response& r) {
		if (r.name == "FETCH")
			onItem(ParseFetch(r));
		else if (r.name == "VANISHED" && vanished) {
			std::vector<uint32_t> uids = VanishedUids(r);
			vanished->insert(vanished->end(), uids.begin(), uids.end());
		} else if (mUnsolicited)
			mUnsolicited(r);
	});
}

void
Connection::UidStore(
	const std::string& uidSet, const std::string& action, const std::vector<std::string>& flags)
{
	Execute(Command("UID").Atom("STORE").Atom(uidSet).Atom(action).Atom(JoinFlags(flags)));
}

CopyUid
Connection::UidCopy(const std::string& uidSet, const std::string& destWireName)
{
	CopyUid result;
	Response r = Execute(Command("UID").Atom("COPY").Atom(uidSet).RawMailbox(destWireName));
	result = ParseCopyUid(r);
	return result;
}

CopyUid
Connection::UidMove(const std::string& uidSet, const std::string& destWireName)
{
	if (!HasCapability("MOVE")) {
		CopyUid result = UidCopy(uidSet, destWireName);
		std::vector<std::string> deleted(1, "\\Deleted");
		UidStore(uidSet, "+FLAGS.SILENT", deleted);
		UidExpunge(uidSet);
		return result;
	}
	CopyUid result;
	ResponseHandler handler = [&](const Response& r) {
		if (r.IsStatus() && r.CodeName() == "COPYUID")
			result = ParseCopyUid(r);
		else if (mUnsolicited)
			mUnsolicited(r);
	};
	Response done = Execute(Command("UID").Atom("MOVE").Atom(uidSet).RawMailbox(destWireName), handler);
	if (!result.valid)
		result = ParseCopyUid(done);
	return result;
}

void
Connection::UidExpunge(const std::string& uidSet)
{
	if (HasCapability("UIDPLUS")) {
		Execute(Command("UID").Atom("EXPUNGE").Atom(uidSet));
		return;
	}

	// A plain EXPUNGE removes every \Deleted message of the mailbox, including
	// ones another client marked: shield those while expunging ours.
	std::vector<uint32_t> ours = ParseSequenceSet(uidSet);
	std::sort(ours.begin(), ours.end());
	std::vector<uint32_t> deleted = UidSearch("DELETED");
	std::vector<uint32_t> foreign;
	for (size_t i = 0; i < deleted.size(); ++i) {
		if (!std::binary_search(ours.begin(), ours.end(), deleted[i]))
			foreign.push_back(deleted[i]);
	}
	if (foreign.size() == deleted.size())
		return;

	const std::vector<std::string> flag(1, "\\Deleted");
	std::string foreignSet;
	if (!foreign.empty()) {
		foreignSet = SequenceSet(foreign);
		UidStore(foreignSet, "-FLAGS.SILENT", flag);
	}
	try {
		Execute(Command("EXPUNGE"));
	} catch (Error&) {
		if (!foreign.empty()) {
			try {
				UidStore(foreignSet, "+FLAGS.SILENT", flag);
			} catch (Error&) {
				// connection gone: nothing more can be done
			}
		}
		throw;
	}
	if (!foreign.empty())
		UidStore(foreignSet, "+FLAGS.SILENT", flag);
}

std::vector<uint32_t>
Connection::UidSearch(const std::string& criteria)
{
	std::vector<uint32_t> out;
	Execute(Command("UID").Atom("SEARCH").Atom(criteria), [&](const Response& r) {
		if (r.name == "SEARCH") {
			for (size_t i = 0; i < r.args.size(); ++i) {
				if (r.args[i].IsNumber())
					out.push_back((uint32_t)r.args[i].AsNumber());
			}
		} else if (mUnsolicited)
			mUnsolicited(r);
	});
	return out;
}

AppendUid
Connection::Append(const std::string& wireName, const std::vector<std::string>& flags,
	const std::string& internalDate, const std::string& message)
{
	Command cmd("APPEND");
	cmd.RawMailbox(wireName);
	if (!flags.empty())
		cmd.Atom(JoinFlags(flags));
	if (!internalDate.empty())
		cmd.Atom(Quote(internalDate));
	cmd.Literal(message);
	Response r = Execute(cmd);
	AppendUid result;
	if (r.CodeName() == "APPENDUID") {
		std::vector<Value> args = r.CodeArgs();
		if (args.size() >= 2 && args[1].IsNumber()) {
			result.valid = true;
			result.uidValidity = (uint32_t)args[0].AsNumber();
			result.uid = (uint32_t)args[1].AsNumber();
		}
	}
	return result;
}

void
Connection::Create(const std::string& wireName)
{
	Execute(Command("CREATE").RawMailbox(wireName));
}

void
Connection::Delete(const std::string& wireName)
{
	// without UNSELECT the mailbox stays selected: forget it anyway, so the
	// next command on a mailbox of that name selects it again
	bool selected = mSelected == wireName;
	if (selected)
		Unselect();
	Execute(Command("DELETE").RawMailbox(wireName));
	if (selected)
		mSelected.clear();
}

void
Connection::Rename(const std::string& oldWireName, const std::string& newWireName)
{
	bool selected = mSelected == oldWireName;
	if (selected)
		Unselect();
	Execute(Command("RENAME").RawMailbox(oldWireName).RawMailbox(newWireName));
	if (selected)
		mSelected.clear();
}

void
Connection::Subscribe(const std::string& wireName, bool subscribe)
{
	Execute(Command(subscribe ? "SUBSCRIBE" : "UNSUBSCRIBE").RawMailbox(wireName));
}

std::map<std::string, uint64_t>
Connection::Status(const std::string& wireName, const std::string& items)
{
	std::map<std::string, uint64_t> out;
	Execute(Command("STATUS").RawMailbox(wireName).Atom("(" + items + ")"), [&](const Response& r) {
		if (r.name == "STATUS" && r.args.size() >= 2 && r.args[1].IsList()) {
			const Value& kv = r.args[1];
			for (size_t i = 0; i + 1 < kv.Size(); i += 2)
				out[kv[i].Upper()] = kv[i + 1].AsNumber();
		} else if (mUnsolicited)
			mUnsolicited(r);
	});
	return out;
}

void
Connection::Enable(const std::string& extensions)
{
	if (HasCapability("ENABLE"))
		Execute(Command("ENABLE").Atom(extensions));
}

void
Connection::Noop()
{
	Execute(Command("NOOP"));
}

void
Connection::Close()
{
	if (mSelected.empty())
		return;
	Execute(Command("CLOSE"));
	mSelected.clear();
}

void
Connection::Unselect()
{
	if (mSelected.empty())
		return;
	if (HasCapability("UNSELECT")) {
		Execute(Command("UNSELECT"));
		mSelected.clear();
	}
}

void
Connection::IdleStart()
{
	if (!HasCapability("IDLE"))
		throw Error("server does not support IDLE");
	const std::string tag = NextTag();
	Send(tag + " IDLE\r\n", true);
	for (;;) {
		Response r = ReadOne();
		if (r.kind == Response::CONTINUATION)
			break;
		if (r.kind == Response::TAGGED && r.tag == tag)
			throw CommandError(r.status, r.CodeName(), r.text, "IDLE");
		Dispatch(r, ResponseHandler());
	}
	mIdleTag = tag;
}

bool
Connection::IdleWait(int timeoutMs)
{
	if (mIdleTag.empty())
		return false;
	if (!mParser.HasBufferedData() && !mTransport.WaitReadable(timeoutMs))
		return false;
	Response r = ReadOne();
	if (r.kind == Response::TAGGED && r.tag == mIdleTag) {
		// server terminated IDLE on its own
		mIdleTag.clear();
		NoteCapabilities(r);
		return true;
	}
	Dispatch(r, ResponseHandler());
	return true;
}

void
Connection::IdleDone()
{
	if (mIdleTag.empty())
		return;
	Send("DONE\r\n", true);
	for (;;) {
		Response r = ReadOne();
		if (r.kind == Response::TAGGED && r.tag == mIdleTag) {
			mIdleTag.clear();
			if (!r.IsOk())
				throw CommandError(r.status, r.CodeName(), r.text, "IDLE");
			return;
		}
		Dispatch(r, ResponseHandler());
	}
}

}  // namespace imap
