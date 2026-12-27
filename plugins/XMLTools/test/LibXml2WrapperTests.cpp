// The libxml2 engine, which stands in for MSXML in the Qt port

#include <gtest/gtest.h>

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include "Config.h"
#include "LibXml2Wrapper.h"

namespace
{
	class Engine : public testing::Test
	{
	protected:
		QTemporaryDir _folder;

		void SetUp() override
		{
			ASSERT_TRUE(_folder.isValid());
			config.doPreventXXE = true;
			config.doAllowHuge = false;
			msxmloptions = {};
		}

		std::wstring path(const char* name) const { return _folder.filePath(QString::fromUtf8(name)).toStdWString(); }

		void write(const char* name, const QByteArray& content) const
		{
			const QString file = QString::fromStdWString(path(name));
			ASSERT_TRUE(QDir().mkpath(QFileInfo(file).path()));
			QFile out(file);
			ASSERT_TRUE(out.open(QIODevice::WriteOnly));
			ASSERT_EQ(out.write(content), content.size());
		}

		LibXml2Wrapper engine(const std::string& xml) const { return LibXml2Wrapper(xml.data(), xml.size(), path("document.xml")); }
	};

	using namespace std::string_literals;

	bool contains(const std::wstring& text, const std::wstring& part) { return text.find(part) != std::wstring::npos; }

	std::string narrow(const std::wstring& text) { return QString::fromStdWString(text).toStdString(); }

	// The errors as "line:column reason" lines
	std::string shown(LibXml2Wrapper& engine)
	{
		std::string result;
		for (const ErrorEntryType& error : engine.getLastErrors())
		{
			if (error.positioned)
				result += std::to_string(error.line) + ':' + std::to_string(error.linepos) + ' ';
			result += narrow(error.reason) + '\n';
		}
		return result;
	}

	std::string shown(const std::vector<XPathResultEntryType>& results)
	{
		std::string text;
		for (const XPathResultEntryType& result : results)
			text += narrow(result.type + L'|' + result.name + L'|' + result.value) + '\n';
		return text;
	}

	constexpr const char* noteSchema = R"(<xs:schema xmlns:xs="http://www.w3.org/2001/XMLSchema">
<xs:element name="note"><xs:complexType><xs:sequence>
<xs:element name="to" type="xs:string"/><xs:element name="count" type="xs:int" maxOccurs="unbounded"/>
</xs:sequence></xs:complexType></xs:element>
</xs:schema>)";
}

TEST_F(Engine, syntax)
{
	EXPECT_TRUE(engine("<a><b/>\xC3\xA4</a>").checkSyntax());
	// The text of an editor is UTF-8, whatever the first line says
	EXPECT_TRUE(engine("<?xml version=\"1.0\" encoding=\"ISO-8859-1\"?><a>\xC3\xA4</a>").checkSyntax());
	EXPECT_TRUE(engine("<?xml version=\"1.0\" encoding=\"UTF-16\"?><a/>").checkSyntax());
	EXPECT_TRUE(engine("<!DOCTYPE a SYSTEM \"missing.dtd\"><a>&unknown;</a>").checkSyntax());
}

TEST_F(Engine, syntaxErrors)
{
	LibXml2Wrapper mismatch = engine("<a>\r\n  <b>text</c>\r\n</a>");
	EXPECT_FALSE(mismatch.checkSyntax());
	ASSERT_FALSE(mismatch.getLastErrors().empty());
	const ErrorEntryType error = mismatch.getLastErrors().front();
	EXPECT_TRUE(error.positioned);
	EXPECT_EQ(error.line, 2u);
	EXPECT_GE(error.linepos, 10u);
	EXPECT_LE(error.linepos, 14u);
	EXPECT_EQ(error.filepos, 5u + error.linepos);
	EXPECT_TRUE(contains(error.reason, L"mismatch")) << narrow(error.reason);

	for (const char* xml : {"", "  \n", "text", "<a>", "<a></a><b/>", "<a b=c/>", "<a b='1' b='2'/>", "<p:a/>", "<a>&nothing;</a>", "<a>&</a>", "<a>\xFF</a>"})
	{
		LibXml2Wrapper wrong = engine(xml);
		EXPECT_FALSE(wrong.checkSyntax()) << xml;
		EXPECT_FALSE(wrong.getLastErrors().empty()) << xml;
	}

	msxmloptions.multipleErrorMessages = 0;
	LibXml2Wrapper one = engine("<a><b></c></d></a>");
	EXPECT_FALSE(one.checkSyntax());
	EXPECT_EQ(one.getLastErrors().size(), 1u);
}

