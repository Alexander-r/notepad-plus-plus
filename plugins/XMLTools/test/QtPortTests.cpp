// What the Qt port repairs in upstream's formatters, found with random documents. Unfinished XML is normal in an editor, and
// QuickXml runs on it at each move of the caret, for the path on the status bar.

#include <gtest/gtest.h>

#include "XmlFormater.h"
#include "StringXml.h"

namespace
{
	const std::vector<std::string> unfinished = {
		"", "<", "</", "<!", "<!-", "<!--", "<!--x", "<?", "<?xml", "<![CDATA[", "<![CDATA[x]]", "<!DOCTYPE", "<!DOCTYPE<!--\t'=-->\xC3\xA4", "<!DOCTYPE a [",
		"<a", "<a ", "<a b", "<a b=", "<a b='", "<a b='x", "<a></", "<a></a", "<b/></\xC3\xA4", "a=x=\"1\"<?\n<!DOCTYPE'", "<\t</a>/></\t\xC3\xA4", "\xC3\xA4</?><![CDATA[",
		"[?>=<]\xC3\xA4]", "<x b=c><!DOCTYPE a [ x='1' ]>", "'<![CDATA[]]>", "!'x=\"1\"b:c<!--<--></", "<a xml:space='",
	};
}

TEST(QtPort, unfinishedQuickXml)
{
	for (const std::string& xml : unfinished)
	{
		QuickXml::XmlFormaterParamsType params;
		params.identityAttribues = {"b", "x"};
		params.dumpIdAttributesName = false;
		QuickXml::XmlFormater formater(xml.c_str(), xml.length(), params);
		formater.prettyPrint();
		formater.linearize();
		for (size_t pos = 0; pos <= xml.length() + 1; ++pos)
			formater.currentPath(pos, XPATH_MODE_WITHNAMESPACE | XPATH_MODE_KEEPIDATTRIBUTE | XPATH_MODE_WITHNODEINDEX);
	}
}

TEST(QtPort, unfinishedStringXml)
{
	for (const std::string& xml : unfinished)
	{
		StringXml::XmlFormaterParamsType params;
		params.indentChars = "\t";
		params.eolChars = "\n";
		std::string text = xml;
		StringXml::XmlFormater(&text, params).prettyPrint();
		text = xml;
		StringXml::XmlFormater(&text, params).prettyPrintAttr();
		text = xml;
		StringXml::XmlFormater(&text, params).prettyPrintIndent();
		text = xml;
		StringXml::XmlFormater(&text, params).linearize();
	}
}

TEST(QtPort, spacePreserveIsWhole)
{
	const auto pretty = [](const std::string& xml)
	{
		QuickXml::XmlFormaterParamsType params;
		params.applySpacePreserve = true;
		QuickXml::XmlFormater formater(xml.c_str(), xml.length(), params);
		return formater.prettyPrint()->str();
	};
	EXPECT_EQ(pretty("<a xml:space=\"preserve\"> <b/> </a>"), "<a xml:space=\"preserve\"> <b/> </a>");
	EXPECT_EQ(pretty("<a x=\"preserve\"> <b/> </a>"), "<a x=\"preserve\">\n\t<b/>\n</a>");
	EXPECT_EQ(pretty("<a xml:space=\"\"> <b/> </a>"), "<a xml:space=\"\">\n\t<b/>\n</a>");
}
