#include "StdAfx.h"
#include "LibXml2Wrapper.h"
#include "Config.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringList>
#include <QRegularExpression>
#include <QUrl>

#include <cstdarg>
#include <memory>
#include <map>
#include <utility>

#include <libexslt/exslt.h>
#include <libxml/SAX2.h>
#include <libxml/catalog.h>
#include <libxml/encoding.h>
#include <libxml/parser.h>
#include <libxml/parserInternals.h>
#include <libxml/valid.h>
#include <libxml/xmlerror.h>
#include <libxml/xmlschemas.h>
#include <libxml/xpath.h>
#include <libxml/xpathInternals.h>
#include <libxslt/documents.h>
#include <libxslt/extensions.h>
#include <libxslt/extra.h>
#include <libxslt/imports.h>
#include <libxslt/security.h>
#include <libxslt/transform.h>
#include <libxslt/variables.h>
#include <libxslt/xslt.h>
#include <libxslt/xsltInternals.h>
#include <libxslt/xsltutils.h>

namespace {
    constexpr size_t maxKeptErrors = 10000; // of a document with an error in every element
    constexpr const char* schemaNamespace = "http://www.w3.org/2001/XMLSchema";
    constexpr const char* instanceNamespace = "http://www.w3.org/2001/XMLSchema-instance";
    constexpr const char* xslNamespace = "http://www.w3.org/1999/XSL/Transform";
    constexpr const char* microsoftNamespace = "urn:schemas-microsoft-com:xslt";

    template <auto function>
    struct Free {
        template <typename T>
        void operator()(T* object) const { function(object); }
    };
    void freeText(void* text) { xmlFree(text); }

    using DocPtr = std::unique_ptr<xmlDoc, Free<xmlFreeDoc>>;
    using TextPtr = std::unique_ptr<xmlChar, Free<freeText>>;

    const xmlChar* xml(const char* text) { return reinterpret_cast<const xmlChar*>(text); }
    const xmlChar* xml(const QByteArray& text) { return reinterpret_cast<const xmlChar*>(text.constData()); }
    QString text(const xmlChar* utf8) { return QString::fromUtf8(reinterpret_cast<const char*>(utf8)); }
    std::wstring wide(const xmlChar* utf8) { return text(utf8).toStdWString(); }

    QByteArray urlOf(const QString& path) { return QUrl::fromLocalFile(path).toEncoded(); }

    bool isElement(const xmlNode* node, const char* name, const char* ns) {
        return node && node->type == XML_ELEMENT_NODE && xmlStrEqual(node->name, xml(name)) && node->ns && xmlStrEqual(node->ns->href, xml(ns));
    }

    bool isStylesheet(xmlDoc* doc) {
        const xmlNode* root = xmlDocGetRootElement(doc);
        return isElement(root, "stylesheet", xslNamespace) || isElement(root, "transform", xslNamespace);
    }

    // The next node in document order, or null at the end
    xmlNode* nextNode(xmlNode* node) {
        if (node->type == XML_ELEMENT_NODE && node->children) return node->children;
        while (node && !node->next) {
            node = node->parent;
            if (node && node->type != XML_ELEMENT_NODE) return NULL;
        }
        return node ? node->next : NULL;
    }

    // Takes out the text that is only white space, which MSXML does not keep either, unless xml:space tells to preserve it
    void removeBlankText(xmlDoc* doc) {
        std::vector<xmlNode*> blank;
        for (xmlNode* node = xmlDocGetRootElement(doc); node; node = nextNode(node)) {
            if (node->type == XML_TEXT_NODE && xmlIsBlankNode(node) && xmlNodeGetSpacePreserve(node) != 1) blank.push_back(node);
        }
        for (xmlNode* node : blank) {
            xmlUnlinkNode(node);
            xmlFreeNode(node);
        }
    }

    QString nodeName(const xmlNode* node) {
        switch (node->type) {
            case XML_TEXT_NODE: return QStringLiteral("#text");
            case XML_CDATA_SECTION_NODE: return QStringLiteral("#cdata-section");
            case XML_COMMENT_NODE: return QStringLiteral("#comment");
            case XML_DOCUMENT_NODE:
            case XML_HTML_DOCUMENT_NODE: return QStringLiteral("#document");
            case XML_ELEMENT_NODE:
            case XML_ATTRIBUTE_NODE: { // both have their namespace in the same place
                const xmlNs* ns = (node->type == XML_ELEMENT_NODE) ? node->ns : reinterpret_cast<const xmlAttr*>(node)->ns;
                return (ns && ns->prefix) ? text(ns->prefix) + u':' + text(node->name) : text(node->name);
            }
            default: return text(node->name);
        }
    }

    // As MSXML calls them
    const wchar_t* nodeTypeName(const xmlNode* node) {
        switch (node->type) {
            case XML_ELEMENT_NODE: return L"element";
            case XML_ATTRIBUTE_NODE: return L"attribute";
            case XML_TEXT_NODE: return L"text";
            case XML_CDATA_SECTION_NODE: return L"cdatasection";
            case XML_ENTITY_REF_NODE: return L"entityreference";
            case XML_PI_NODE: return L"processinginstruction";
            case XML_COMMENT_NODE: return L"comment";
            case XML_DOCUMENT_NODE:
            case XML_HTML_DOCUMENT_NODE: return L"document";
            default: return L"node";
        }
    }

    // Both are deprecated in libxml2 since 2.14, without anything to use in their place
#ifdef __GNUC__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
    long bytePosition(xmlParserCtxt* parser) { return xmlByteConsumed(parser); }
    int elementDepth(const xmlParserCtxt* parser) { return parser->nodeNr; }
#ifdef __GNUC__
#pragma GCC diagnostic pop
#endif

