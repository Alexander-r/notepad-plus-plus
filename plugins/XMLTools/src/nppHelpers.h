#pragma once
#include "StdAfx.h"
#include "PluginInterface.h"

extern int initDocIterator();
extern bool hasNextDoc(int* iter);
extern NppData nppData;
extern HWND getCurrentHScintilla(int which);
extern HWND getCurrentHScintilla();	// Qt port

#include "ScintillaDoc.h"
void nppMultiDocumentCommand(const std::wstring &debugname, void (*action)(ScintillaDoc&));
void nppDocumentCommand(const std::wstring& debugname, void (*action)(ScintillaDoc&));

// Qt port: the XML engine with an editor's document
#include "XmlWrapperInterface.h"
#include <memory>
std::unique_ptr<XmlWrapperInterface> documentWrapper(HWND view);
std::string documentText(HWND view);	// as UTF-8
std::wstring currentDocumentFolder();
