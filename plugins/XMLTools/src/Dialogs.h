// The dialogs of XML Tools. Qt port: written with Qt, in place of the original's MFC ones. The controls have the numbers of
// the original's resources in "nppId".
#pragma once

#include "StdAfx.h"

#include <string>

class QWidget;

// The options, which stay open next to the editor and are taken over with OK
void optionsDlg();

// The version, the home page and the author's donation page
void aboutBox();

// A window with a longer text
void showMessageDlg(const std::wstring& message);

void showXPathEvalDlg();
void showXSLTransformDlg();

// Asks for the schema of a document that names none. False if it is cancelled.
bool askForSchema(const std::wstring& rootElement, std::wstring& schema, std::wstring& validationNamespace);