// libxml2 itself only keeps the lines up to 65535
TEST_F(Engine, errorInALongDocument)
{
	const std::string xml = "<a>" + std::string(100000, '\n') + "  <b></c></a>";
	LibXml2Wrapper wrong = engine(xml);
	EXPECT_FALSE(wrong.checkSyntax());
	EXPECT_EQ(wrong.getLastErrors().front().line, 100001u);

	write("a.xsd", "<xs:schema xmlns:xs='http://www.w3.org/2001/XMLSchema'><xs:element name='a' type='xs:string'/></xs:schema>");
	LibXml2Wrapper invalid = engine("<a>" + std::string(100000, '\n') + "  <b/></a>");
	EXPECT_FALSE(invalid.checkValidity(path("a.xsd")));
	EXPECT_EQ(invalid.getLastErrors().front().line, 1u);
}

TEST_F(Engine, positionsInCharacters)
{
	const std::string xml = "<\xC3\xA4>\n\xC3\xA4\xC3\xB6 & </\xC3\xA4>";
	LibXml2Wrapper bytes(xml.data(), xml.size());
	LibXml2Wrapper characters(xml.data(), xml.size(), L"", true);
	EXPECT_FALSE(bytes.checkSyntax());
	EXPECT_FALSE(characters.checkSyntax());
	EXPECT_EQ(bytes.getLastErrors().front().linepos, characters.getLastErrors().front().linepos + 2);
	EXPECT_EQ(bytes.getLastErrors().front().filepos, characters.getLastErrors().front().filepos + 3);
}

TEST_F(Engine, limits)
{
	msxmloptions.maxElementDepth = 3;
	EXPECT_TRUE(engine("<a><b><c/></b></a>").checkSyntax());
	LibXml2Wrapper deep = engine("<a><b>\n<c><d/></c></b></a>");
	EXPECT_FALSE(deep.checkSyntax());
	EXPECT_EQ(deep.getLastErrors().size(), 1u) << shown(deep);
	EXPECT_EQ(deep.getLastErrors().front().line, 2u);

	msxmloptions = {};
	msxmloptions.maxXMLSize = 1;
	EXPECT_TRUE(engine("<a>" + std::string(900, ' ') + "</a>").checkSyntax());
	EXPECT_FALSE(engine("<a>" + std::string(1100, ' ') + "</a>").checkSyntax());

	msxmloptions = {};
	msxmloptions.prohibitDTD = 1;
	EXPECT_TRUE(engine("<a/>").checkSyntax());
	LibXml2Wrapper dtd = engine("<!DOCTYPE a [<!ELEMENT a EMPTY>]><a/>");
	EXPECT_FALSE(dtd.checkSyntax());
	EXPECT_TRUE(contains(dtd.getLastErrors().front().reason, L"DTD is prohibited")) << shown(dtd);
}

TEST_F(Engine, hugeText)
{
	const std::string xml = "<a b='" + std::string(11000000, 'x') + "'/>";
	EXPECT_FALSE(engine(xml).checkSyntax());
	config.doAllowHuge = true;
	EXPECT_TRUE(engine(xml).checkSyntax());
}

