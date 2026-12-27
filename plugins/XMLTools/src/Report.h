// Report.h: interface for the Report class.
//
// Qt port: what the plugin uses of it, with Qt's conversions of text.
#pragma once

#include "StdAfx.h"

#include <string>

// from NPP source "Parameters.h"
enum class UniMode {uni8Bit=0, uniUTF8=1, uni16BE=2, uni16LE=3, uniCookie=4, uni7Bit=5, uni16BE_NoBOM=6, uni16LE_NoBOM=7, uniEnd};

class Report
{
public:
  static void _printf_err(const std::wstring& ws);
  static void _printf_inf(const std::wstring& ws);

  static void clearLog();
  static std::wstring getLog();

  static void registerError(const wchar_t* s);
  static void registerMessage(const wchar_t* s);

  // The formats are Windows' own, in which "%s" is a wide string in a wide format
  static std::wstring str_format(const wchar_t* s, ...);
  static std::string str_format(const char* s, ...);

  static std::string ws2s(const std::wstring& s); // to the system's code page

  static std::string castChar(std::wstring text, UniMode encoding);

  static std::wstring utf8ToUcs2(const std::string& utf8Str);
  static std::string ucs2ToUtf8(const std::wstring& ucs2Str);
};
