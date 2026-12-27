// XMLTools.h : main header file for the plugin
//

#pragma once

#include "XmlWrapperInterface.h"
#include "Config.h"
#include "Debug.h"
#include <string>

//---------------------------------------------------------------------------

#define XMLTOOLS_VERSION_NUMBER L"3.1.1.14 beta"
#define XMLTOOLS_HOMEPAGE_URL L"https://github.com/morbac/xmltools"
#define XMLTOOLS_VERSION_STATUS L"Qt port"

extern ErrorEntryDesc displayXMLError(std::wstring wmsg, HWND view = NULL, size_t line = 0, size_t linepos = 0, size_t filepos = 0, int forcedMode = ERRORS_DISPLAY_MODE_DEFAULT);
extern void displayXMLErrors(std::vector<ErrorEntryType> errors, HWND view = NULL, const wchar_t* szDesc = NULL, int forcedMode = ERRORS_DISPLAY_MODE_DEFAULT);
extern void clearErrors(HWND view = NULL, bool force = false);
extern void registerError(ErrorEntryDesc err);
extern void printCurrentXPathInStatusbar();

void savePluginParams();