TEST_F(Engine, chosenSchema)
{
	write("a folder/note #1 50%.xsd", noteSchema);
	const std::wstring schema = path("a folder/note #1 50%.xsd");

	LibXml2Wrapper valid = engine("<note><to>x</to><count>1</count></note>");
	EXPECT_TRUE(valid.checkValidity(schema)) << shown(valid);
	EXPECT_TRUE(valid.checkValidity(L"a folder/note #1 50%.xsd")) << shown(valid); // from the document's folder

	LibXml2Wrapper invalid = engine("<note><to>x</to>\n<count>1</count><count>one</count>\n<count\n  a='>'>1</count></note>");
	EXPECT_FALSE(invalid.checkValidity(schema));
	const std::vector<ErrorEntryType> errors = invalid.getLastErrors();
	ASSERT_GE(errors.size(), 2u) << shown(invalid);
	EXPECT_EQ(errors.front().line, 2u);
	EXPECT_EQ(errors.front().linepos, 17u) << shown(invalid); // the second <count> of the line
	EXPECT_TRUE(contains(errors.front().reason, L"'one' is not a valid value")) << shown(invalid);
	EXPECT_EQ(errors.back().line, 3u) << shown(invalid);
	EXPECT_EQ(errors.back().linepos, 1u) << shown(invalid);

	EXPECT_FALSE(valid.checkValidity(schema, L"urn:other"));
	EXPECT_TRUE(contains(valid.getLastErrors().front().reason, L"Invalid schema or missing namespace.")) << shown(valid);
	EXPECT_FALSE(valid.checkValidity(path("missing.xsd")));
	EXPECT_TRUE(contains(valid.getLastErrors().front().reason, L"missing.xsd")) << shown(valid);

	write("broken.xsd", "<xs:schema xmlns:xs='http://www.w3.org/2001/XMLSchema'>\n<xs:element></xs:schema>");
	EXPECT_FALSE(valid.checkValidity(path("broken.xsd")));
	EXPECT_TRUE(contains(valid.getLastErrors().front().reason, L"The referenced schema is detected as being invalid.")) << shown(valid);
	EXPECT_TRUE(contains(valid.getLastErrors().front().reason, L"broken.xsd, line 2")) << shown(valid);

	write("wrong.xsd", "<xs:schema xmlns:xs='http://www.w3.org/2001/XMLSchema'>\n<xs:element name='note' type='nothing'/></xs:schema>");
	EXPECT_FALSE(valid.checkValidity(path("wrong.xsd")));
	EXPECT_TRUE(contains(valid.getLastErrors().front().reason, L"wrong.xsd, line 2")) << shown(valid);
}

// Which an old libxml2 does not take
TEST_F(Engine, whiteSpaceAroundValues)
{
	write("v.xsd", R"(<xs:schema xmlns:xs="http://www.w3.org/2001/XMLSchema">
<xs:simpleType name="small"><xs:restriction base="xs:int"><xs:maxInclusive value="9"/></xs:restriction></xs:simpleType>
<xs:simpleType name="word"><xs:restriction base="xs:string"><xs:pattern value="[a-z]+"/></xs:restriction></xs:simpleType>
<xs:simpleType name="color"><xs:restriction base="xs:string"><xs:enumeration value="red"/></xs:restriction></xs:simpleType>
<xs:element name="v"><xs:complexType><xs:choice maxOccurs="unbounded"><xs:element name="n" type="xs:int"/><xs:element name="d" type="xs:date"/>
<xs:element name="s" type="small"/><xs:element name="w" type="word"/><xs:element name="c" type="color"/></xs:choice><xs:attribute name="a" type="xs:int"/></xs:complexType></xs:element>
</xs:schema>)");
	const std::wstring schema = path("v.xsd");
	LibXml2Wrapper valid = engine("<v a=' 1 '><n>\n2</n><n> 3 </n><d>2026-12-27\n</d><s>\t9\n</s><w>x</w><c>red</c></v>");
	EXPECT_TRUE(valid.checkValidity(schema)) << shown(valid);
	for (const char* wrong : {"<v><n> x </n></v>", "<v><n> 2 3 </n></v>", "<v><s> 10 </s></v>", "<v><w> x </w></v>", "<v><c>\nred</c></v>", "<v><n> </n></v>", "<v a=' x '><n>1</n></v>", "<v><n>1</n><w>X</w><c> </c></v>"})
		EXPECT_FALSE(engine(wrong).checkValidity(schema)) << wrong;
	LibXml2Wrapper mixed = engine("<v><n> 1 </n>\n<n> one </n></v>");
	EXPECT_FALSE(mixed.checkValidity(schema));
	ASSERT_EQ(mixed.getLastErrors().size(), 1u) << shown(mixed);
	EXPECT_EQ(mixed.getLastErrors().front().line, 2u);
}

