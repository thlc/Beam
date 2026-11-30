/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#include "ImapParser.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <algorithm>

namespace imap {

std::string
ToUpper(const std::string& s)
{
	std::string out(s);
	for (size_t i = 0; i < out.size(); ++i)
		out[i] = (char)toupper((unsigned char)out[i]);
	return out;
}

// ---------------------------------------------------------------- Value

Value
Value::Atom(const std::string& s)
{
	Value v;
	v.type = ATOM;
	v.str = s;
	return v;
}

Value
Value::String(const std::string& s)
{
	Value v;
	v.type = STRING;
	v.str = s;
	return v;
}

Value
Value::List()
{
	Value v;
	v.type = LIST;
	return v;
}

bool
Value::IsAtom(const char* name) const
{
	return type == ATOM && strcasecmp(str.c_str(), name) == 0;
}

bool
Value::IsNumber() const
{
	if (type != ATOM || str.empty() || str.size() > 20)
		return false;
	for (size_t i = 0; i < str.size(); ++i) {
		if (!isdigit((unsigned char)str[i]))
			return false;
	}
	return true;
}

uint64_t
Value::AsNumber() const
{
	if (!IsNumber())
		throw ProtocolError("expected number, got '" + Dump() + "'");
	return strtoull(str.c_str(), NULL, 10);
}

std::string
Value::Upper() const
{
	return ToUpper(str);
}

std::string
Value::Dump() const
{
	switch (type) {
		case NIL:
			return "NIL";
		case ATOM:
			return str;
		case STRING:
		{
			std::string out = "\"";
			for (size_t i = 0; i < str.size(); ++i) {
				if (str[i] == '"' || str[i] == '\\')
					out += '\\';
				out += str[i];
			}
			return out + "\"";
		}
		case LIST:
		{
			std::string out = "(";
			for (size_t i = 0; i < list.size(); ++i) {
				if (i)
					out += ' ';
				out += list[i].Dump();
			}
			return out + ")";
		}
	}
	return "";
}

// ---------------------------------------------------------------- Response

std::string
Response::CodeName() const
{
	if (!code.IsList() || code.Size() == 0)
		return "";
	return code[0].Upper();
}

std::vector<Value>
Response::CodeArgs() const
{
	std::vector<Value> args;
	if (code.IsList() && code.Size() > 1)
		args.assign(code.list.begin() + 1, code.list.end());
	return args;
}

// ---------------------------------------------------------------- Parser

Parser::Parser(Transport& transport)
	: mTransport(transport),
	  mPos(0),
	  mBytesRead(0)
{
}

void
Parser::Reset()
{
	mBuf.clear();
	mPos = 0;
}

void
Parser::Fill()
{
	if (mPos > 0 && mPos == mBuf.size()) {
		mBuf.clear();
		mPos = 0;
	} else if (mPos > 65536) {
		mBuf.erase(0, mPos);
		mPos = 0;
	}
	char chunk[16384];
	size_t got = mTransport.Read(chunk, sizeof(chunk));
	mBuf.append(chunk, got);
}

int
Parser::Peek()
{
	while (mPos >= mBuf.size())
		Fill();
	return (unsigned char)mBuf[mPos];
}

int
Parser::Get()
{
	int c = Peek();
	++mPos;
	++mBytesRead;
	return c;
}

void
Parser::Expect(char c)
{
	int got = Get();
	if (got != c) {
		throw ProtocolError(std::string("expected '") + c + "', got '" + (char)got + "'");
	}
}

void
Parser::SkipSpaces()
{
	while (Peek() == ' ')
		Get();
}

bool
Parser::AtLineEnd()
{
	int c = Peek();
	return c == '\r' || c == '\n';
}

void
Parser::ConsumeLineEnd()
{
	if (Peek() == '\r')
		Get();
	Expect('\n');
}

std::string
Parser::ReadRestOfLine()
{
	std::string out;
	while (!AtLineEnd())
		out += (char)Get();
	ConsumeLineEnd();
	return out;
}

std::string
Parser::ReadQuoted()
{
	Expect('"');
	std::string out;
	for (;;) {
		int c = Get();
		if (c == '"')
			return out;
		if (c == '\\')
			c = Get();
		else if (c == '\r' || c == '\n')
			throw ProtocolError("line break inside quoted string");
		out += (char)c;
	}
}

std::string
Parser::ReadLiteral()
{
	Expect('{');
	std::string digits;
	while (isdigit(Peek()))
		digits += (char)Get();
	if (Peek() == '+')
		Get();
	Expect('}');
	ConsumeLineEnd();
	if (digits.empty() || digits.size() > 10)
		throw ProtocolError("bad literal length");
	size_t len = (size_t)strtoull(digits.c_str(), NULL, 10);
	if (len > kMaxLiteralSize)
		throw ProtocolError("literal too large: " + digits);

	std::string out;
	out.reserve(len);
	while (out.size() < len) {
		if (mPos >= mBuf.size())
			Fill();
		size_t take = std::min(len - out.size(), mBuf.size() - mPos);
		out.append(mBuf, mPos, take);
		mPos += take;
		mBytesRead += take;
	}
	return out;
}

/*
 * Atom text, extended to swallow section specs: BODY[HEADER.FIELDS (A B)]<0>
 * is returned as one atom. A '[' starting a token is handled by ReadValue()
 * as a bracketed list (response codes) instead.
 */
std::string
Parser::ReadAtomText()
{
	std::string out;
	for (;;) {
		int c = Peek();
		if (c == ' ' || c == '(' || c == ')' || c == ']' || c == '\r' || c == '\n' || c == '{'
			|| c == '"')
			break;
		Get();
		out += (char)c;
		if (c == '[') {
			int depth = 1;
			while (depth > 0) {
				int d = Get();
				if (d == '\r' || d == '\n')
					throw ProtocolError("line break inside section spec");
				if (d == '[')
					depth++;
				else if (d == ']')
					depth--;
				out += (char)d;
			}
		}
	}
	if (out.empty())
		throw ProtocolError(std::string("unexpected character '") + (char)Peek() + "'");
	return out;
}

Value
Parser::ReadList(char close)
{
	Value list = Value::List();
	for (;;) {
		SkipSpaces();
		int c = Peek();
		if (c == close) {
			Get();
			return list;
		}
		if (c == '\r' || c == '\n')
			throw ProtocolError("unterminated list");
		list.list.push_back(ReadValue());
	}
}

Value
Parser::ReadValue()
{
	int c = Peek();
	if (c == '(') {
		Get();
		return ReadList(')');
	}
	if (c == '[') {
		Get();
		return ReadList(']');
	}
	if (c == '"')
		return Value::String(ReadQuoted());
	if (c == '{')
		return Value::String(ReadLiteral());
	std::string atom = ReadAtomText();
	if (strcasecmp(atom.c_str(), "NIL") == 0)
		return Value();
	return Value::Atom(atom);
}

void
Parser::ReadArgs(std::vector<Value>& out)
{
	for (;;) {
		SkipSpaces();
		if (AtLineEnd()) {
			ConsumeLineEnd();
			return;
		}
		out.push_back(ReadValue());
	}
}

static bool
IsStatusWord(const std::string& upper)
{
	return upper == "OK" || upper == "NO" || upper == "BAD" || upper == "BYE" || upper == "PREAUTH";
}

Response
Parser::ReadResponse()
{
	Response r;
	int c = Peek();
	if (c == '+') {
		Get();
		if (Peek() == ' ')
			Get();
		r.kind = Response::CONTINUATION;
		r.text = ReadRestOfLine();
		return r;
	}

	std::string first = ReadAtomText();
	if (first == "*")
		r.kind = Response::UNTAGGED;
	else {
		r.kind = Response::TAGGED;
		r.tag = first;
	}
	SkipSpaces();
	if (AtLineEnd())
		throw ProtocolError("empty response");

	std::string word = ReadAtomText();
	std::string upper = ToUpper(word);
	if (IsStatusWord(upper)) {
		r.status = upper;
		if (Peek() == ' ')
			Get();
		if (Peek() == '[') {
			Get();
			r.code = ReadList(']');
			if (Peek() == ' ')
				Get();
		}
		r.text = ReadRestOfLine();
		return r;
	}
	if (r.kind == Response::TAGGED)
		throw ProtocolError("tagged response without status: " + word);

	Value w = Value::Atom(word);
	if (w.IsNumber()) {
		r.hasNumber = true;
		r.number = (uint32_t)w.AsNumber();
		SkipSpaces();
		r.name = ToUpper(ReadAtomText());
	} else
		r.name = upper;
	ReadArgs(r.args);
	return r;
}

}  // namespace imap