    // A file as its path, for messages
    QString localPathOf(const char* url) {
        if (!url) return QString();
        const QUrl address(QString::fromUtf8(url));
        return address.isLocalFile() ? QDir::toNativeSeparators(address.toLocalFile()) : QString::fromUtf8(url);
    }

    void initializeLibraries() {
        static const bool isDone = []() {
            xmlInitParser();
            xsltInit();
            exsltRegisterAll();
            // Stylesheets that were written for MSXML have this one
            xsltRegisterExtModuleFunction(xml("node-set"), xml(microsoftNamespace), xsltFunctionNodeSet);
#ifdef LIBXML_CATALOG_ENABLED
            xmlInitializeCatalog();
#endif
            return true;
        }();
        (void)isDone;
    }
}

// What an action of the wrapper has set up in the libraries, whose handlers for errors and files are global. Only one
// lives at a time.
class LibXml2Session {
public:
    enum class External {
        None, // nothing outside of the document
        Dtd,  // the document's DTD, but no other entities
        All
    };

    explicit LibXml2Session(LibXml2Wrapper* wrapper);
    ~LibXml2Session();
    LibXml2Session(const LibXml2Session&) = delete;
    LibXml2Session& operator=(const LibXml2Session&) = delete;

    // The wrapper's text, whose errors get positions
    DocPtr parseText(External external, int options = 0);

    // A file. The errors go to details().
    DocPtr parseFile(const QString& path, External external, int options = 0);

    // The path of a file that is named in the document, or an empty string for one that is not on this computer
    QString localPath(const QString& name, const char* base = nullptr);
    static QString reasonNotRead(const QString& name, const QString& path);

    // The errors that are not about the document's own text, as text
    QString details() const { return _details.join(QStringLiteral("\r\n")); }
    void clearDetails() { _details.clear(); }

    // An older libxml2, such as Debian 13's 2.9.14, refuses a number or date with white space around it. This takes
    // it away where values were refused for no other reason, and is true if there was any.
    bool trimRefusedValues();

    // The files that were asked for and could not be read or were kept out
    QStringList notRead;

private:
    LibXml2Wrapper* _wrapper;
    External _external = External::None;
    xmlParserCtxt* _parser = nullptr; // while it reads the wrapper's text
    xmlParserCtxt* _reading = nullptr; // while it reads any document
    startElementNsSAX2Func _startElement = nullptr;
    internalSubsetSAXFunc _internalSubset = nullptr;
    bool _isTooDeep = false;
    bool _isInCatalog = false;
    // The elements and names of attributes with a value of the wrong type, true if only the type refuses it
    std::map<std::pair<xmlNode*, QString>, bool> _refused;
    QStringList _details;
    QString _message; // libxslt gives its messages in parts

    xmlExternalEntityLoader _oldLoader;
    xmlStructuredErrorFunc _oldErrorFunc;
    void* _oldErrorContext;

    static LibXml2Session* _current;

    DocPtr parse(const QByteArray& data, const QByteArray& url, External external, int options, bool isOwnText);
    void addDetail(const QString& detail);
    void addMessage(const char* format, va_list args);

#if LIBXML_VERSION >= 21200
    static void onError(void* session, const xmlError* error);
#else
    static void onError(void* session, xmlError* error);
#endif
    static void onMessage(void* session, const char* format, ...);
    static xmlParserInput* loadEntity(const char* url, const char* id, xmlParserCtxt* parser);
    static xmlDoc* loadDocument(const xmlChar* url, xmlDict* dict, int options, void* context, xsltLoadType type);
    static void onStartElement(void* parser, const xmlChar* name, const xmlChar* prefix, const xmlChar* uri, int namespaceCount,
        const xmlChar** namespaces, int attributeCount, int defaultCount, const xmlChar** attributes);
    static void onInternalSubset(void* parser, const xmlChar* name, const xmlChar* publicId, const xmlChar* systemId);
};

LibXml2Session* LibXml2Session::_current = nullptr;

LibXml2Session::LibXml2Session(LibXml2Wrapper* wrapper) : _wrapper(wrapper) {
    initializeLibraries();
    _oldLoader = xmlGetExternalEntityLoader();
    _oldErrorFunc = xmlStructuredError;
    _oldErrorContext = xmlStructuredErrorContext;
    _current = this;
    xmlSetExternalEntityLoader(loadEntity);
    xmlSetStructuredErrorFunc(this, onError);
    xsltSetGenericErrorFunc(this, onMessage);
    xsltSetLoaderFunc(loadDocument);
}

LibXml2Session::~LibXml2Session() {
    xsltSetLoaderFunc(NULL);
    xsltSetGenericErrorFunc(NULL, NULL);
    xmlSetStructuredErrorFunc(_oldErrorContext, _oldErrorFunc);
    xmlSetExternalEntityLoader(_oldLoader);
    _current = nullptr;
}

DocPtr LibXml2Session::parseText(External external, int options) {
    if (msxmloptions.maxXMLSize > 0 && _wrapper->_text.size() / 1024 >= msxmloptions.maxXMLSize) {
        _wrapper->addError(QStringLiteral("The document is larger than the \"Max XML size\" of the options."));
        return nullptr;
    }
    if (_wrapper->_text.trimmed().isEmpty()) {
        _wrapper->addError(QStringLiteral("XML document must have a top level element."), 0);
        return nullptr;
    }

    DocPtr doc = parse(_wrapper->_text, _wrapper->_url, external, options, true);
    if (!doc && _wrapper->errors.empty()) _wrapper->addError(QStringLiteral("The document could not be read."));
    if (!_wrapper->errors.empty()) return nullptr;
    return doc;
}