TEST_F(Engine, schemasOfTheDocument)
{
	write("note.xsd", noteSchema);
	const auto note = [](const std::string& location, const std::string& count)
	{
		return "<note xmlns:xsi='http://www.w3.org/2001/XMLSchema-instance' xsi:noNamespaceSchemaLocation='" + location + "'><to/><count>" + count + "</count></note>";
	};
	LibXml2Wrapper valid = engine(note("note.xsd", "2"));
	EXPECT_TRUE(valid.checkValidity()) << shown(valid);
	EXPECT_TRUE(engine(note("file://" + narrow(path("note.xsd")), "2")).checkValidity());
	EXPECT_FALSE(engine(note("note.xsd", "two")).checkValidity());

	// Not downloaded, and told so
	LibXml2Wrapper remote = engine(note("http://example.com/note.xsd", "2"));
	EXPECT_FALSE(remote.checkValidity());
	EXPECT_TRUE(contains(remote.getLastErrors().front().reason, L"\"http://example.com/note.xsd\" is not on this computer")) << shown(remote);
	LibXml2Wrapper missing = engine(note("nothing.xsd", "2"));
	EXPECT_FALSE(missing.checkValidity());
	EXPECT_TRUE(contains(missing.getLastErrors().front().reason, L"nothing.xsd")) << shown(missing);

	// Two namespaces, and a schema that includes another
	write("sub/types.xsd", "<xs:schema xmlns:xs='http://www.w3.org/2001/XMLSchema'><xs:simpleType name='small'><xs:restriction base='xs:int'><xs:maxInclusive value='9'/></xs:restriction></xs:simpleType></xs:schema>");
	write("sub/a.xsd", "<xs:schema xmlns:xs='http://www.w3.org/2001/XMLSchema' targetNamespace='urn:a' xmlns='urn:a'><xs:include schemaLocation='types.xsd'/>"
		"<xs:element name='a'><xs:complexType><xs:sequence><xs:element name='n' type='small'/><xs:any namespace='##other' processContents='strict'/></xs:sequence></xs:complexType></xs:element></xs:schema>");
	write("b.xsd", "<xs:schema xmlns:xs='http://www.w3.org/2001/XMLSchema' targetNamespace='urn:b'><xs:element name='b' type='xs:date'/></xs:schema>");
	const auto two = [](const std::string& n, const std::string& b)
	{
		return "<a:a xmlns:a='urn:a' xmlns:b='urn:b' xmlns:xsi='http://www.w3.org/2001/XMLSchema-instance'\n xsi:schemaLocation='urn:a sub/a.xsd\n urn:b b.xsd'><n>" + n + "</n><b:b>" + b + "</b:b></a:a>";
	};
	LibXml2Wrapper both = engine(two("3", "2026-12-27"));
	EXPECT_TRUE(both.checkValidity()) << shown(both);
	LibXml2Wrapper wrongIncluded = engine(two("12", "2026-12-27"));
	EXPECT_FALSE(wrongIncluded.checkValidity());
	EXPECT_EQ(wrongIncluded.getLastErrors().front().line, 3u) << shown(wrongIncluded);
	EXPECT_FALSE(engine(two("3", "today")).checkValidity());
	EXPECT_TRUE(both.checkValidity(path("sub/a.xsd"), L"urn:a") || !both.getLastErrors().empty());
}

