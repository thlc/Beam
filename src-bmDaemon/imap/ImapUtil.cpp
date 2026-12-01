/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#include "ImapUtil.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>

#include "ImapTransport.h"

namespace imap {

// ---------------------------------------------------------------- UTF-8 helpers

static void
AppendUtf8(std::string& out, uint32_t cp)
{
	if (cp < 0x80)
		out += (char)cp;
	else if (cp < 0x800) {
		out += (char)(0xC0 | (cp >> 6));
		out += (char)(0x80 | (cp & 0x3F));
	} else if (cp < 0x10000) {
		out += (char)(0xE0 | (cp >> 12));
		out += (char)(0x80 | ((cp >> 6) & 0x3F));
		out += (char)(0x80 | (cp & 0x3F));
	} else {
		out += (char)(0xF0 | (cp >> 18));
		out += (char)(0x80 | ((cp >> 12) & 0x3F));
		out += (char)(0x80 | ((cp >> 6) & 0x3F));
		out += (char)(0x80 | (cp & 0x3F));
	}
}

// Returns false on malformed input.
static bool
NextUtf8(const std::string& s, size_t& i, uint32_t& cp)
{
	unsigned char c = (unsigned char)s[i];
	int extra;
	if (c < 0x80) {
		cp = c;
		extra = 0;
	} else if ((c & 0xE0) == 0xC0) {
		cp = c & 0x1F;
		extra = 1;
	} else if ((c & 0xF0) == 0xE0) {
		cp = c & 0x0F;
		extra = 2;
	} else if ((c & 0xF8) == 0xF0) {
		cp = c & 0x07;
		extra = 3;
	} else
		return false;
	if (i + extra >= s.size() + (extra ? 0 : 1))
		return false;
	for (int k = 1; k <= extra; ++k) {
		unsigned char cc = (unsigned char)s[i + k];
		if ((cc & 0xC0) != 0x80)
			return false;
		cp = (cp << 6) | (cc & 0x3F);
	}
	i += extra + 1;
	return true;
}

// ---------------------------------------------------------------- Base64

static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static std::string
B64Encode(const std::string& data, bool pad, char c62, char c63)
{
	std::string out;
	size_t i = 0;
	while (i + 2 < data.size()) {
		uint32_t v = ((unsigned char)data[i] << 16) | ((unsigned char)data[i + 1] << 8)
					 | (unsigned char)data[i + 2];
		for (int k = 18; k >= 0; k -= 6) {
			int idx = (v >> k) & 0x3F;
			out += idx == 62 ? c62 : idx == 63 ? c63 : kB64[idx];
		}
		i += 3;
	}
	size_t rest = data.size() - i;
	if (rest) {
		uint32_t v = (unsigned char)data[i] << 16;
		if (rest == 2)
			v |= (unsigned char)data[i + 1] << 8;
		int chars = rest == 1 ? 2 : 3;
		for (int k = 0; k < chars; ++k) {
			int idx = (v >> (18 - 6 * k)) & 0x3F;
			out += idx == 62 ? c62 : idx == 63 ? c63 : kB64[idx];
		}
		if (pad)
			out.append(4 - chars, '=');
	}
	return out;
}

static bool
B64Decode(const std::string& in, char c62, char c63, std::string& out)
{
	uint32_t acc = 0;
	int bits = 0;
	out.clear();
	for (size_t i = 0; i < in.size(); ++i) {
		char c = in[i];
		int v;
		if (c >= 'A' && c <= 'Z')
			v = c - 'A';
		else if (c >= 'a' && c <= 'z')
			v = c - 'a' + 26;
		else if (c >= '0' && c <= '9')
			v = c - '0' + 52;
		else if (c == c62)
			v = 62;
		else if (c == c63)
			v = 63;
		else if (c == '=' || c == '\r' || c == '\n')
			continue;
		else
			return false;
		acc = (acc << 6) | (uint32_t)v;
		bits += 6;
		if (bits >= 8) {
			bits -= 8;
			out += (char)((acc >> bits) & 0xFF);
		}
	}
	return true;
}

std::string
Base64Encode(const std::string& data)
{
	return B64Encode(data, true, '+', '/');
}

std::string
Base64Decode(const std::string& data)
{
	std::string out;
	if (!B64Decode(data, '+', '/', out))
		throw ProtocolError("invalid base64 data");
	return out;
}

// ---------------------------------------------------------------- modified UTF-7

std::string
EncodeMailboxName(const std::string& utf8)
{
	std::string out;
	std::string pending;  // UTF-16BE bytes awaiting base64 encoding
	size_t i = 0;
	while (i < utf8.size()) {
		unsigned char c = (unsigned char)utf8[i];
		if (c >= 0x20 && c <= 0x7E) {
			if (!pending.empty()) {
				out += '&' + B64Encode(pending, false, '+', ',') + '-';
				pending.clear();
			}
			out += c == '&' ? std::string("&-") : std::string(1, (char)c);
			++i;
			continue;
		}
		uint32_t cp;
		if (!NextUtf8(utf8, i, cp)) {
			cp = 0xFFFD;
			++i;
		}
		if (cp >= 0x10000) {
			cp -= 0x10000;
			uint16_t hi = (uint16_t)(0xD800 | (cp >> 10)), lo = (uint16_t)(0xDC00 | (cp & 0x3FF));
			pending += (char)(hi >> 8);
			pending += (char)(hi & 0xFF);
			pending += (char)(lo >> 8);
			pending += (char)(lo & 0xFF);
		} else {
			pending += (char)(cp >> 8);
			pending += (char)(cp & 0xFF);
		}
	}
	if (!pending.empty())
		out += '&' + B64Encode(pending, false, '+', ',') + '-';
	return out;
}

std::string
DecodeMailboxName(const std::string& in)
{
	std::string out;
	size_t i = 0;
	while (i < in.size()) {
		char c = in[i];
		if ((unsigned char)c >= 0x80)
			return in;
		if (c != '&') {
			out += c;
			++i;
			continue;
		}
		size_t end = in.find('-', i + 1);
		if (end == std::string::npos)
			return in;
		if (end == i + 1) {
			out += '&';
			i = end + 1;
			continue;
		}
		std::string utf16;
		if (!B64Decode(in.substr(i + 1, end - i - 1), '+', ',', utf16) || utf16.size() % 2)
			return in;
		for (size_t k = 0; k + 1 < utf16.size(); k += 2) {
			uint32_t unit = ((unsigned char)utf16[k] << 8) | (unsigned char)utf16[k + 1];
			if (unit >= 0xD800 && unit < 0xDC00 && k + 3 < utf16.size()) {
				uint32_t lo = ((unsigned char)utf16[k + 2] << 8) | (unsigned char)utf16[k + 3];
				unit = 0x10000 + ((unit - 0xD800) << 10) + (lo - 0xDC00);
				k += 2;
			}
			AppendUtf8(out, unit);
		}
		i = end + 1;
	}
	return out;
}

// ---------------------------------------------------------------- MD5 / HMAC

namespace {

struct Md5 {
	uint32_t a, b, c, d;
	uint64_t len;
	unsigned char buf[64];
	size_t bufLen;