DocPtr LibXml2Session::parseFile(const QString& path, External external, int options) {
    QFile file(path);
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)) {
        addDetail(reasonNotRead(path, path));
        return nullptr;
    }
    const qsizetype before = _details.size();
    DocPtr doc = parse(file.readAll(), urlOf(path), external, options, false);
    if (!doc && _details.size() == before) addDetail(QStringLiteral("\"%1\" is not XML.").arg(QDir::toNativeSeparators(path)));
    return doc;
}

DocPtr LibXml2Session::parse(const QByteArray& data, const QByteArray& url, External external, int options, bool isOwnText) {
    std::unique_ptr<xmlParserCtxt, Free<xmlFreeParserCtxt>> parser(xmlNewParserCtxt());
    if (!parser) return nullptr;

    options |= XML_PARSE_NONET | XML_PARSE_BIG_LINES;
    if (external != External::None) options |= XML_PARSE_DTDLOAD | XML_PARSE_DTDATTR;
    if (config.doAllowHuge) options |= XML_PARSE_HUGE;
    if (isOwnText) options |= XML_PARSE_IGNORE_ENC; // the editor has it as UTF-8, whatever its first line says

    const External oldExternal = std::exchange(_external, external);
    xmlParserCtxt* const oldParser = _parser;
    xmlParserCtxt* const oldReading = std::exchange(_reading, parser.get());
    if (isOwnText) {
        _parser = parser.get();
        _isTooDeep = false;
        _startElement = parser->sax->startElementNs;
        parser->sax->startElementNs = onStartElement;
    }
    if (msxmloptions.prohibitDTD > 0) {
        _internalSubset = parser->sax->internalSubset;
        parser->sax->internalSubset = onInternalSubset;
    }

    DocPtr doc(xmlCtxtReadMemory(parser.get(), data.constData(), static_cast<int>(data.size()), url.constData(), NULL, options));
    if (!parser->wellFormed || !parser->nsWellFormed) doc.reset();

    _parser = oldParser;
    _reading = oldReading;
    _external = oldExternal;
    return doc;
}

QString LibXml2Session::localPath(const QString& name, const char* base) {
    // A path as it is written comes first, which may have characters that mean something in an address
    const QUrl baseUrl = QUrl::fromEncoded(base ? QByteArray(base) : _wrapper->_url);
    if (!name.contains(QStringLiteral("://"))) {
        const QString path = baseUrl.isLocalFile() ? QFileInfo(baseUrl.toLocalFile()).dir().absoluteFilePath(name) : name;
        if (QDir::isAbsolutePath(path) && QFileInfo(path).isFile()) return QDir::cleanPath(path);
    }

    QUrl url(name);
#ifdef _WIN32
    if (url.scheme().size() == 1) url = QUrl::fromLocalFile(name); // "C:\..."
#endif
    if (!url.isValid()) url = QUrl::fromLocalFile(name);
    if (url.isRelative()) url = baseUrl.resolved(url);
    if (url.isLocalFile()) return url.toLocalFile();

#ifdef LIBXML_CATALOG_ENABLED
    _isInCatalog = true; // which may read its files now
    const QByteArray address = name.toUtf8();
    TextPtr found(xmlCatalogResolveSystem(xml(address)));
    if (!found) found.reset(xmlCatalogResolveURI(xml(address)));
    _isInCatalog = false;
    if (found) {
        const QUrl local(text(found.get()));
        return local.isLocalFile() ? local.toLocalFile() : (local.isRelative() ? text(found.get()) : QString());
    }
#endif
    return QString();
}

QString LibXml2Session::reasonNotRead(const QString& name, const QString& path) {
    if (path.isEmpty()) return QStringLiteral("\"%1\" is not on this computer, and is not downloaded.").arg(name);
    return QStringLiteral("The file \"%1\" cannot be read.").arg(QDir::toNativeSeparators(path));
}

void LibXml2Session::addDetail(const QString& detail) {
    if (_details.size() < 20) _details << detail;
}

// What the parser calls for the DTD and external entities, and the schema code for what a schema includes
xmlParserInput* LibXml2Session::loadEntity(const char* url, const char* id, xmlParserCtxt* parser) {
    LibXml2Session* session = _current;
    if (!session) return NULL;
    if (session->_isInCatalog) return session->_oldLoader(url, id, parser);
    if (!url || !parser) return NULL;

    const auto input = [parser, url](const QByteArray& data) -> xmlParserInput* {
        xmlParserInputBuffer* buffer = xmlParserInputBufferCreateMem(data.constData(), static_cast<int>(data.size()), XML_CHAR_ENCODING_NONE);
        xmlParserInput* result = buffer ? xmlNewIOInputStream(parser, buffer, XML_CHAR_ENCODING_NONE) : NULL;
        if (result && !result->filename) result->filename = reinterpret_cast<const char*>(xmlStrdup(xml(url)));
        return result;
    };

    const QString name = QString::fromUtf8(url);
    // An older libxml2 reads an entity with a parser of its own, which does not know the document that the entity is in.
    // What is allowed goes by the document. Without one, the schema code is about to read a file that a schema includes.
    const xmlParserCtxt* reader = session->_reading ? session->_reading : parser;
    const char* base = reader->myDoc ? reinterpret_cast<const char*>(reader->myDoc->URL) : nullptr;
    QString path = session->localPath(name, base);

    bool isAllowed = session->_external == External::All || !session->_reading;
    if (!isAllowed && session->_external == External::Dtd) {
        const xmlDtd* dtd = reader->myDoc ? reader->myDoc->intSubset : NULL;
        isAllowed = dtd && dtd->SystemID && session->localPath(text(dtd->SystemID), base) == path;
    }
    if (!isAllowed) {
        session->notRead << name;
        return input(""); // so that the rest of the document can be read
    }

#ifdef LIBXML_CATALOG_ENABLED
    if (path.isEmpty() && id) { // the public name of a DTD
        session->_isInCatalog = true;
        const TextPtr found(xmlCatalogResolvePublic(xml(id)));
        session->_isInCatalog = false;
        if (found) path = QUrl(text(found.get())).toLocalFile();
    }
#endif

    QFile file(path);
    if (path.isEmpty() || !QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)) {
        session->notRead << name;
        session->addDetail(reasonNotRead(name, path));
        return reader->myDoc ? input("") : NULL;
    }
    return input(file.readAll());
}