TEST_F(Engine, dtd)
{
	const std::string internal = "<!DOCTYPE a [<!ELEMENT a (b+)><!ELEMENT b EMPTY><!ATTLIST b id ID #REQUIRED>]>\n";
	LibXml2Wrapper valid = engine(internal + "<a><b id='x'/></a>");
	EXPECT_TRUE(valid.checkValidity()) << shown(valid);
	LibXml2Wrapper invalid = engine(internal + "<a><b id='x'/>\n<b/></a>");
	EXPECT_FALSE(invalid.checkValidity());
	ASSERT_EQ(invalid.getLastErrors().size(), 1u) << shown(invalid);
	EXPECT_EQ(invalid.getLastErrors().front().line, 3u) << shown(invalid);
	EXPECT_EQ(invalid.getLastErrors().front().linepos, 1u) << shown(invalid);

	// Its own DTD is read with "Prevent XXE" too
	write("a.dtd", "<!ELEMENT a (b)><!ELEMENT b (#PCDATA)>");
	LibXml2Wrapper external = engine("<!DOCTYPE a SYSTEM \"a.dtd\"><a><b>x</b></a>");
	EXPECT_TRUE(external.checkValidity()) << shown(external);
	EXPECT_FALSE(engine("<!DOCTYPE a SYSTEM \"a.dtd\"><a><c/></a>").checkValidity());

	LibXml2Wrapper missing = engine("<!DOCTYPE a SYSTEM \"nothing.dtd\"><a/>");
	EXPECT_FALSE(missing.checkValidity());
	EXPECT_TRUE(contains(missing.getLastErrors().front().reason, L"nothing.dtd")) << shown(missing);
	LibXml2Wrapper remote = engine("<!DOCTYPE a PUBLIC \"-//nobody//a\" \"http://example.com/a.dtd\"><a/>");
	EXPECT_FALSE(remote.checkValidity());
	EXPECT_TRUE(contains(remote.getLastErrors().front().reason, L"is not on this computer")) << shown(remote);

	LibXml2Wrapper neither = engine("<a/>");
	EXPECT_FALSE(neither.checkValidity());
}

TEST_F(Engine, externalEntities)
{
	write("secret.txt", "secret");
	const std::string xml = "<!DOCTYPE a [<!ENTITY own 'inside'><!ENTITY file SYSTEM 'secret.txt'>]><a>&own;-&file;</a>";
	const auto value = [&]()
	{
		LibXml2Wrapper wrapper = engine(xml);
		const std::string result = shown(wrapper.xpathEvaluate(L"/a"));
		EXPECT_TRUE(wrapper.getLastErrors().empty()) << shown(wrapper);
		return result;
	};
	EXPECT_TRUE(engine(xml).checkSyntax());
	EXPECT_EQ(value(), "element|a|inside-\n");
	msxmloptions.resolveExternals = 1;
	EXPECT_EQ(value().find("secret"), std::string::npos); // prevented
	EXPECT_TRUE(engine(xml).checkSyntax());
	config.doPreventXXE = false;
	EXPECT_EQ(value(), "element|a|inside-secret\n");
	msxmloptions.resolveExternals = -1;
	EXPECT_EQ(value().find("secret"), std::string::npos); // not asked for

	// Neither when it is validated, nor through a parameter entity
	config.doPreventXXE = true;
	write("more.dtd", "<!ELEMENT a (#PCDATA)>");
	const std::string parameter = "<!DOCTYPE a [<!ENTITY % more SYSTEM 'more.dtd'>%more;]><a/>";
	EXPECT_FALSE(engine(parameter).checkValidity());
	config.doPreventXXE = false;
	LibXml2Wrapper allowed = engine(parameter);
	EXPECT_TRUE(allowed.checkValidity()) << shown(allowed);
}

