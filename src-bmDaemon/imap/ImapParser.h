/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#ifndef _ImapParser_h
#define _ImapParser_h

#include <stdint.h>

#include <string>
#include <vector>

#include "ImapTransport.h"

namespace imap {

/*
 * One parsed protocol element. Numbers are delivered as atoms (use
 * AsNumber()); quoted strings and literals are both STRING.
 * BODY[...]<n> style section specs are kept as a single ATOM.
 */
struct Value {
	enum Type { NIL, ATOM, STRING, LIST };

	Value() : type(NIL) {}
	static Value Atom(const std::string& s);
	static Value String(const std::string& s);
	static Value List();

	bool IsNil() const { return type == NIL; }
	bool IsList() const { return type == LIST; }
	bool IsAtom() const { return type == ATOM; }
	bool IsString() const { return type == STRING; }
	// case-insensitive comparison against an atom
	bool IsAtom(const char* name) const;
	bool IsNumber() const;

	// atom or string content, empty for NIL and lists
	const std::string& Str() const { return str; }
	uint64_t AsNumber() const;	// throws ProtocolError if not numeric
	std::string Upper() const;

	size_t Size() const { return list.size(); }
	const Value& operator[](size_t i) const { return list.at(i); }

	// For debugging and tests: compact IMAP-like rendering.
	std::string Dump() const;

	Type type;
	std::string str;
	std::vector<Value> list;
};

struct Response {
	enum Kind { TAGGED, UNTAGGED, CONTINUATION };

	Response() : kind(UNTAGGED), hasNumber(false), number(0) {}

	bool IsStatus() const { return !status.empty(); }
	bool IsOk() const { return status == "OK"; }
	// resp-text-code name ("UIDVALIDITY", "CAPABILITY", ...), uppercased
	std::string CodeName() const;
	// arguments of the resp-text-code (everything after its name)
	std::vector<Value> CodeArgs() const;

	Kind kind;
	std::string tag;  // TAGGED only

	// status responses (OK, NO, BAD, BYE, PREAUTH; tagged or untagged):
	std::string status;	 // uppercased, empty for data responses
	Value code;			 // LIST holding the bracketed code, NIL if none
	std::string text;	 // human readable text (also continuation text)

	// data responses ("* 12 EXISTS", "* LIST (...) "/" INBOX", ...):
	bool hasNumber;
	uint32_t number;
	std::string name;  // uppercased response name, e.g. "FETCH", "LIST"
	std::vector<Value> args;
};

/*
 * Buffered reader that pulls complete responses (including any number of
 * embedded literals) from a Transport.
 */
class Parser {
public:
	explicit Parser(Transport& transport);

	Response ReadResponse();

	// Drops buffered data, used when switching to TLS.
	void Reset();
	bool HasBufferedData() const { return mPos < mBuf.size(); }

	// Total bytes consumed so far; lets callers report download progress.
	uint64_t BytesRead() const { return mBytesRead; }

	static const size_t kMaxLiteralSize = 256 * 1024 * 1024;

private:
	int Peek();
	int Get();
	void Expect(char c);
	void SkipSpaces();
	bool AtLineEnd();
	void ConsumeLineEnd();
	std::string ReadRestOfLine();
	std::string ReadAtomText();
	std::string ReadQuoted();
	std::string ReadLiteral();
	Value ReadValue();
	Value ReadList(char close);
	void ReadArgs(std::vector<Value>& out);
	void Fill();

	Transport& mTransport;
	std::string mBuf;
	size_t mPos;
	uint64_t mBytesRead;
};

std::string ToUpper(const std::string& s);

}  // namespace imap

#endif
