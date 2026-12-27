#pragma once

#include "XmlWrapperInterface.h"

#include <QByteArray>
#include <QString>

// Qt port: the XML engine, libxml2 and libxslt in place of Microsoft's MSXML.
//
// It only reads files of this computer: a DTD, schema or stylesheet that is named by an address on the web is looked up
// in the system's XML catalog, and is an error when it is not there. The menu's "Prevent XXE" keeps external entities out.
class LibXml2Wrapper : public XmlWrapperInterface {
public:
    // The document as UTF-8, and its path, which the files it names are relative to. A document that has no file has the
    // path that it would have. Positions are in bytes of this text, or in characters.
    LibXml2Wrapper(const char* xml, size_t size, const std::wstring& path = L"", bool positionsInCharacters = false);

    int getCapabilities() override;
    bool checkSyntax() override;
    bool checkValidity(std::wstring schemaFilename = L"", std::wstring validationNamespace = L"") override;
    std::vector<XPathResultEntryType> xpathEvaluate(std::wstring xpath, std::wstring ns = L"") override;
    bool xslTransform(std::wstring xslfile, XSLTransformResultType* out, std::wstring options = L"") override;

private:
    friend class LibXml2Session;

    // An error at this position of the text, or without one if it is negative
    void addError(const QString& reason, long long position = -1);

    QByteArray _text;
    QByteArray _url;
    bool _positionsInCharacters;
    std::vector<size_t> _lineStarts; // made for the first error
};

// The next "name=value" or "name='value'" from this position, which is moved past it. False when there is no more.
bool getNextParam(const std::wstring& str, size_t& pos, std::wstring& key, std::wstring& val);

// The version of libxml2 that is in use
std::wstring libXml2Version();
