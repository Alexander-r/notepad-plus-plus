#pragma once
#include "StdAfx.h"

#include <string>

enum class DBG_LEVEL :int {
	DBG_TRACE = 0,
	DBG_INFO = 1,
	DBG_WARNING = 2,
	DBG_ERROR = 3
};

void showDebugDlg();
void detroyDebugDlg();
void dbg(const char* line, DBG_LEVEL level = DBG_LEVEL::DBG_TRACE);
void dbg(const std::wstring& line, DBG_LEVEL level = DBG_LEVEL::DBG_TRACE);
void dbgln(const char* line, DBG_LEVEL level = DBG_LEVEL::DBG_TRACE);
void dbgln(const std::wstring& line, DBG_LEVEL level = DBG_LEVEL::DBG_TRACE);