// What libxslt calls for xsl:import, xsl:include and document()
xmlDoc* LibXml2Session::loadDocument(const xmlChar* url, xmlDict* dict, int /*options*/, void* /*context*/, xsltLoadType type) {
    LibXml2Session* session = _current;
    if (!session || !url) return NULL;
    const QString path = session->localPath(text(url));
    if (path.isEmpty()) {
        session->addDetail(reasonNotRead(text(url), path));
        return NULL;
    }

    DocPtr doc = session->parseFile(path, config.doPreventXXE ? External::Dtd : External::All,
        (type == XSLT_LOAD_STYLESHEET) ? XSLT_PARSE_OPTIONS : XML_PARSE_NOENT);
    (void)dict; // only saves memory
    return doc.release();
}

void LibXml2Session::onStartElement(void* context, const xmlChar* name, const xmlChar* prefix, const xmlChar* uri, int namespaceCount,
    const xmlChar** namespaces, int attributeCount, int defaultCount, const xmlChar** attributes) {
    LibXml2Session* session = _current;
    session->_startElement(context, name, prefix, uri, namespaceCount, namespaces, attributeCount, defaultCount, attributes);

    auto* parser = static_cast<xmlParserCtxt*>(context);
    if (parser != session->_parser || parser->inputNr != 1 || !parser->node) return;

    // Where the element is in the text, as nodes only keep their line. This is after its attributes, and becomes the
    // position of its "<" when it is needed.
    parser->node->_private = reinterpret_cast<void*>(static_cast<intptr_t>(bytePosition(parser)));

    if (msxmloptions.maxElementDepth > 0 && elementDepth(parser) > msxmloptions.maxElementDepth && !session->_isTooDeep) {
        session->_isTooDeep = true;
        session->_wrapper->addError(QStringLiteral("The elements are nested deeper than the \"Max element depth\" of the options."), bytePosition(parser));
        xmlStopParser(parser);
    }
}

void LibXml2Session::onInternalSubset(void* context, const xmlChar* name, const xmlChar* publicId, const xmlChar* systemId) {
    LibXml2Session* session = _current;
    session->_internalSubset(context, name, publicId, systemId);
    auto* parser = static_cast<xmlParserCtxt*>(context);
    const QString message = QStringLiteral("DTD is prohibited.");
    if (parser == session->_parser) session->_wrapper->addError(message, bytePosition(parser));
    else session->addDetail(message);
    xmlStopParser(parser);
}

