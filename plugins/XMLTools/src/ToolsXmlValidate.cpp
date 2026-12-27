#include "StdAfx.h"
#include "Scintilla.h"
#include "PluginInterface.h"
#include "nppHelpers.h"
#include "Report.h"
#include "XMLTools.h"
#include "XmlParser.h"
#include "Dialogs.h"

#include "XmlWrapperInterface.h"

#include <string>

using namespace QuickXml;

int performXMLCheck(int informIfNoError) {
    dbgln("performXMLCheck()");

    int res = 0;
    HWND hCurrentEditView = getCurrentHScintilla();

    clearErrors(hCurrentEditView);

    auto t_start = clockMs();

    // Qt port: the wrapper knows the document's folder, which the original makes the current one
    std::unique_ptr<XmlWrapperInterface> wrapper = documentWrapper(hCurrentEditView);
    bool isok = wrapper->checkSyntax();

    auto t_end = clockMs();
    dbgln(L"crunch time: " + std::to_wstring(t_end - t_start) + L" ms", DBG_LEVEL::DBG_INFO);

    if (isok) {
        if (informIfNoError) {
            Report::_printf_inf(L"No error detected.");
        }
    }
    else {
        displayXMLErrors(wrapper->getLastErrors(), hCurrentEditView, L"XML Parsing error");
    }

    return res;
}

void autoXMLCheck() {
    dbgln("autoXMLCheck()");

    performXMLCheck(0);
}

void manualXMLCheck() {
    dbgln("manualXMLCheck()");

    performXMLCheck(1);
}

///////////////////////////////////////////////////////////////////////////////

void XMLValidation(int informIfNoError) {
    dbgln("XMLValidation()");

    // 1. check xml syntax
    HWND hCurrentEditView = getCurrentHScintilla();

    clearErrors(hCurrentEditView);

    std::unique_ptr<XmlWrapperInterface> wrapper = documentWrapper(hCurrentEditView);

    bool isok = wrapper->checkSyntax();

    if (isok) {
        // check if a schema prompt is requested
        // Qt port: the attributes of all elements, as the validation takes them
        bool hasSchemaOrDTD = !wrapper->xpathEvaluate(L"//@xsi:noNamespaceSchemaLocation | //@xsi:schemaLocation", L"xmlns:xsi='http://www.w3.org/2001/XMLSchema-instance'").empty();

        if (!hasSchemaOrDTD) {
            // search for DTD - this will be done using QuickXml
            const std::string data = documentText(hCurrentEditView);
            XmlParser parser(data.c_str(), data.size());
            XmlToken token = undefinedToken;
            do {
                token = parser.parseUntil(XmlTokenType::DeclarationBeg | XmlTokenType::DeclarationSelfClosing | XmlTokenType::TagOpening);
                // Qt port: a DTD without a part in the document, as in <!DOCTYPE note SYSTEM "note.dtd">, is a self closing one
                if (token.type != XmlTokenType::TagOpening && token.type != XmlTokenType::EndOfFile && !strncmp(token.chars, "<!DOCTYPE", 9)) {
                    hasSchemaOrDTD = true;
                    break;
                }
            } while (token.type != XmlTokenType::EndOfFile && token.type != XmlTokenType::TagOpening);
        }

        if (hasSchemaOrDTD) {
            if (!wrapper->checkValidity()) {
                displayXMLErrors(wrapper->getLastErrors(), hCurrentEditView, L"XML Validation error");
            }
            else if (informIfNoError) { // Qt port: and not on every save
                Report::_printf_inf(L"No error detected.");
            }
        }
        else {
            // if noNamespaceSchemaLocation or schemaLocation attributes are not present,
            // we must prompt for XSD to user and create a schema cache
            std::vector<XPathResultEntryType> nodes = wrapper->xpathEvaluate(L"/*", L"");
            std::wstring schema, validationNamespace;
            if (askForSchema(nodes.size() == 1 ? nodes.at(0).name : L"", schema, validationNamespace)) {
                if (!wrapper->checkValidity(schema, validationNamespace)) {
                    displayXMLErrors(wrapper->getLastErrors(), hCurrentEditView, L"XML Validation error");
                }
                else {
                    Report::_printf_inf(L"No error detected.");
                }
            }
        }
    }
    else {
        // Qt port: the errors are shown too, and the message only when the command was called
        displayXMLErrors(wrapper->getLastErrors(), hCurrentEditView, L"XML Parsing error");
        if (informIfNoError) {
            Report::_printf_inf(L"Please fix xml syntax first.");
        }
    }
}

void autoValidation() {
    dbgln("autoValidation()");

    XMLValidation(0);
}

void manualValidation() {
    dbgln("manualValidation()");

    XMLValidation(1);
}
