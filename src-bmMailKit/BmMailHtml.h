/*
 * Copyright 2026, Thomas Lecomte.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */

#ifndef _BmMailHtml_h
#define _BmMailHtml_h

#include <map>
#include <string>
#include <vector>

/*------------------------------------------------------------------------------*\
	mailhtml
		-	turns the text/html part of a mail into a document that is safe to
			hand to WebKit, and into plain text for quoting and printing
		-	portable C++ (no Haiku API), unit-tested in src-tests/html
		-	the real guard against remote content and scripts is the
			Content-Security-Policy that Prepare() puts in front of the
			document; the tag rewriting only handles what CSP does not cover
			(meta refresh, link targets) and counts the blocked references
\*------------------------------------------------------------------------------*/
namespace mailhtml {

struct InlinePart {
	std::string mimeType;
	std::string data;  // decoded bytes
};

// keyed by Content-ID without the angle brackets
typedef std::map<std::string, InlinePart> InlinePartMap;

struct Prepared {
	std::string html;
	int remoteCount;  // references to remote content found in the mail
};

// Content-IDs referenced by "cid:" URLs, without duplicates
std::vector<std::string> ReferencedContentIds(const std::string& html);

// strips "<" and ">" and surrounding whitespace from a Content-ID header value
std::string NormalizeContentId(const std::string& headerValue);

// the charset declared by <meta charset> or <meta http-equiv=content-type>
// in the head (lower case, "" if none); utf-16 declarations mean utf-8, as
// in the HTML5 prescan, since the bytes are ASCII-compatible anyway
std::string DeclaredCharset(const std::string& html);

Prepared Prepare(const std::string& html, const InlinePartMap& parts, bool allowRemote);

std::string ToText(const std::string& html);

std::string EscapeText(const std::string& text);

std::string Base64(const std::string& data);

}  // namespace mailhtml

#endif
