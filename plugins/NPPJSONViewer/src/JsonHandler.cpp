#include "JsonHandler.h"

#include <algorithm>
#include <string_view>

namespace rj = rapidjson;


JsonHandler::JsonHandler(const ParseOptions& options)
    : m_parseOptions(options)
{
}

auto JsonHandler::GetCompressedJson(const std::string& jsonText) -> Result
{
    rj::StringBuffer                                                                                sb;
    rj::Writer<rj::StringBuffer, rj::UTF8<>, rj::UTF8<>, rj::CrtAllocator, rj::kWriteNanAndInfFlag> handler(sb);

    return ParseJson<flgBaseWriter>(jsonText, sb, handler);
}

auto JsonHandler::FormatJson(const std::string& jsonText, LE le, LF lf, char indentChar, unsigned indentLen) -> Result
{
    rj::StringBuffer                                                                                      sb;
    rj::PrettyWriter<rj::StringBuffer, rj::UTF8<>, rj::UTF8<>, rj::CrtAllocator, rj::kWriteNanAndInfFlag> handler(sb);
    handler.SetLineEnding(le);
    handler.SetFormatOptions(lf);
    handler.SetIndent(indentChar, indentLen);

    return ParseJson<flgBaseWriter>(jsonText, sb, handler);
}

auto JsonHandler::FormatJsonLines(const std::string& jsonText, LE le, LF lf, char indentChar, unsigned indentLen) -> Result
{
    const std::string eol = le == LE::kCrLf ? "\r\n" : le == LE::kCr ? "\r" : "\n";
    std::string output;
    size_t start = 0;
    size_t lineNumber = 1;
    bool hasRecord = false;

    while (start < jsonText.size())
    {
        const size_t end = jsonText.find_first_of("\r\n", start);
        const std::string line = jsonText.substr(start, end == std::string::npos ? end : end - start);
        if (line.find_first_not_of(" \t") != std::string::npos)
        {
            auto result = FormatJson(line, le, lf, indentChar, indentLen);
            if (!result)
            {
                result.error().position += static_cast<int>(start);
                result.error().message = "Line " + std::to_string(lineNumber) + ": " + result.error().message;
                return std::unexpected(result.error());
            }
            if (hasRecord)
                output += eol;
            output += *result;
            hasRecord = true;
        }

        if (end == std::string::npos)
            break;
        start = end + 1;
        if (jsonText[end] == '\r' && start < jsonText.size() && jsonText[start] == '\n')
            ++start;
        ++lineNumber;
    }

    if (!hasRecord)
        return FormatJson(jsonText, le, lf, indentChar, indentLen);

    if (!jsonText.empty() && (jsonText.back() == '\r' || jsonText.back() == '\n'))
        output += eol;

    return output;
}

auto JsonHandler::SortJsonByKey(const std::string& jsonText, LE le, LF lf, char indentChar, unsigned indentLen) -> Result
{
    auto result = ValidateJson(jsonText);
    if (!result)
        return std::unexpected(result.error());

    // Sort the JSON string
    auto sorted = SortJsonText(jsonText);
    return FormatJson(sorted, le, lf, indentChar, indentLen);
}

auto JsonHandler::ValidateJson(const std::string& jsonText) -> Result
{
    rj::StringBuffer                                                                                sb;
    rj::Writer<rj::StringBuffer, rj::UTF8<>, rj::UTF8<>, rj::CrtAllocator, rj::kWriteNanAndInfFlag> handler(sb);

    return ParseJson<flgBaseWriter>(jsonText, sb, handler);
}

void JsonHandler::SortJsonObject(rj::Value& jsonObject) const
{
    if (!jsonObject.IsObject())
    {
        return;
    }

    // Qt port: the members themselves are sorted. A key that is there twice lost a value when they were looked up by key.
    std::stable_sort(
        jsonObject.MemberBegin(),
        jsonObject.MemberEnd(),
        [](const auto& a, const auto& b)
        {
            return std::string_view(a.name.GetString(), a.name.GetStringLength()) < std::string_view(b.name.GetString(), b.name.GetStringLength());
        });
}

void JsonHandler::SortJsonRecursively(rj::Value& jsonValue, rj::Document::AllocatorType& allocator) const
{
    if (jsonValue.IsObject())
    {
        SortJsonObject(jsonValue);

        // Recursively sort any nested objects
        for (rj::Value::MemberIterator itr = jsonValue.MemberBegin(); itr != jsonValue.MemberEnd(); ++itr)
        {
            SortJsonRecursively(itr->value, allocator);
        }
    }
    else if (jsonValue.IsArray())
    {
        // If it's an array, sort each element (in case of nested objects)
        for (rj::SizeType i = 0; i < jsonValue.Size(); i++)
        {
            SortJsonRecursively(jsonValue[i], allocator);
        }
    }
}

auto JsonHandler::SortJsonText(const std::string& jsonString) const -> std::string
{
    rj::Document document;

    // TODO: Find some better way
    constexpr auto flgBase_comment = flgBaseReader | rj::kParseCommentsFlag;
    constexpr auto flgBase_comma   = flgBaseReader | rj::kParseTrailingCommasFlag;
    constexpr auto flgBase_Both    = flgBase_comma | flgBase_comment;

    if (m_parseOptions.bIgnoreComment && m_parseOptions.bIgnoreTrailingComma)
    {
        if (document.Parse<flgBase_Both>(jsonString.c_str()).HasParseError())
        {
            return "";
        }
    }

    else if (!m_parseOptions.bIgnoreComment && m_parseOptions.bIgnoreTrailingComma)
    {
        if (document.Parse<flgBase_comma>(jsonString.c_str()).HasParseError())
        {
            return "";
        }
    }

    else if (m_parseOptions.bIgnoreComment && !m_parseOptions.bIgnoreTrailingComma)
    {
        if (document.Parse<flgBase_comment>(jsonString.c_str()).HasParseError())
        {
            return "";
        }
    }

    else if (!m_parseOptions.bIgnoreComment && !m_parseOptions.bIgnoreTrailingComma)
    {
        if (document.Parse<flgBaseReader>(jsonString.c_str()).HasParseError())
        {
            return "";
        }
    }

    SortJsonRecursively(document, document.GetAllocator());

    rj::StringBuffer             buffer;
    rj::Writer<rj::StringBuffer> writer(buffer);
    document.Accept(writer);

    return buffer.GetString();
}