#if LIBXML_VERSION >= 21200
void LibXml2Session::onError(void* context, const xmlError* error) {
#else
void LibXml2Session::onError(void* context, xmlError* error) {
#endif
    auto* session = static_cast<LibXml2Session*>(context);
    if (session->_isInCatalog || session->_isTooDeep || error->level < XML_ERR_ERROR) return;
    // Only about an entity of a DTD that was not read, which is no error in the document
    if (error->code == XML_WAR_UNDECLARED_ENTITY) return;
    // Files that cannot be read are reported by loadEntity()
    if (error->domain == XML_FROM_IO) return;

    const QString message = QString::fromUtf8(error->message ? error->message : "Unknown error").trimmed();
    LibXml2Wrapper* const wrapper = session->_wrapper;

    if (xmlParserCtxt* parser = session->_parser) {
        if (parser->inputNr <= 1) {
            wrapper->addError(message, std::max(0L, bytePosition(parser)));
            return;
        }
        const QString file = localPathOf(error->file);
        wrapper->addError(file.isEmpty() ? message : QStringLiteral("%1, line %2: %3").arg(file).arg(error->line).arg(message));
        return;
    }

    if (error->domain == XML_FROM_SCHEMASV && error->node) {
        // Element 'a', attribute '{urn:n}b': 'x' is not a valid value...
        static const QRegularExpression attribute(QStringLiteral("^Element '[^']*', attribute '(?:\\{[^}]*\\})?([^']*)'"));
        const std::pair<xmlNode*, QString> value(static_cast<xmlNode*>(error->node), attribute.match(message).captured(1));
        if (error->code >= XML_SCHEMAV_CVC_DATATYPE_VALID_1_2_1 && error->code <= XML_SCHEMAV_CVC_DATATYPE_VALID_1_2_3) session->_refused.try_emplace(value, true);
        // Such as a pattern of a text, whose white space counts
        else if (error->code >= XML_SCHEMAV_CVC_FACET_VALID && error->code <= XML_SCHEMAV_CVC_ENUMERATION_VALID) session->_refused[value] = false;
    }
    if (error->domain == XML_FROM_SCHEMASV || error->domain == XML_FROM_VALID) {
        const auto* node = static_cast<const xmlNode*>(error->node);
        while (node && (node->type != XML_ELEMENT_NODE || !node->_private)) node = node->parent;
        long long position = -1;
        if (node) {
            position = static_cast<long long>(reinterpret_cast<intptr_t>(node->_private));
            position = std::max<long long>(0, wrapper->_text.lastIndexOf('<', position > 0 ? position - 1 : 0));
        }
        wrapper->addError(message, position);
        return;
    }

    const QString file = localPathOf(error->file);
    session->addDetail(file.isEmpty() ? message : QStringLiteral("%1, line %2: %3").arg(file).arg(error->line).arg(message));
}

bool LibXml2Session::trimRefusedValues() {
    const auto isSpace = [](xmlChar c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    bool isTrimmed = false;
    for (const auto& [value, isOnlyType] : _refused) {
        if (!isOnlyType) continue;
        const auto& [node, attribute] = value;
        xmlNode* first = node->children;
        if (!attribute.isEmpty() && node->type == XML_ELEMENT_NODE) {
            const xmlAttr* found = node->properties;
            while (found && text(found->name) != attribute) found = found->next;
            first = found ? found->children : NULL;
        }
        if (!first || first->type != XML_TEXT_NODE || first->next || !first->content) continue;
        const xmlChar* begin = first->content;
        const xmlChar* end = begin + xmlStrlen(begin);
        while (begin < end && isSpace(*begin)) ++begin;
        while (end > begin && isSpace(end[-1])) --end;
        if (end - begin == xmlStrlen(first->content)) continue;
        const QByteArray trimmed(reinterpret_cast<const char*>(begin), static_cast<qsizetype>(end - begin));
        xmlNodeSetContent(first, xml(trimmed.constData()));
        isTrimmed = true;
    }
    _refused.clear();
    return isTrimmed;
}

void LibXml2Session::addMessage(const char* format, va_list args) {
    char buffer[4096];
    std::vsnprintf(buffer, sizeof(buffer), format, args);
    _message += QString::fromUtf8(buffer);
    // A message ends with a new line, except for its first part with the place of the error
    while (true) {
        const qsizetype end = _message.indexOf(u'\n');
        if (end < 0) break;
        const QString line = _message.left(end).trimmed();
        _message.remove(0, end + 1);
        if (!line.isEmpty()) addDetail(line);
    }
}

void LibXml2Session::onMessage(void* session, const char* format, ...) {
    va_list args;
    va_start(args, format);
    static_cast<LibXml2Session*>(session)->addMessage(format, args);
    va_end(args);
}

///////////////////////////////////////////////////////////////////////////////

LibXml2Wrapper::LibXml2Wrapper(const char* xml, size_t size, const std::wstring& path, bool positionsInCharacters)
    : _text(xml, static_cast<qsizetype>(size)), _url(path.empty() ? QByteArray("document.xml") : urlOf(QString::fromStdWString(path))),
      _positionsInCharacters(positionsInCharacters) {
}

int LibXml2Wrapper::getCapabilities() {
    return XmlCapabilityType::ALL_OPTIONS;
}

void LibXml2Wrapper::addError(const QString& reason, long long position) {
    if (this->errors.size() >= maxKeptErrors || (msxmloptions.multipleErrorMessages == 0 && !this->errors.empty())) return;

    ErrorEntryType error{ false, 0, 0, 0, reason.toStdWString() };
    if (position >= 0) {
        if (_lineStarts.empty()) {
            _lineStarts.push_back(0);
            for (qsizetype i = 0; i < _text.size(); ++i) {
                if (_text[i] == '\n' || (_text[i] == '\r' && (i + 1 >= _text.size() || _text[i + 1] != '\n'))) _lineStarts.push_back(i + 1);
            }
        }
        const size_t pos = static_cast<size_t>(std::min<long long>(position, _text.size()));
        const auto line = std::upper_bound(_lineStarts.begin(), _lineStarts.end(), pos) - 1;
        const auto length = [this](size_t from, size_t to) {
            const char* data = _text.constData();
            return _positionsInCharacters ? static_cast<size_t>(std::count_if(data + from, data + to, [](char c) { return (c & 0xC0) != 0x80; })) : to - from;
        };
        error.positioned = true;
        error.line = (line - _lineStarts.begin()) + 1;
        error.linepos = length(*line, pos) + 1;
        error.filepos = length(0, pos) + 1;
    }
    this->errors.push_back(error);
}

bool LibXml2Wrapper::checkSyntax() {
    this->resetErrors();
    LibXml2Session session(this);
    const bool isResolved = msxmloptions.resolveExternals > 0 && !config.doPreventXXE;
    const DocPtr doc = session.parseText(isResolved ? LibXml2Session::External::All : LibXml2Session::External::None, isResolved ? XML_PARSE_NOENT : 0);
    if (doc && isResolved && !session.notRead.isEmpty()) this->addError(session.details());
    return this->errors.empty();
}

// The schemas that the document names, as a schema that imports them, or an empty text if there are none
static QByteArray schemaOfDocument(xmlDoc* doc, LibXml2Session& session, QStringList& notFound) {
    std::vector<std::pair<QString, QString>> schemas; // namespace and location
    const auto add = [&schemas](const QString& ns, const QString& location) {
        if (std::none_of(schemas.begin(), schemas.end(), [&ns](const auto& schema) { return schema.first == ns; })) schemas.emplace_back(ns, location);
    };
    for (xmlNode* node = xmlDocGetRootElement(doc); node; node = nextNode(node)) {
        if (node->type != XML_ELEMENT_NODE || !node->properties) continue;
        if (const TextPtr location(xmlGetNsProp(node, xml("schemaLocation"), xml(instanceNamespace))); location) {
            const QStringList words = text(location.get()).simplified().split(u' ', Qt::SkipEmptyParts);
            for (qsizetype i = 0; i + 1 < words.size(); i += 2) add(words[i], words[i + 1]);
        }
        if (const TextPtr location(xmlGetNsProp(node, xml("noNamespaceSchemaLocation"), xml(instanceNamespace))); location) {
            add(QString(), text(location.get()).trimmed());
        }
    }
    if (schemas.empty()) return QByteArray();

    // An import without a namespace needs a schema that has one
    QByteArray result = QByteArray("<xs:schema xmlns:xs=\"") + schemaNamespace + "\" targetNamespace=\"urn:notepad-plus-plus:xmltools\">";
    for (const auto& [ns, location] : schemas) {
        const QString path = session.localPath(location);
        if (path.isEmpty() || !QFileInfo(path).isFile()) {
            notFound << LibXml2Session::reasonNotRead(location, path);
            continue;
        }
        result += "<xs:import ";
        if (!ns.isEmpty()) result += "namespace=\"" + ns.toHtmlEscaped().toUtf8() + "\" ";
        result += "schemaLocation=\"" + QString::fromUtf8(urlOf(path)).toHtmlEscaped().toUtf8() + "\"/>";
    }
    return result + "</xs:schema>";
}

bool LibXml2Wrapper::checkValidity(std::wstring schemaFilename, std::wstring validationNamespace) {
    using External = LibXml2Session::External;
    this->resetErrors();
    LibXml2Session session(this);
    const DocPtr doc = session.parseText(config.doPreventXXE ? External::Dtd : External::All, XML_PARSE_NOENT);
    if (!doc) return false;

    const auto addWithDetails = [this, &session](const QString& reason) {
        this->addError(session.details().isEmpty() ? reason : reason + QStringLiteral("\r\n") + session.details());
        return false;
    };

    // After the document's own files, as this lists what the schemas miss
    const QStringList notReadByDocument = session.notRead;
    DocPtr schemaDoc;
    if (!schemaFilename.empty()) {
        session.clearDetails();
        schemaDoc = session.parseFile(session.localPath(QString::fromStdWString(schemaFilename)), External::All, XML_PARSE_NOENT);
        if (!schemaDoc) return addWithDetails(QStringLiteral("The referenced schema is detected as being invalid. Please fix it before using it as validation schema."));

        const xmlNode* root = xmlDocGetRootElement(schemaDoc.get());
        const TextPtr target(root ? xmlGetNoNsProp(root, xml("targetNamespace")) : NULL);
        const QString ns = target ? text(target.get()) : QString();
        if (!isElement(root, "schema", schemaNamespace)) return addWithDetails(QStringLiteral("Invalid schema or missing namespace."));
        if (ns != QString::fromStdWString(validationNamespace).trimmed()) {
            return addWithDetails(ns.isEmpty() ? QStringLiteral("Invalid schema or missing namespace.\r\nThe schema has no target namespace.")
                : QStringLiteral("Invalid schema or missing namespace.\r\nThe target namespace of the schema is \"%1\".").arg(ns));
        }
    }
    else {
        QStringList notFound;
        const QByteArray schema = schemaOfDocument(doc.get(), session, notFound);
        if (!notFound.isEmpty()) {
            this->addError(QStringLiteral("The document's schema cannot be used.\r\n") + notFound.join(QStringLiteral("\r\n")));
            return false;
        }
        if (!schema.isEmpty()) {
            schemaDoc.reset(xmlReadMemory(schema.constData(), static_cast<int>(schema.size()), "schemas.xsd", NULL, XML_PARSE_NONET));
        }
    }

    if (schemaDoc) {
        session.clearDetails();
        std::unique_ptr<xmlSchemaParserCtxt, Free<xmlSchemaFreeParserCtxt>> parser(xmlSchemaNewDocParserCtxt(schemaDoc.get()));
        std::unique_ptr<xmlSchema, Free<xmlSchemaFree>> schema(parser ? xmlSchemaParse(parser.get()) : NULL);
        if (!schema) return addWithDetails(QStringLiteral("Invalid schema or missing namespace."));

        std::unique_ptr<xmlSchemaValidCtxt, Free<xmlSchemaFreeValidCtxt>> validator(xmlSchemaNewValidCtxt(schema.get()));
        int result = validator ? xmlSchemaValidateDoc(validator.get(), doc.get()) : -1;
        if (session.trimRefusedValues()) {
            this->resetErrors();
            result = xmlSchemaValidateDoc(validator.get(), doc.get());
        }
        if (result != 0 && this->errors.empty()) return addWithDetails(QStringLiteral("The document could not be validated."));
        return this->errors.empty();
    }

    const xmlDtd* dtd = doc->intSubset;
    if (!dtd) {
        this->addError(QStringLiteral("The document names neither a schema nor a DTD."));
        return false;
    }
    if (dtd->SystemID) {
        const QString name = text(dtd->SystemID);
        const QString path = session.localPath(name);
        const bool isMissing = std::any_of(notReadByDocument.begin(), notReadByDocument.end(), [&](const QString& other) {
            return other == name || (!path.isEmpty() && session.localPath(other) == path);
        });
        if (isMissing) {
            this->addError(QStringLiteral("The document's DTD cannot be used.\r\n") + LibXml2Session::reasonNotRead(name, path));
            return false;
        }
    }
    std::unique_ptr<xmlValidCtxt, Free<xmlFreeValidCtxt>> validator(xmlNewValidCtxt());
    const int isValid = validator ? xmlValidateDocument(validator.get(), doc.get()) : 0;
    if (!isValid && this->errors.empty()) return addWithDetails(QStringLiteral("The document could not be validated."));
    return this->errors.empty();
}

// Registers the prefixes of declarations like "xmlns:a='...' xmlns:b='...'"
static bool registerNamespaces(xmlXPathContext* context, const std::wstring& declarations) {
    const QByteArray element = "<x " + QString::fromStdWString(declarations).toUtf8() + "/>";
    const DocPtr doc(xmlReadMemory(element.constData(), static_cast<int>(element.size()), "namespaces", NULL, XML_PARSE_NONET));
    const xmlNode* root = doc ? xmlDocGetRootElement(doc.get()) : NULL;
    if (!root) return false;
    for (const xmlNs* ns = root->nsDef; ns; ns = ns->next) {
        if (ns->prefix && ns->href) xmlXPathRegisterNs(context, ns->prefix, ns->href);
    }
    return true;
}

std::vector<XPathResultEntryType> LibXml2Wrapper::xpathEvaluate(std::wstring xpath, std::wstring ns) {
    std::vector<XPathResultEntryType> res;
    this->resetErrors();
    LibXml2Session session(this);
    const bool isResolved = msxmloptions.resolveExternals > 0 && !config.doPreventXXE;
    const DocPtr doc = session.parseText(isResolved ? LibXml2Session::External::All : LibXml2Session::External::None, XML_PARSE_NOENT);
    if (!doc) return res;
    removeBlankText(doc.get());

    session.clearDetails();
    std::unique_ptr<xmlXPathContext, Free<xmlXPathFreeContext>> context(xmlXPathNewContext(doc.get()));
    std::unique_ptr<xmlXPathObject, Free<xmlXPathFreeObject>> result;
    if (context) {
        context->node = reinterpret_cast<xmlNode*>(doc.get());
        if (registerNamespaces(context.get(), msxmloptions.selectionNamespace) && registerNamespaces(context.get(), ns)) {
            result.reset(xmlXPathEvalExpression(xml(QString::fromStdWString(xpath).toUtf8()), context.get()));
        }
    }
    if (!result) {
        const QString details = session.details();
        this->addError(QStringLiteral("Error: error on XPath expression, or missing namespace definition.") + (details.isEmpty() ? QString() : QStringLiteral("\r\n") + details));
        return res;
    }

    if (result->type != XPATH_NODESET) { // of a function such as count(), which MSXML does not give
        const TextPtr value(xmlXPathCastToString(result.get()));
        res.push_back({ result->type == XPATH_BOOLEAN ? L"boolean" : (result->type == XPATH_NUMBER ? L"number" : L"string"), L"", wide(value.get()) });
        return res;
    }

    xmlNodeSet* nodes = result->nodesetval;
    if (nodes) xmlXPathNodeSetSort(nodes);
    for (int i = 0; nodes && i < nodes->nodeNr; ++i) {
        const xmlNode* node = nodes->nodeTab[i];
        if (node->type == XML_NAMESPACE_DECL) {
            const auto* declaration = reinterpret_cast<const xmlNs*>(node);
            res.push_back({ L"namespace", declaration->prefix ? wide(declaration->prefix) : L"", wide(declaration->href) });
            continue;
        }
        std::wstring value;
        if (node->type == XML_ELEMENT_NODE) {
            // The direct text children, and not those of its descendants
            for (const xmlNode* child = node->children; child; child = child->next) {
                if (child->type == XML_TEXT_NODE || child->type == XML_CDATA_SECTION_NODE) value += wide(child->content);
            }
        }
        else if (node->type != XML_DOCUMENT_NODE) {
            const TextPtr content(xmlNodeGetContent(node));
            value = wide(content.get());
        }
        res.push_back({ nodeTypeName(node), nodeName(node).toStdWString(), value });
    }
    return res;
}

bool getNextParam(const std::wstring& str, size_t& pos, std::wstring& key, std::wstring& val) {
    constexpr const wchar_t* spaces = L" \t\r\n";
    const size_t keyStart = str.find_first_not_of(spaces, pos);
    if (keyStart == std::wstring::npos) return false;
    const size_t equals = str.find(L'=', keyStart);
    if (equals == std::wstring::npos || equals == keyStart) return false;
    key = str.substr(keyStart, str.find_last_not_of(spaces, equals - 1) - keyStart + 1);

    const size_t valStart = str.find_first_not_of(spaces, equals + 1);
    if (valStart == std::wstring::npos) return false;
    if (str[valStart] == L'\'' || str[valStart] == L'"') {
        const size_t valEnd = std::min(str.find(str[valStart], valStart + 1), str.size());
        val = str.substr(valStart + 1, valEnd - valStart - 1);
        pos = std::min(valEnd + 1, str.size());
    }
    else {
        const size_t valEnd = std::min(str.find_first_of(spaces, valStart), str.size());
        val = str.substr(valStart, valEnd - valStart);
        pos = valEnd;
    }
    return true;
}

// The bytes as UTF-8, from the encoding that a stylesheet asks for
static std::string toUtf8(const QByteArray& data, const char* encoding) {
    xmlCharEncodingHandler* handler = encoding ? xmlFindCharEncodingHandler(encoding) : NULL;
    if (!handler || !qstricmp(encoding, "UTF-8") || !qstricmp(encoding, "UTF8")) {
        if (handler) xmlCharEncCloseFunc(handler);
        return data.toStdString();
    }

    std::unique_ptr<xmlBuffer, Free<xmlBufferFree>> in(xmlBufferCreate()), out(xmlBufferCreate());
    std::string result = data.toStdString();
    if (in && out && xmlBufferAdd(in.get(), xml(data), static_cast<int>(data.size())) == 0) {
        while (xmlBufferLength(in.get()) > 0 && xmlCharEncInFunc(handler, out.get(), in.get()) > 0) {}
        if (xmlBufferLength(in.get()) == 0) {
            result.assign(reinterpret_cast<const char*>(xmlBufferContent(out.get())), xmlBufferLength(out.get()));
            if (result.starts_with("\xEF\xBB\xBF")) result.erase(0, 3); // of UTF-16
        }
    }
    xmlCharEncCloseFunc(handler);
    return result;
}

bool LibXml2Wrapper::xslTransform(std::wstring xslfile, XSLTransformResultType* out, std::wstring options) {
    using External = LibXml2Session::External;
    this->resetErrors();
    LibXml2Session session(this);
    const External external = config.doPreventXXE ? External::Dtd : External::All;

    // The document may be either the XML or the stylesheet, and then the file is the XML
    DocPtr own = session.parseText(external, XML_PARSE_NOENT);
    if (!own) return false;
    const bool ownIsXml = !isStylesheet(own.get());
    if (!ownIsXml) { // read as libxslt wants it
        own = session.parseText(external, XSLT_PARSE_OPTIONS);
        if (!own) return false;
    }

    const auto addWithDetails = [this, &session](const QString& reason) {
        this->addError(session.details().isEmpty() ? reason : reason + QStringLiteral("\r\n") + session.details());
        return false;
    };

    session.clearDetails();
    DocPtr other = session.parseFile(session.localPath(QString::fromStdWString(xslfile)), external, ownIsXml ? XSLT_PARSE_OPTIONS : XML_PARSE_NOENT);
    if (!other) {
        return addWithDetails(ownIsXml ? QStringLiteral("An error occurred during XSL loading. Please check XSL validity. Transformation aborted.")
            : QStringLiteral("An error occurred during XML loading. Please check XML validity. Transformation aborted."));
    }
    const DocPtr source = std::move(ownIsXml ? own : other);
    DocPtr stylesheetDoc = std::move(ownIsXml ? other : own);

    session.clearDetails();
    std::unique_ptr<xsltStylesheet, Free<xsltFreeStylesheet>> stylesheet(xsltParseStylesheetDoc(stylesheetDoc.get()));
    if (stylesheet) stylesheetDoc.release(); // it has the document now
    if (!stylesheet || stylesheet->errors > 0) return addWithDetails(QStringLiteral("The XSL stylesheet is not valid. Transformation aborted."));

    session.clearDetails();
    std::unique_ptr<xsltTransformContext, Free<xsltFreeTransformContext>> context(xsltNewTransformContext(stylesheet.get(), source.get()));
    std::unique_ptr<xsltSecurityPrefs, Free<xsltFreeSecurityPrefs>> security(xsltNewSecurityPrefs());
    if (!context || !security) return addWithDetails(QStringLiteral("An error occurred during XSL transformation"));

    // A stylesheet does not write files or use the network, and reads files only when the option for it is on
    for (const xsltSecurityOption option : { XSLT_SECPREF_WRITE_FILE, XSLT_SECPREF_CREATE_DIRECTORY, XSLT_SECPREF_READ_NETWORK, XSLT_SECPREF_WRITE_NETWORK }) {
        xsltSetSecurityPrefs(security.get(), option, xsltSecurityForbid);
    }
    const bool canReadFiles = msxmloptions.allowDocumentFunction > 0;
    xsltSetSecurityPrefs(security.get(), XSLT_SECPREF_READ_FILE, canReadFiles ? xsltSecurityAllow : xsltSecurityForbid);
    xsltSetCtxtSecurityPrefs(security.get(), context.get());

    std::wstring key, val;
    for (size_t pos = 0; getNextParam(options, pos, key, val);) {
        xsltQuoteOneUserParam(context.get(), xml(QString::fromStdWString(key).toUtf8()), xml(QString::fromStdWString(val).toUtf8()));
    }

    const DocPtr result(xsltApplyStylesheetUser(stylesheet.get(), source.get(), NULL, NULL, NULL, context.get()));
    if (!result || context->state != XSLT_STATE_OK) {
        if (!canReadFiles && session.details().contains(QStringLiteral("read rights"))) {
            return addWithDetails(QStringLiteral("An error occurred during XSL transformation\r\nThe stylesheet reads a file with document(), which \"Allow document function\" in the options permits."));
        }
        return addWithDetails(QStringLiteral("An error occurred during XSL transformation"));
    }

    xmlChar* bytes = NULL;
    int length = 0;
    if (xsltSaveResultToString(&bytes, &length, result.get(), stylesheet.get()) < 0) return addWithDetails(QStringLiteral("An unexpected error occurred during XSL transformation"));
    const TextPtr owned(bytes);

    const xmlChar* encoding = NULL;
    XSLT_GET_IMPORT_PTR(encoding, stylesheet.get(), encoding)
    out->encoding = encoding ? reinterpret_cast<const char*>(encoding) : "";
    out->data = bytes ? toUtf8(QByteArray(reinterpret_cast<const char*>(bytes), length), encoding ? out->encoding.c_str() : NULL) : std::string();
    return true;
}

std::wstring libXml2Version() {
    initializeLibraries();
    const int version = QByteArray(xmlParserVersion).left(5).toInt(); // "21504", with more after it in some builds
    return QStringLiteral("%1.%2.%3").arg(version / 10000).arg(version / 100 % 100).arg(version % 100).toStdWString();
}