	Md5() : a(0x67452301), b(0xefcdab89), c(0x98badcfe), d(0x10325476), len(0), bufLen(0) {}

	static uint32_t Rol(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }

	void Block(const unsigned char* p)
	{
		static const uint32_t K[64] = {0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf,
			0x4787c62a, 0xa8304613, 0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be,
			0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821, 0xf61e2562, 0xc040b340, 0x265e5a51,
			0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8, 0x21e1cde6, 0xc33707d6,
			0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a, 0xfffa3942,
			0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
			0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8,
			0xc4ac5665, 0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92,
			0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82,
			0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
		static const int R[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9,
			14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11,
			16, 23, 4, 11, 16, 23, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};
		uint32_t w[16];
		for (int i = 0; i < 16; ++i) {
			w[i] = (uint32_t)p[i * 4] | ((uint32_t)p[i * 4 + 1] << 8) | ((uint32_t)p[i * 4 + 2] << 16)
				   | ((uint32_t)p[i * 4 + 3] << 24);
		}
		uint32_t A = a, B = b, C = c, D = d;
		for (int i = 0; i < 64; ++i) {
			uint32_t f;
			int g;
			if (i < 16) {
				f = (B & C) | (~B & D);
				g = i;
			} else if (i < 32) {
				f = (D & B) | (~D & C);
				g = (5 * i + 1) % 16;
			} else if (i < 48) {
				f = B ^ C ^ D;
				g = (3 * i + 5) % 16;
			} else {
				f = C ^ (B | ~D);
				g = (7 * i) % 16;
			}
			uint32_t tmp = D;
			D = C;
			C = B;
			B = B + Rol(A + f + K[i] + w[g], R[i]);
			A = tmp;
		}
		a += A;
		b += B;
		c += C;
		d += D;
	}

	void Update(const std::string& s)
	{
		for (size_t i = 0; i < s.size(); ++i) {
			buf[bufLen++] = (unsigned char)s[i];
			if (bufLen == 64) {
				Block(buf);
				bufLen = 0;
			}
		}
		len += s.size();
	}

	std::string Final()
	{
		uint64_t bits = len * 8;
		std::string pad(1, (char)0x80);
		size_t padLen = (bufLen < 56 ? 56 - bufLen : 120 - bufLen) - 1;
		pad.append(padLen, '\0');
		for (int i = 0; i < 8; ++i)
			pad += (char)((bits >> (8 * i)) & 0xFF);
		Update(pad);
		std::string out;
		uint32_t words[4] = {a, b, c, d};
		for (int i = 0; i < 4; ++i) {
			for (int k = 0; k < 4; ++k)
				out += (char)((words[i] >> (8 * k)) & 0xFF);
		}
		return out;
	}
};

std::string
Md5Raw(const std::string& data)
{
	Md5 m;
	m.Update(data);
	return m.Final();
}

}  // namespace

std::string
HmacMd5Hex(const std::string& keyIn, const std::string& message)
{
	std::string key = keyIn.size() > 64 ? Md5Raw(keyIn) : keyIn;
	key.resize(64, '\0');
	std::string ipad(64, '\0'), opad(64, '\0');
	for (int i = 0; i < 64; ++i) {
		ipad[i] = (char)(key[i] ^ 0x36);
		opad[i] = (char)(key[i] ^ 0x5c);
	}
	std::string digest = Md5Raw(opad + Md5Raw(ipad + message));
	static const char hex[] = "0123456789abcdef";
	std::string out;
	for (size_t i = 0; i < digest.size(); ++i) {
		out += hex[(unsigned char)digest[i] >> 4];
		out += hex[(unsigned char)digest[i] & 0xF];
	}
	return out;
}

// ---------------------------------------------------------------- sequence sets

std::string
SequenceSet(std::vector<uint32_t> uids)
{
	std::sort(uids.begin(), uids.end());
	uids.erase(std::unique(uids.begin(), uids.end()), uids.end());
	std::string out;
	char buf[32];
	for (size_t i = 0; i < uids.size();) {
		size_t j = i;
		while (j + 1 < uids.size() && uids[j + 1] == uids[j] + 1)
			++j;
		if (!out.empty())
			out += ',';
		if (j == i)
			snprintf(buf, sizeof(buf), "%u", uids[i]);
		else
			snprintf(buf, sizeof(buf), "%u:%u", uids[i], uids[j]);
		out += buf;
		i = j + 1;
	}
	return out;
}

std::vector<uint32_t>
ParseSequenceSet(const std::string& set, size_t maxCount)
{
	std::vector<uint32_t> out;
	size_t pos = 0;
	while (pos < set.size()) {
		size_t comma = set.find(',', pos);
		std::string part = set.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
		size_t colon = part.find(':');
		char* end;
		unsigned long lo = strtoul(part.c_str(), &end, 10);
		unsigned long hi = lo;
		if (colon != std::string::npos)
			hi = strtoul(part.c_str() + colon + 1, &end, 10);
		if (*end != '\0' || part.empty() || lo == 0 || hi == 0 || lo > UINT32_MAX
			|| hi > UINT32_MAX)
			throw ProtocolError("bad sequence set: " + set);
		if (lo > hi)
			std::swap(lo, hi);
		if (out.size() > maxCount || hi - lo >= maxCount - out.size())
			throw ProtocolError("sequence set too large: " + set);
		for (unsigned long n = lo; n <= hi; ++n)
			out.push_back((uint32_t)n);
		if (comma == std::string::npos)
			break;
		pos = comma + 1;
	}
	return out;
}

// ---------------------------------------------------------------- quoting

bool
NeedsLiteral(const std::string& s)
{
	if (s.size() > 1000)
		return true;
	for (size_t i = 0; i < s.size(); ++i) {
		unsigned char c = (unsigned char)s[i];
		if (c == '\r' || c == '\n' || c == 0 || c >= 0x80)
			return true;
	}
	return false;
}

std::string
Quote(const std::string& s)
{
	std::string out = "\"";
	for (size_t i = 0; i < s.size(); ++i) {
		if (s[i] == '"' || s[i] == '\\')
			out += '\\';
		out += s[i];
	}
	return out + "\"";
}

}  // namespace imap