TEST_F(Engine, xpath)
{
	LibXml2Wrapper wrapper = engine("<?xml version='1.0'?>\n<a x='1'>\n <b>one<i>in</i>two</b>\n <b><![CDATA[<3>]]></b>\n <!--note--><?do it?>\n <n:c xmlns:n='urn:n' n:y='2'/>\n</a>");
	EXPECT_EQ(shown(wrapper.xpathEvaluate(L"//b")), "element|b|onetwo\nelement|b|<3>\n");
	EXPECT_EQ(shown(wrapper.xpathEvaluate(L"/a/@x")), "attribute|x|1\n");
	EXPECT_EQ(shown(wrapper.xpathEvaluate(L"/a/text()")), ""); // only white space
	EXPECT_EQ(shown(wrapper.xpathEvaluate(L"//b/text()")), "text|#text|one\ntext|#text|two\ncdatasection|#cdata-section|<3>\n");
	EXPECT_EQ(shown(wrapper.xpathEvaluate(L"//comment() | //processing-instruction()")), "comment|#comment|note\nprocessinginstruction|do|it\n");
	EXPECT_EQ(shown(wrapper.xpathEvaluate(L"/")), "document|#document|\n");
	EXPECT_EQ(shown(wrapper.xpathEvaluate(L"count(//b)")), "number||2\n");
	EXPECT_EQ(shown(wrapper.xpathEvaluate(L"//b = 'nothing'")), "boolean||false\n");
	EXPECT_EQ(shown(wrapper.xpathEvaluate(L"//missing")), "");
	EXPECT_TRUE(wrapper.getLastErrors().empty());

	EXPECT_EQ(shown(wrapper.xpathEvaluate(L"//q:c/@q:*", L"xmlns:q='urn:n' xmlns:other=\"urn:o\"")), "attribute|n:y|2\n");
	EXPECT_TRUE(wrapper.xpathEvaluate(L"//q:c").empty());
	EXPECT_TRUE(contains(wrapper.getLastErrors().front().reason, L"missing namespace definition")) << shown(wrapper);
	wrapper.xpathEvaluate(L"//b[");
	EXPECT_EQ(wrapper.getLastErrors().size(), 1u) << shown(wrapper);
	wrapper.xpathEvaluate(L"//b", L"xmlns:q=urn");
	EXPECT_EQ(wrapper.getLastErrors().size(), 1u) << shown(wrapper);
	msxmloptions.selectionNamespace = L"xmlns:q='urn:n'";
	EXPECT_EQ(wrapper.xpathEvaluate(L"//q:c").size(), 1u) << shown(wrapper);

	LibXml2Wrapper wrong = engine("<a>");
	EXPECT_TRUE(wrong.xpathEvaluate(L"/a").empty());
	EXPECT_FALSE(wrong.getLastErrors().empty());
}

TEST(Parameters, nextParam)
{
	const auto all = [](const std::wstring& text)
	{
		std::string result;
		std::wstring key, value;
		for (size_t pos = 0; getNextParam(text, pos, key, value);)
			result += narrow(key + L'=' + value + L';');
		return result;
	};
	EXPECT_EQ(all(L"param1=123 param2='abc'"), "param1=123;param2=abc;");
	EXPECT_EQ(all(L"  a = 1\r\n\tb= 'x = y'  c=\"it's\" "), "a=1;b=x = y;c=it's;");
	EXPECT_EQ(all(L"a='' b=2"), "a=;b=2;");
	EXPECT_EQ(all(L"a='open"), "a=open;");
	for (const wchar_t* text : {L"", L"   ", L"a", L"a=", L"=1", L"a=   "})
		EXPECT_EQ(all(text), "") << narrow(text);
}

namespace
{
	std::string stylesheet(const std::string& body, const std::string& output = "<xsl:output method='text'/>")
	{
		return "<xsl:stylesheet version='1.0' xmlns:xsl='http://www.w3.org/1999/XSL/Transform' xmlns:msxsl='urn:schemas-microsoft-com:xslt' exclude-result-prefixes='msxsl'>" + output + body + "</xsl:stylesheet>";
	}
}

