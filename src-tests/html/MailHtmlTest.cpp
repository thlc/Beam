#include "BmMailHtml.h"

#include <cstdio>
#include <string>

using namespace mailhtml;

static int gFailures = 0;

#define CHECK(cond) \
	do { \
		if (!(cond)) { \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
			++gFailures; \
		} \
	} while (0)

static bool
Contains(const std::string& haystack, const std::string& needle)
{
	return haystack.find(needle) != std::string::npos;
}

static void
TestCspPlacement()
{
	InlinePartMap parts;
	Prepared p = Prepare("<p>hi</p>", parts, false);
	CHECK(p.html.compare(0, 52, "<meta http-equiv=\"Content-Security-Policy\" content=\"") == 0);
	CHECK(Contains(p.html, "default-src 'none'; img-src data:;"));
	CHECK(Contains(p.html, "<p>hi</p>"));

	p = Prepare("  <!DOCTYPE html>\n<html><body>x</body></html>", parts, false);
	CHECK(p.html.compare(0, 17, "  <!DOCTYPE html>") == 0);
	CHECK(p.html.compare(17, 10, "<meta http") == 0);

	p = Prepare("<p>x</p>", parts, true);
	CHECK(Contains(p.html, "img-src data: http: https:"));
	CHECK(!Contains(p.html, "script-src"));
	CHECK(Contains(p.html, "default-src 'none'"));
}

static void
TestRemoteCounting()
{
	InlinePartMap parts;
	std::string html = "<link rel=stylesheet href=\"http://t.example/a.css\">"
					   "<img src='https://t.example/p.gif'><img src=//t.example/q.gif>"
					   "<td background=\"http://t.example/bg.png\">"
					   "<div style=\"background:url( 'http://t.example/s.png' )\">"
					   "<style>@import \"https://t.example/i.css\"; b{background:url(http://t.example/u.png)}</style>"
					   "<a href=\"https://example.com/\">link</a>"
					   "<img src=\"data:image/gif;base64,AAAA\">";
	Prepared p = Prepare(html, parts, false);
	CHECK(p.remoteCount == 7);
	CHECK(Contains(p.html, "<a href=\"https://example.com/\">link</a>"));
}

static void
TestCidAndRewrites()
{
	InlinePartMap parts;
	parts["logo@x"] = InlinePart{"image/png", "abc"};
	std::string html = "<img src=\"cid:logo@x\" alt=logo><img src=\"cid:missing\">"
					   "<div style=\"background:url(cid:logo@x)\"></div>"
					   "<a href=\"https://e.com/\" target=\"_blank\" ping=\"http://t/\">x</a>"
					   "<meta http-equiv=\"Refresh\" content=\"0; url=http://t/\">"
					   "<meta http-equiv='content-security-policy' content=\"style-src 'none'\">"
					   "<script>if (a<b) document.write('<img src=x>')</script>";
	Prepared p = Prepare(html, parts, false);
	CHECK(Contains(p.html, "<img src=\"data:image/png;base64,YWJj\" alt=\"logo\">"));
	CHECK(Contains(p.html, "<img src=\"cid:missing\">"));
	CHECK(Contains(p.html, "background:url(data:image/png;base64,YWJj)"));
	CHECK(Contains(p.html, "<a href=\"https://e.com/\">x</a>"));
	CHECK(!Contains(p.html, "Refresh"));
	CHECK(!Contains(p.html, "style-src 'none'"));
	CHECK(Contains(p.html, "<script>if (a<b) document.write('<img src=x>')</script>"));
	CHECK(p.remoteCount == 0);

	std::vector<std::string> ids = ReferencedContentIds(html);
	CHECK(ids.size() == 2 && ids[0] == "logo@x" && ids[1] == "missing");
	CHECK(NormalizeContentId("  <logo@x> ") == "logo@x");
}

static void
TestMalformed()
{
	InlinePartMap parts;
	Prepared p = Prepare("a < b and <img src=\"unterminated", parts, false);
	CHECK(Contains(p.html, "a &lt; b and &lt;img"));
	p = Prepare("", parts, false);
	CHECK(Contains(p.html, "Content-Security-Policy"));
	p = Prepare("<!-- <img src=http://t/> --><p>x", parts, false);
	CHECK(p.remoteCount == 0);
	CHECK(ToText("<").size() <= 2);
}

static void
TestToText()
{
	std::string html = "<html><head><title>T</title><style>p{}</style></head><body>"
					   "<p>Hello&nbsp;<b>w&ouml;rld</b> &amp; you</p><p>Line&#160;2<br>Line 3</p>"
					   "<ul><li>one</li><li>two</li></ul><pre>  keep   spaces\n  here</pre>"
					   "<img src=x alt=\"Logo\"> caf&#xE9; &euro;</body></html>";
	std::string text = ToText(html);
	CHECK(Contains(text, "Hello w"));
	CHECK(Contains(text, "& you\n\nLine 2\nLine 3"));
	CHECK(Contains(text, "* one\n* two"));
	CHECK(Contains(text, "  keep   spaces\n  here"));
	CHECK(Contains(text, "[Logo] caf\xC3\xA9 \xE2\x82\xAC"));
	CHECK(!Contains(text, "p{}"));
	CHECK(!Contains(text, "T\n"));
}

static void
TestEscapeAndBase64()
{
	CHECK(EscapeText("<a & \"b\">") == "&lt;a &amp; &quot;b&quot;&gt;");
	CHECK(Base64("") == "");
	CHECK(Base64("f") == "Zg==");
	CHECK(Base64("fo") == "Zm8=");
	CHECK(Base64("foo") == "Zm9v");
	CHECK(Base64(std::string("\xff\x00\x10", 3)) == "/wAQ");
}

static void
TestDeclaredCharset()
{
	CHECK(DeclaredCharset("<html><head><meta charset=\"ISO-8859-15\"></head>") == "iso-8859-15");
	CHECK(DeclaredCharset("<meta http-equiv=\"Content-Type\" content=\"text/html; charset=windows-1252\">")
		  == "windows-1252");
	CHECK(DeclaredCharset("<META HTTP-EQUIV=content-type CONTENT='text/html;charset = \"koi8-r\"'>")
		  == "koi8-r");
	CHECK(DeclaredCharset("<meta charset=utf-16le>") == "utf-8");
	CHECK(DeclaredCharset("<!-- <meta charset=big5> --><p>x") == "");
	CHECK(DeclaredCharset("<body><meta charset=big5>") == "");
	CHECK(DeclaredCharset("<meta name=viewport content=\"width=device-width\">") == "");
	CHECK(DeclaredCharset("<meta http-equiv=refresh content=\"0; charset=x\">") == "");
	CHECK(DeclaredCharset("no markup at all") == "");
}

int
main()
{
	TestDeclaredCharset();
	TestCspPlacement();
	TestRemoteCounting();
	TestCidAndRewrites();
	TestMalformed();
	TestToText();
	TestEscapeAndBase64();
	if (gFailures) {
		fprintf(stderr, "%d failure(s)\n", gFailures);
		return 1;
	}
	printf("MailHtmlTest: all tests passed\n");
	return 0;
}
