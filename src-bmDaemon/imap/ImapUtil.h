/*
 * Copyright 2026, project beam.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */
#ifndef _ImapUtil_h
#define _ImapUtil_h

#include <stdint.h>

#include <string>
#include <vector>

namespace imap {

// RFC 3501 5.1.3 modified UTF-7 <-> UTF-8. Decoding returns the input
// unchanged if it is not valid modified UTF-7 (some servers send raw UTF-8).
std::string EncodeMailboxName(const std::string& utf8);
std::string DecodeMailboxName(const std::string& mutf7);

std::string Base64Encode(const std::string& data);
std::string Base64Decode(const std::string& data);

std::string HmacMd5Hex(const std::string& key, const std::string& message);

// "1:3,5,9:12" from an arbitrary list of uids (sorted and deduplicated).
std::string SequenceSet(std::vector<uint32_t> uids);
// Expands a sequence set without "*" into its numbers. Throws ProtocolError
// on syntax errors or ranges larger than maxCount.
std::vector<uint32_t> ParseSequenceSet(const std::string& set, size_t maxCount = 10000000);

// Formats a string argument: atom if possible, quoted if it is short
// 7-bit text, otherwise an empty string to signal a literal is required.
bool NeedsLiteral(const std::string& s);
std::string Quote(const std::string& s);

}  // namespace imap

#endif
