#pragma once

#include "Report.h"
#include <sstream>
#include <vector>

struct XPathResultEntryType {
    std::wstring type;
    std::wstring name;
    std::wstring value;
};

struct XSLTransformResultType {
    std::string data;     // Qt port: always UTF-8, as an editor holds it
    std::string encoding; // Qt port: the name in the stylesheet's xsl:output, which the result is to be saved in
};

struct ErrorEntryType {
    bool positioned = false;     // true if position is revelant
    size_t line = 0;         // 1-based line number having the error
    size_t linepos = 0;      // 1-based position in line, in bytes
    size_t filepos = 0;      // 1-based position in whole stream, in bytes
    std::wstring reason; // error description
};

struct ErrorEntryDesc {
    HWND view = NULL; // Qt port: all with a value, as an error without a position left some of them out
    bool positioned = false;
    size_t line = 0;
    size_t linepos = 0;
    size_t filepos = 0;
    size_t numlines = 0;
    size_t maxannotwidth = 0;
    size_t width = 0;
    size_t start = 0;        // start position of the annotation, used to hightlight the annotations
                         // by default the value is 0, but might change if several annotations on a same line
    size_t length = 0;       // length of the annotation
    int style = 0;           // annotation style
};

enum XmlCapabilityType : int {
    GET_ERROR_DETAILS = 1 << 0, // the wrapped api can return errors details
    CHECK_SYNTAX      = 1 << 1, // the wrapped api can perform syntax check
    CHECK_VALIDITY    = 1 << 2, // the wrapped api can perform validity check
    EVALUATE_XPATH    = 1 << 3, // the wrapped api can perform xpath evaluation
    XSL_TRANSFORM     = 1 << 4, // the wrapped api can perform xsl transformation

    ALL_OPTIONS       = GET_ERROR_DETAILS | CHECK_SYNTAX | CHECK_VALIDITY | EVALUATE_XPATH | XSL_TRANSFORM
};

/*
* This abstract class is the interface for external XML-API wrappers.
* The purpose of this interface is to define the expected methods for
* an XML-API wrapper.
*/

class XmlWrapperInterface {
protected:
    std::vector<ErrorEntryType> errors;

    void resetErrors() {
        this->errors.clear();
    }

public:
    /*
    * Contructor
    * @param xml A pointer on the begin of xml buffer
    * @param size The xml buffer length
    */
    XmlWrapperInterface(const char* /*xml*/, size_t /*size*/) {}

    /* Default contructor */
    XmlWrapperInterface() {}

    /* Default destructor */
    virtual ~XmlWrapperInterface() {
        this->resetErrors();
    }

    /*
    * Inform about the interface capabilities
    * @return An integer composed of XmlCapabilityType elements
    */
    virtual int getCapabilities() = 0;

    /*
    * Perform syntax check
    * @return Return true if xml is well formed, otherwise false
    */
    virtual bool checkSyntax() = 0;

    /*
    * Perform validity check
    * @param schemaFilename Optional. A schema file path; required if schema is not declared in root element
    * @param validationNamespace Optional. A validation namespace
    * @return Return true if xml is valid, otherwise false
    */
    virtual bool checkValidity(std::wstring schemaFilename = L"", std::wstring validationNamespace = L"") = 0;

    /*
    * Perform xpath evaluation
    * @param xpath The expression to be evaluated
    * @param ns An optional string describing the required namespaces (ex: "xmlns:npp='http://notepad-plus-plus.org' xmlns:a='another-namespace'")
    * @param A vector containing all evaluation occurrences
    */
    virtual std::vector<XPathResultEntryType> xpathEvaluate(std::wstring xpath, std::wstring ns = L"") = 0;

    /*
    * Perform xsl transformation
    * @param xslfile The path of XSL transformation stylesheet
    * @param out A reference to the output object; the output object is updated with transformation result
    * @param options Parameters passed to transformer
    * @param The transformation result as a XSLTransformResultType object
    * @return The function retruns true if transformation could be done without error; if errors occurred, it returns false
    */
    virtual bool xslTransform(std::wstring xslfile, XSLTransformResultType* out, std::wstring options = L"") = 0;

    /*
    * Get errors of last executed action
    * @return A vector of errors descriptions
    */
    std::vector<ErrorEntryType> getLastErrors() {
        return this->errors;
    }
};