TEST_F(Engine, transform)
{
	write("list.xsl", QByteArray::fromStdString(stylesheet("<xsl:param name='p'>none</xsl:param><xsl:template match='/'><xsl:value-of select='$p'/>:<xsl:for-each select='//i'><xsl:sort select='.'/><xsl:value-of select='.'/>,</xsl:for-each></xsl:template>")));
	XSLTransformResultType result;
	LibXml2Wrapper wrapper = engine("<l><i>b</i><i>a\xC3\xA4</i></l>");
	EXPECT_TRUE(wrapper.xslTransform(path("list.xsl"), &result)) << shown(wrapper);
	EXPECT_EQ(result.data, "none:a\xC3\xA4,b,");
	EXPECT_EQ(result.encoding, "");
	EXPECT_TRUE(wrapper.xslTransform(L"list.xsl", &result, L"p='it, \"quoted\"'")) << shown(wrapper);
	EXPECT_EQ(result.data, "it, \"quoted\":a\xC3\xA4,b,");

	// The document as the stylesheet
	write("data.xml", "<l><i>z</i></l>");
	LibXml2Wrapper sheet = engine(stylesheet("<xsl:template match='i'>[<xsl:value-of select='.'/>]</xsl:template>"));
	EXPECT_TRUE(sheet.xslTransform(path("data.xml"), &result)) << shown(sheet);
	EXPECT_EQ(result.data, "[z]");

	// An extension of MSXML
	LibXml2Wrapper nodeSet = engine(stylesheet("<xsl:template match='/'><xsl:variable name='v'><x/><x/></xsl:variable><xsl:value-of select='count(msxsl:node-set($v)/x)'/></xsl:template>"));
	EXPECT_TRUE(nodeSet.xslTransform(path("data.xml"), &result)) << shown(nodeSet);
	EXPECT_EQ(result.data, "2");
}

TEST_F(Engine, transformEncodings)
{
	const std::string body = "<xsl:template match='/'><r><xsl:value-of select='.'/></r></xsl:template>";
	write("data.xml", "<?xml version='1.0' encoding='ISO-8859-1'?><a>\xE4&#8240;</a>");
	XSLTransformResultType result;
	LibXml2Wrapper latin = engine(stylesheet(body, "<xsl:output encoding='ISO-8859-1'/>"));
	EXPECT_TRUE(latin.xslTransform(path("data.xml"), &result)) << shown(latin);
	EXPECT_EQ(result.encoding, "ISO-8859-1");
	EXPECT_EQ(result.data, "<?xml version=\"1.0\" encoding=\"ISO-8859-1\"?>\n<r>\xC3\xA4&#8240;</r>\n");

	LibXml2Wrapper utf16 = engine(stylesheet(body, "<xsl:output encoding='UTF-16'/>"));
	EXPECT_TRUE(utf16.xslTransform(path("data.xml"), &result)) << shown(utf16);
	EXPECT_EQ(result.encoding, "UTF-16");
	EXPECT_EQ(result.data, "<?xml version=\"1.0\" encoding=\"UTF-16\"?>\n<r>\xC3\xA4\xE2\x80\xB0</r>\n");

	LibXml2Wrapper plain = engine(stylesheet(body, ""));
	EXPECT_TRUE(plain.xslTransform(path("data.xml"), &result)) << shown(plain);
	EXPECT_EQ(result.data, "<?xml version=\"1.0\"?>\n<r>\xC3\xA4\xE2\x80\xB0</r>\n");
}

