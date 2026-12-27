// Report.cpp: implementation of the Report class.
//
//////////////////////////////////////////////////////////////////////

#include "StdAfx.h"
#include "Report.h"

#include <cstdarg>

extern NppData nppData;

static std::wstring currentLog;

void Report::_printf_err(const std::wstring& ws) {
    ::MessageBox(nppData._nppHandle, ws.c_str(), L"XML Tools plugin", MB_OK | MB_ICONEXCLAMATION);
}

void Report::_printf_inf(const std::wstring& ws) {
    ::MessageBox(nppData._nppHandle, ws.c_str(), L"XML Tools plugin", MB_OK | MB_ICONINFORMATION);
}

std::wstring Report::str_format(const wchar_t* s, ...) {
    const std::wstring format = nppCompatWideFormat(s);
    // vswprintf does not tell how much room it needs
    for (size_t size = 1024; size <= (size_t(1) << 26); size *= 4) {
        std::wstring buffer(size, L'\0');
        va_list args;
        va_start(args, s);
        const int length = std::vswprintf(buffer.data(), buffer.size(), format.c_str(), args);
        va_end(args);
        if (length >= 0) {
            buffer.resize(length);
            return buffer;
        }
    }
    return format;
}

std::string Report::str_format(const char* s, ...) {
    char buffer[1024];
    va_list args;
    va_start(args, s);
    std::vsnprintf(buffer, sizeof(buffer), s, args);
    va_end(args);
    return buffer;
}

void Report::clearLog() {
    currentLog.clear();
}

std::wstring Report::getLog() {
    return currentLog;
}

void Report::registerError(const wchar_t* s) {
    currentLog += L"ERROR - ";
    currentLog += s;
    currentLog += L"\r\n";
}

void Report::registerMessage(const wchar_t* s) {
    currentLog += s;
    currentLog += L"\r\n";
}

std::string Report::ws2s(const std::wstring& s) {
    return QString::fromStdWString(s).toLocal8Bit().toStdString();
}

// The text as an editor holds it whose document has this encoding
std::string Report::castChar(std::wstring text, UniMode encoding) {
#ifdef _WIN32
    if (encoding == UniMode::uni8Bit) return ws2s(text);
#else
    (void)encoding; // the system's code page is UTF-8
#endif
    return ucs2ToUtf8(text);
}

std::wstring Report::utf8ToUcs2(const std::string& utf8Str) {
    return QString::fromStdString(utf8Str).toStdWString();
}

std::string Report::ucs2ToUtf8(const std::wstring& ucs2Str) {
    return QString::fromStdWString(ucs2Str).toStdString();
}
