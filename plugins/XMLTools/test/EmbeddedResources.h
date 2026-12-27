// The documents of the tests. Qt port: read from their files, which are resources of the program on Windows.
#pragma once

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

constexpr const char* RC_test_pp_AutoCloseEmptyElement_child_in = "PrettyPrint/AutoCloseEmptyElement_child.in.xml";
constexpr const char* RC_test_pp_AutoCloseEmptyElement_child_out = "PrettyPrint/AutoCloseEmptyElement_child.out.xml";
constexpr const char* RC_test_pp_AutoCloseEmptyElement_in = "PrettyPrint/AutoCloseEmptyElement.in.xml";
constexpr const char* RC_test_pp_AutoCloseEmptyElement_out = "PrettyPrint/AutoCloseEmptyElement.out.xml";
constexpr const char* RC_test_pp_Comment_After_PI_in = "PrettyPrint/Comment_After_PI.in.xml";
constexpr const char* RC_test_pp_Comment_After_PI_out = "PrettyPrint/Comment_After_PI.out.xml";
constexpr const char* RC_test_pp_FullTest_in = "PrettyPrint/FullTest.in.xml";
constexpr const char* RC_test_pp_FullTest_out = "PrettyPrint/FullTest.out.xml";
constexpr const char* RC_test_pp_Test1_in = "PrettyPrint/Test1.in.xml";
constexpr const char* RC_test_pp_Test1_out = "PrettyPrint/Test1.out.xml";
constexpr const char* RC_test_pp_attributes_space_indented_in = "PrettyPrintIndentAttributes/space-indented.in.xml";
constexpr const char* RC_test_pp_attributes_space_indented_out = "PrettyPrintIndentAttributes/space-indented.out.xml";
constexpr const char* RC_test_pp_attributes_tab_indented_in = "PrettyPrintIndentAttributes/tab-indented.in.xml";
constexpr const char* RC_test_pp_attributes_tab_indented_out = "PrettyPrintIndentAttributes/tab-indented.out.xml";
constexpr const char* RC_test_pp_indent_input_1 = "PrettyPrintIndentOnly/Test1.in.xml";
constexpr const char* RC_test_pp_indent_output_1 = "PrettyPrintIndentOnly/Test1.out.xml";
constexpr const char* RC_test_pp_markupdecl_in = "PrettyPrint/markupdecl.in.xml";
constexpr const char* RC_test_pp_markupdecl_out = "PrettyPrint/markupdecl.out.xml";
constexpr const char* RC_test_pp_xmltag_not_closed_in = "PrettyPrint/xmltag_not_closed.in.xml";
constexpr const char* RC_test_pp_xmltag_not_closed_out = "PrettyPrint/xmltag_not_closed.out.xml";

inline std::string LoadEmbeddedResourceText(const char* name)
{
    std::ifstream file(std::string(XMLTOOLS_TEST_FILES) + name, std::ios::binary);
    if (!file)
    {
        std::cerr << "Missing test file " << name << std::endl;
        std::abort();
    }
    // With Windows' line endings, which Git gives the files there and the tests ask for
    std::string text;
    for (auto it = std::istreambuf_iterator<char>(file); it != std::istreambuf_iterator<char>(); ++it)
    {
        if (*it == '\n' && (text.empty() || text.back() != '\r'))
            text += '\r';
        text += *it;
    }
    return text;
}