TEST_F(Engine, transformFiles)
{
	write("other.xml", "<o>other</o>");
	write("lib/part.xsl", QByteArray::fromStdString(stylesheet("<xsl:template match='a'>part</xsl:template>", "")));
	write("main.xsl", QByteArray::fromStdString(stylesheet("<xsl:include href='lib/part.xsl'/>")));
	write("read.xsl", QByteArray::fromStdString(stylesheet("<xsl:template match='/'><xsl:value-of select=\"document('other.xml')\"/></xsl:template>")));
	write("write.xsl", QByteArray::fromStdString("<xsl:stylesheet version='1.0' xmlns:xsl='http://www.w3.org/1999/XSL/Transform' xmlns:exsl='http://exslt.org/common' extension-element-prefixes='exsl'>"
		"<xsl:template match='/'><exsl:document href='written.xml'><x/></exsl:document></xsl:template></xsl:stylesheet>"));

	XSLTransformResultType result;
	LibXml2Wrapper wrapper = engine("<a/>");
	EXPECT_TRUE(wrapper.xslTransform(path("main.xsl"), &result)) << shown(wrapper);
	EXPECT_EQ(result.data, "part");

	EXPECT_FALSE(wrapper.xslTransform(path("read.xsl"), &result));
	EXPECT_TRUE(contains(wrapper.getLastErrors().front().reason, L"Allow document function")) << shown(wrapper);
	msxmloptions.allowDocumentFunction = 1;
	EXPECT_TRUE(wrapper.xslTransform(path("read.xsl"), &result)) << shown(wrapper);
	EXPECT_EQ(result.data, "other");

	wrapper.xslTransform(path("write.xsl"), &result);
	EXPECT_FALSE(QFile::exists(_folder.filePath("written.xml")));
	EXPECT_FALSE(QFile::exists("written.xml"));
}

TEST_F(Engine, transformErrors)
{
	XSLTransformResultType result;
	LibXml2Wrapper wrapper = engine("<a/>");
	const auto reason = [&](const char* file)
	{
		EXPECT_FALSE(wrapper.xslTransform(path(file), &result)) << file;
		return wrapper.getLastErrors().empty() ? std::wstring() : wrapper.getLastErrors().front().reason;
	};
	EXPECT_TRUE(contains(reason("missing.xsl"), L"missing.xsl")) << shown(wrapper);
	write("broken.xsl", "<xsl:stylesheet>");
	EXPECT_TRUE(contains(reason("broken.xsl"), L"broken.xsl, line 1")) << shown(wrapper);
	write("wrong.xsl", QByteArray::fromStdString(stylesheet("\n<xsl:template match='/'><xsl:value-of select='a['/></xsl:template>")));
	EXPECT_TRUE(contains(reason("wrong.xsl"), L"The XSL stylesheet is not valid.")) << shown(wrapper);
	EXPECT_TRUE(contains(reason("wrong.xsl"), L"line 2")) << shown(wrapper);
	write("stop.xsl", QByteArray::fromStdString(stylesheet("<xsl:template match='/'><xsl:message terminate='yes'>stopped here</xsl:message></xsl:template>")));
	EXPECT_TRUE(contains(reason("stop.xsl"), L"stopped here")) << shown(wrapper);
	write("endless.xsl", QByteArray::fromStdString(stylesheet("<xsl:template match='/'><xsl:apply-templates select='/'/></xsl:template>")));
	EXPECT_TRUE(contains(reason("endless.xsl"), L"An error occurred during XSL transformation")) << shown(wrapper);

	LibXml2Wrapper broken = engine("<a>");
	EXPECT_FALSE(broken.xslTransform(path("wrong.xsl"), &result));
	EXPECT_TRUE(broken.getLastErrors().front().positioned);
}

// Many errors in a big document
TEST_F(Engine, bigDocument)
{
	std::string xml = "<note><to>x</to>\n";
	for (int i = 0; i < 20000; ++i) // libxml2 2.9 takes a minute for 100,000
		xml += "<count>x</count>\n";
	xml += "</note>";
	write("note.xsd", noteSchema);
	QElapsedTimer timer;
	timer.start();
	LibXml2Wrapper wrapper = engine(xml);
	EXPECT_FALSE(wrapper.checkValidity(path("note.xsd")));
	EXPECT_EQ(wrapper.getLastErrors().size(), 10000u);
	EXPECT_EQ(wrapper.getLastErrors().back().line, 10001u);
	EXPECT_LT(timer.elapsed(), 20000);
	std::cout << timer.elapsed() << " ms" << std::endl;
}
