/*
 * Copyright 2026, Thomas Lecomte.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */

#include "BmMailHtml.h"

#include <algorithm>

#include <cstdlib>
#include <cstring>
#include <set>

namespace mailhtml {

namespace {

const char* const kCspBlocked = "default-src 'none'; img-src data:; style-src 'unsafe-inline' data:; "
								"font-src data:; media-src data:; form-action 'none'";
const char* const kCspRemote = "default-src 'none'; img-src data: http: https:; "
							   "style-src 'unsafe-inline' data: http: https:; "
							   "font-src data: http: https:; media-src data: http: https:; "
							   "form-action 'none'";

char
Lower(char c)
{
	return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

std::string
ToLower(const std::string& s)
{
	std::string out(s);
	for (size_t i = 0; i < out.size(); ++i)
		out[i] = Lower(out[i]);
	return out;
}

bool
IsSpace(char c)
{
	return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

bool
IsNameChar(char c)
{
	return !IsSpace(c) && c != '>' && c != '/' && c != '=' && c != '<' && c != '"' && c != '\'';
}

// case-insensitive prefix test at pos
bool
StartsWithAt(const std::string& s, size_t pos, const char* prefix)
{
	size_t len = strlen(prefix);
	if (pos + len > s.size())
		return false;
	for (size_t i = 0; i < len; ++i) {
		if (Lower(s[pos + i]) != prefix[i])
			return false;
	}
	return true;
}

size_t
IFind(const std::string& s, const char* needle, size_t from)
{
	size_t len = strlen(needle);
	for (size_t i = from; i + len <= s.size(); ++i) {
		if (StartsWithAt(s, i, needle))
			return i;
	}
	return std::string::npos;
}

std::string
Trim(const std::string& s)
{
	size_t start = 0;
	size_t end = s.size();
	while (start < end && IsSpace(s[start]))
		++start;
	while (end > start && IsSpace(s[end - 1]))
		--end;
	return s.substr(start, end - start);
}

bool
IsRemoteUrl(const std::string& value)
{
	std::string v = ToLower(Trim(value));
	return v.compare(0, 5, "http:") == 0 || v.compare(0, 6, "https:") == 0
		|| v.compare(0, 2, "//") == 0 || v.compare(0, 4, "ftp:") == 0;
}

void
AppendUtf8(std::string& out, unsigned long cp)
{
	if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
		cp = 0xFFFD;
	if (cp < 0x80)
		out += static_cast<char>(cp);
	else if (cp < 0x800) {
		out += static_cast<char>(0xC0 | (cp >> 6));
		out += static_cast<char>(0x80 | (cp & 0x3F));
	} else if (cp < 0x10000) {
		out += static_cast<char>(0xE0 | (cp >> 12));
		out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
		out += static_cast<char>(0x80 | (cp & 0x3F));
	} else {
		out += static_cast<char>(0xF0 | (cp >> 18));
		out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
		out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
		out += static_cast<char>(0x80 | (cp & 0x3F));
	}
}

struct Entity {
	const char* name;
	unsigned long codePoint;
};

const Entity kEntities[] = {{"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''},
	{"nbsp", ' '}, {"copy", 0xA9}, {"reg", 0xAE}, {"trade", 0x2122}, {"hellip", 0x2026},
	{"mdash", 0x2014}, {"ndash", 0x2013}, {"lsquo", 0x2018}, {"rsquo", 0x2019},
	{"ldquo", 0x201C}, {"rdquo", 0x201D}, {"euro", 0x20AC}, {"bull", 0x2022},
	{"laquo", 0xAB}, {"raquo", 0xBB}, {"middot", 0xB7}, {"zwnj", 0}, {"shy", 0}};

// decodes the entity starting at s[pos] == '&'; returns the length consumed
// (0 if this is not an entity)
size_t
DecodeEntity(const std::string& s, size_t pos, std::string& out)
{
	size_t end = s.find(';', pos);
	if (end == std::string::npos || end - pos > 10)
		return 0;
	std::string name = s.substr(pos + 1, end - pos - 1);
	if (name.empty())
		return 0;
	if (name[0] == '#') {
		char* stop = NULL;
		unsigned long cp;
		if (name.size() > 1 && (name[1] == 'x' || name[1] == 'X'))
			cp = strtoul(name.c_str() + 2, &stop, 16);
		else
			cp = strtoul(name.c_str() + 1, &stop, 10);
		if (!stop || *stop)
			return 0;
		// BTextView and the wrapping code do not cope with no-break spaces
		AppendUtf8(out, cp == 0xA0 ? ' ' : cp);
		return end - pos + 1;
	}
	for (size_t i = 0; i < sizeof(kEntities) / sizeof(kEntities[0]); ++i) {
		if (name == kEntities[i].name) {
			if (kEntities[i].codePoint)
				AppendUtf8(out, kEntities[i].codePoint);
			return end - pos + 1;
		}
	}
	return 0;
}

struct Attribute {
	std::string name;   // lower case
	std::string value;  // raw, entities not decoded
	char quote;         // '"', '\'' or 0 when unquoted or without value
	bool hasValue;
};

struct Tag {
	std::string name;  // lower case, with a leading '/' for end tags
	std::vector<Attribute> attributes;
	bool selfClosing;
};

// parses the tag starting at html[pos] == '<'; returns the position after
// '>' or npos if this is not a well-formed tag
size_t
ParseTag(const std::string& html, size_t pos, Tag& tag)
{
	size_t i = pos + 1;
	size_t n = html.size();
	tag = Tag();
	if (i < n && html[i] == '/') {
		tag.name = "/";
		++i;
	}
	size_t nameStart = i;
	while (i < n && IsNameChar(html[i]))
		++i;
	if (i == nameStart)
		return std::string::npos;
	tag.name += ToLower(html.substr(nameStart, i - nameStart));
	while (i < n) {
		while (i < n && (IsSpace(html[i]) || html[i] == '/')) {
			if (html[i] == '/')
				tag.selfClosing = true;
			++i;
		}
		if (i >= n)
			return std::string::npos;
		if (html[i] == '>')
			return i + 1;
		tag.selfClosing = false;
		Attribute attr;
		attr.quote = 0;
		attr.hasValue = false;
		size_t attrStart = i;
		while (i < n && IsNameChar(html[i]))
			++i;
		if (i == attrStart) {
			// stray quote or '<' inside the tag: skip it
			++i;
			continue;
		}
		attr.name = ToLower(html.substr(attrStart, i - attrStart));
		size_t j = i;
		while (j < n && IsSpace(html[j]))
			++j;
		if (j < n && html[j] == '=') {
			++j;
			while (j < n && IsSpace(html[j]))
				++j;
			attr.hasValue = true;
			if (j < n && (html[j] == '"' || html[j] == '\'')) {
				attr.quote = html[j];
				size_t close = html.find(attr.quote, j + 1);
				if (close == std::string::npos)
					return std::string::npos;
				attr.value = html.substr(j + 1, close - j - 1);
				i = close + 1;
			} else {
				size_t valueStart = j;
				while (j < n && !IsSpace(html[j]) && html[j] != '>')
					++j;
				attr.value = html.substr(valueStart, j - valueStart);
				i = j;
			}
		}
		tag.attributes.push_back(attr);
	}
	return std::string::npos;
}

std::string
SerializeTag(const Tag& tag)
{
	std::string out = "<" + tag.name;
	for (size_t i = 0; i < tag.attributes.size(); ++i) {
		const Attribute& attr = tag.attributes[i];
		out += " " + attr.name;
		if (!attr.hasValue)
			continue;
		char quote = attr.quote ? attr.quote : '"';
		out += "=";
		out += quote;
		out += attr.value;
		out += quote;
	}
	if (tag.selfClosing)
		out += " /";
	out += ">";
	return out;
}

std::string
DataUrl(const InlinePart& part)
{
	std::string mimeType = part.mimeType.empty() ? "application/octet-stream" : part.mimeType;
	return "data:" + mimeType + ";base64," + Base64(part.data);
}

// replaces "cid:..." by a data URL, if the part is known
std::string
ResolveCid(const std::string& value, const InlinePartMap& parts)
{
	std::string trimmed = Trim(value);
	if (!StartsWithAt(trimmed, 0, "cid:"))
		return value;
	InlinePartMap::const_iterator it = parts.find(trimmed.substr(4));
	if (it == parts.end())
		return value;
	return DataUrl(it->second);
}

// rewrites url(cid:...) and counts remote url(...) / @import in CSS text
std::string
ProcessCss(const std::string& css, const InlinePartMap& parts, int& remoteCount)
{
	std::string out;
	size_t pos = 0;
	while (true) {
		size_t urlPos = IFind(css, "url(", pos);
		size_t importPos = IFind(css, "@import", pos);
		if (importPos < urlPos) {
			size_t q = importPos + 7;
			while (q < css.size() && IsSpace(css[q]))
				++q;
			if (q < css.size() && (css[q] == '"' || css[q] == '\'')) {
				size_t close = css.find(css[q], q + 1);
				if (close != std::string::npos && IsRemoteUrl(css.substr(q + 1, close - q - 1)))
					++remoteCount;
			}
			out += css.substr(pos, importPos + 7 - pos);
			pos = importPos + 7;
			continue;
		}
		if (urlPos == std::string::npos)
			break;
		size_t start = urlPos + 4;
		size_t close = css.find(')', start);
		if (close == std::string::npos)
			break;
		std::string arg = Trim(css.substr(start, close - start));
		if (arg.size() >= 2 && (arg[0] == '"' || arg[0] == '\'') && arg[arg.size() - 1] == arg[0])
			arg = arg.substr(1, arg.size() - 2);
		out += css.substr(pos, start - pos);
		if (IsRemoteUrl(arg))
			++remoteCount;
		std::string resolved = ResolveCid(arg, parts);
		if (resolved != arg)
			out += resolved;
		else
			out += css.substr(start, close - start);
		pos = close;
	}
	out += css.substr(pos);
	return out;
}

bool
IsResourceAttribute(const std::string& name)
{
	return name == "src" || name == "background" || name == "href" || name == "srcset"
		|| name == "poster" || name == "data" || name == "lowsrc" || name == "dynsrc"
		|| name == "longdesc";
}

// raw-text elements whose content is not markup
bool
IsRawTextElement(const std::string& name)
{
	return name == "style" || name == "script" || name == "textarea" || name == "title"
		|| name == "xmp";
}

}  // namespace

std::string
NormalizeContentId(const std::string& headerValue)
{
	std::string id = Trim(headerValue);
	if (!id.empty() && id[0] == '<')
		id.erase(0, 1);
	if (!id.empty() && id[id.size() - 1] == '>')
		id.erase(id.size() - 1);
	return Trim(id);
}

std::vector<std::string>
ReferencedContentIds(const std::string& html)
{
	std::vector<std::string> ids;
	std::set<std::string> seen;
	size_t pos = 0;
	while ((pos = IFind(html, "cid:", pos)) != std::string::npos) {
		pos += 4;
		size_t end = pos;
		while (end < html.size() && !IsSpace(html[end]) && html[end] != '"' && html[end] != '\''
			&& html[end] != ')' && html[end] != '>')
			++end;
		std::string id = html.substr(pos, end - pos);
		if (!id.empty() && seen.insert(id).second)
			ids.push_back(id);
		pos = end;
	}
	return ids;
}

std::string
DeclaredCharset(const std::string& html)
{
	// a <meta> after this many bytes would be unusual (HTML5 stops at 1024)
	const size_t kScanLimit = 16384;
	size_t limit = std::min(html.size(), kScanLimit);
	size_t pos = 0;
	while ((pos = html.find('<', pos)) != std::string::npos && pos < limit) {
		if (StartsWithAt(html, pos, "<!--")) {
			size_t end = html.find("-->", pos + 4);
			if (end == std::string::npos)
				break;
			pos = end + 3;
			continue;
		}
		Tag tag;
		size_t end = ParseTag(html, pos, tag);
		if (end == std::string::npos) {
			++pos;
			continue;
		}
		if (tag.name == "body")
			break;
		if (tag.name == "meta") {
			std::string charset;
			bool contentType = false;
			std::string content;
			for (size_t i = 0; i < tag.attributes.size(); ++i) {
				const Attribute& attr = tag.attributes[i];
				if (attr.name == "charset")
					charset = attr.value;
				else if (attr.name == "http-equiv")
					contentType = ToLower(Trim(attr.value)) == "content-type";
				else if (attr.name == "content")
					content = attr.value;
			}
			if (charset.empty() && contentType) {
				std::string lower = ToLower(content);
				size_t at = lower.find("charset");
				if (at != std::string::npos) {
					at = lower.find_first_not_of(" \t", at + 7);
					if (at != std::string::npos && lower[at] == '=') {
						size_t start = lower.find_first_not_of(" \t\"'", at + 1);
						if (start != std::string::npos) {
							size_t stop = lower.find_first_of(" \t;\"'", start);
							charset = lower.substr(start, stop == std::string::npos
															  ? std::string::npos
															  : stop - start);
						}
					}
				}
			}
			charset = ToLower(Trim(charset));
			if (!charset.empty()) {
				if (charset.compare(0, 6, "utf-16") == 0)
					return "utf-8";
				return charset;
			}
		}
		pos = end;
	}
	return "";
}

Prepared
Prepare(const std::string& html, const InlinePartMap& parts, bool allowRemote)
{
	Prepared result;
	result.remoteCount = 0;
	std::string body;
	body.reserve(html.size() + 256);
	size_t insertPos = 0;
	size_t pos = 0;
	size_t n = html.size();
	while (pos < n) {
		size_t lt = html.find('<', pos);
		if (lt == std::string::npos) {
			body += html.substr(pos);
			break;
		}
		body += html.substr(pos, lt - pos);
		if (html.compare(lt, 4, "<!--") == 0) {
			size_t end = html.find("-->", lt + 4);
			end = (end == std::string::npos) ? n : end + 3;
			body += html.substr(lt, end - lt);
			pos = end;
			continue;
		}
		if (StartsWithAt(html, lt, "<!doctype")) {
			size_t end = html.find('>', lt);
			end = (end == std::string::npos) ? n : end + 1;
			body += html.substr(lt, end - lt);
			if (Trim(body.substr(0, body.size() - (end - lt))).empty())
				insertPos = body.size();
			pos = end;
			continue;
		}
		Tag tag;
		size_t end = ParseTag(html, lt, tag);
		if (end == std::string::npos) {
			body += "&lt;";
			pos = lt + 1;
			continue;
		}
		pos = end;
		if (tag.name == "meta") {
			bool drop = false;
			for (size_t i = 0; i < tag.attributes.size(); ++i) {
				// a policy of the mail's own would outlive it in the WebKit
				// view and restrict the next mails
				if (tag.attributes[i].name == "http-equiv"
					&& (ToLower(Trim(tag.attributes[i].value)) == "refresh"
						|| ToLower(Trim(tag.attributes[i].value)) == "content-security-policy"))
					drop = true;
			}
			if (drop)
				continue;
		}
		bool isLink = tag.name == "a" || tag.name == "area";
		std::vector<Attribute> kept;
		for (size_t i = 0; i < tag.attributes.size(); ++i) {
			Attribute attr = tag.attributes[i];
			if (attr.name == "target" || attr.name == "formaction" || attr.name == "ping")
				continue;
			if (attr.hasValue && IsResourceAttribute(attr.name) && !isLink) {
				if (IsRemoteUrl(attr.value))
					++result.remoteCount;
				else if (attr.name != "srcset")
					attr.value = ResolveCid(attr.value, parts);
				if (attr.name == "srcset" && attr.value.find("://") != std::string::npos
					&& !IsRemoteUrl(attr.value))
					++result.remoteCount;
			}
			if (attr.hasValue && attr.name == "style") {
				attr.value = ProcessCss(attr.value, parts, result.remoteCount);
			}
			kept.push_back(attr);
		}
		tag.attributes = kept;
		body += SerializeTag(tag);
		if (IsRawTextElement(tag.name) && !tag.selfClosing) {
			std::string closeTag = "</" + tag.name;
			size_t close = IFind(html, closeTag.c_str(), pos);
			if (close == std::string::npos)
				close = n;
			std::string content = html.substr(pos, close - pos);
			if (tag.name == "style")
				content = ProcessCss(content, parts, result.remoteCount);
			body += content;
			pos = close;
		}
	}
	std::string meta = std::string("<meta http-equiv=\"Content-Security-Policy\" content=\"")
		+ (allowRemote ? kCspRemote : kCspBlocked) + "\">";
	result.html = body.substr(0, insertPos) + meta + body.substr(insertPos);
	return result;
}

std::string
ToText(const std::string& html)
{
	std::string out;
	size_t pos = 0;
	size_t n = html.size();
	int preDepth = 0;
	bool pendingSpace = false;
	while (pos < n) {
		char c = html[pos];
		if (c == '<') {
			if (html.compare(pos, 4, "<!--") == 0) {
				size_t end = html.find("-->", pos + 4);
				pos = (end == std::string::npos) ? n : end + 3;
				continue;
			}
			if (html.compare(pos, 2, "<!") == 0 || html.compare(pos, 2, "<?") == 0) {
				size_t end = html.find('>', pos);
				pos = (end == std::string::npos) ? n : end + 1;
				continue;
			}
			Tag tag;
			size_t end = ParseTag(html, pos, tag);
			if (end == std::string::npos) {
				out += '<';
				++pos;
				continue;
			}
			pos = end;
			const std::string& name = tag.name;
			if (name == "head" || name == "style" || name == "script" || name == "title") {
				std::string closeTag = "</" + name;
				size_t close = IFind(html, closeTag.c_str(), pos);
				if (close == std::string::npos)
					break;
				size_t closeEnd = html.find('>', close);
				pos = (closeEnd == std::string::npos) ? n : closeEnd + 1;
				continue;
			}
			std::string base = (name[0] == '/') ? name.substr(1) : name;
			if (base == "pre")
				preDepth += (name[0] == '/') ? -1 : 1;
			if (preDepth < 0)
				preDepth = 0;
			if (base == "br") {
				out += '\n';
				pendingSpace = false;
			} else if (base == "p" || base == "div" || base == "tr" || base == "table"
				|| base == "h1" || base == "h2" || base == "h3" || base == "h4" || base == "h5"
				|| base == "h6" || base == "blockquote" || base == "ul" || base == "ol"
				|| base == "pre" || base == "hr" || base == "section" || base == "article"
				|| base == "header" || base == "footer") {
				if (!out.empty() && out[out.size() - 1] != '\n')
					out += '\n';
				if (base == "p" || base[0] == 'h' || base == "table")
					out += '\n';
				if (base == "hr" && name[0] != '/')
					out += "----------\n";
				pendingSpace = false;
			} else if (base == "li" && name[0] != '/') {
				if (!out.empty() && out[out.size() - 1] != '\n')
					out += '\n';
				out += "* ";
				pendingSpace = false;
			} else if ((base == "td" || base == "th") && name[0] == '/') {
				pendingSpace = true;
			} else if (base == "img" && name[0] != '/') {
				for (size_t i = 0; i < tag.attributes.size(); ++i) {
					if (tag.attributes[i].name == "alt" && !Trim(tag.attributes[i].value).empty()) {
						if (pendingSpace && !out.empty() && out[out.size() - 1] != '\n')
							out += ' ';
						out += "[" + Trim(tag.attributes[i].value) + "]";
						pendingSpace = false;
					}
				}
			}
			continue;
		}
		if (IsSpace(c) && !preDepth) {
			pendingSpace = true;
			++pos;
			continue;
		}
		if (pendingSpace && !out.empty() && out[out.size() - 1] != '\n')
			out += ' ';
		pendingSpace = false;
		if (c == '&') {
			std::string decoded;
			size_t used = DecodeEntity(html, pos, decoded);
			if (used) {
				out += decoded;
				pos += used;
				continue;
			}
		}
		out += (c == '\r') ? '\n' : c;
		++pos;
	}
	// trim trailing spaces of lines and collapse runs of blank lines:
	std::string result;
	int newlines = 0;
	size_t lineStart = 0;
	while (lineStart <= out.size()) {
		size_t lineEnd = out.find('\n', lineStart);
		if (lineEnd == std::string::npos)
			lineEnd = out.size();
		std::string line = out.substr(lineStart, lineEnd - lineStart);
		while (!line.empty() && IsSpace(line[line.size() - 1]))
			line.erase(line.size() - 1);
		if (line.empty())
			++newlines;
		else {
			if (!result.empty())
				result += (newlines > 0) ? "\n\n" : "\n";
			result += line;
			newlines = 0;
		}
		lineStart = lineEnd + 1;
	}
	if (!result.empty())
		result += '\n';
	return result;
}

std::string
EscapeText(const std::string& text)
{
	std::string out;
	out.reserve(text.size() + 16);
	for (size_t i = 0; i < text.size(); ++i) {
		switch (text[i]) {
			case '&':
				out += "&amp;";
				break;
			case '<':
				out += "&lt;";
				break;
			case '>':
				out += "&gt;";
				break;
			case '"':
				out += "&quot;";
				break;
			default:
				out += text[i];
		}
	}
	return out;
}

std::string
Base64(const std::string& data)
{
	static const char* const kTable
		= "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	std::string out;
	out.reserve((data.size() + 2) / 3 * 4);
	size_t n = data.size();
	for (size_t i = 0; i < n; i += 3) {
		unsigned long v = static_cast<unsigned long>(static_cast<unsigned char>(data[i])) << 16;
		if (i + 1 < n)
			v |= static_cast<unsigned long>(static_cast<unsigned char>(data[i + 1])) << 8;
		if (i + 2 < n)
			v |= static_cast<unsigned char>(data[i + 2]);
		out += kTable[(v >> 18) & 63];
		out += kTable[(v >> 12) & 63];
		out += (i + 1 < n) ? kTable[(v >> 6) & 63] : '=';
		out += (i + 2 < n) ? kTable[v & 63] : '=';
	}
	return out;
}

}  // namespace mailhtml
