#include "StdAfx.h"
#include <algorithm>
#include "Scintilla.h"
#include "PluginInterface.h"
#include "nppHelpers.h"
#include "Report.h"
#include "XMLTools.h"
#include "XmlWrapperInterface.h"
#include "Dialogs.h"

#include <QWidget>

#include <map>

std::map<LRESULT, bool> hasAnnotations;
std::map<LRESULT, std::vector<ErrorEntryDesc>> xmlErrors;
std::map<LRESULT, size_t> currentError;

// Shows a line in the middle of the editor, and as much of the message below it as leaves the error's place in view.
// Qt port: written anew, as the original takes the width of the message in pixels for a number of characters, and scrolls
// the line out of the view with it.
// @param view the view hwnd
// @param line the 1-based line position (first line is the line 1)
// @param messageWidth the width of the message in pixels, which begins below the error's place
// @param left the width in pixels of the line's text before the error's place
void centerOnPosition(HWND view, size_t line, size_t messageWidth, size_t left) {
    // force uncollapse target line and ensure line is visible
    ::SendMessage(view, SCI_ENSUREVISIBLE, line - 1, 0);
    ::SendMessage(view, SCI_GOTOLINE, line - 1, 0);

    const LRESULT visible = ::SendMessage(view, SCI_VISIBLEFROMDOCLINE, line - 1, 0);
    const LRESULT onscreen = ::SendMessage(view, SCI_LINESONSCREEN, 0, 0);
    ::SendMessage(view, SCI_SETFIRSTVISIBLELINE, std::max<LRESULT>(0, visible - onscreen / 2), 0);

    int margins = 0;
    for (LRESULT i = ::SendMessage(view, SCI_GETMARGINS, 0, 0) - 1; i >= 0; --i) {
        margins += static_cast<int>(::SendMessage(view, SCI_GETMARGINWIDTHN, i, 0));
    }
    const int border = 30;
    const int width = view->width() - margins - border;
    const int scroll = std::min(static_cast<int>(left + messageWidth) - width, static_cast<int>(left) - border);
    ::SendMessage(view, SCI_SETXOFFSET, std::max(0, scroll), 0);
}

void highlightCurrentError() {
    LRESULT bufferid = ::SendMessage(nppData._nppHandle, NPPM_GETCURRENTBUFFERID, 0, 0);
    size_t c = currentError[bufferid];
    dbgln(Report::str_format("highlightCurrentError() %zu", c).c_str());

    if (xmlErrors.size() == 0) return;

    std::vector<ErrorEntryDesc> errors = xmlErrors[bufferid];
    if (errors.size() == 0) return;
    ErrorEntryDesc err = errors[c];

    if (err.positioned) {
        centerOnPosition(err.view, err.line, err.maxannotwidth, err.width);

        if (err.filepos > 0) {
            ::SendMessage(err.view, SCI_GOTOPOS, err.filepos - 1, 0);
        }
    }

    if (xmltoolsoptions.errorDisplayMode.compare(L"Annotation") == 0) {
        size_t stylesLength;
        char* styles = NULL;

        std::map<size_t, size_t> annotationsLength;
        std::map<size_t, char*> annotations;

        // get all annotations length
        for (std::vector<ErrorEntryDesc>::iterator it = errors.begin(); it != errors.end(); ++it) {
            stylesLength = (size_t) ::SendMessage(it->view, SCI_ANNOTATIONGETSTYLES, it->line - 1, 0);
            if (stylesLength > annotationsLength[it->line]) {
                annotationsLength[it->line] = stylesLength;
            }
        }

        // allocate styles buffer
        for (std::map<size_t, size_t>::iterator it = annotationsLength.begin(); it != annotationsLength.end(); ++it) {
            annotations[it->first] = new char[it->second];
            memset(annotations[it->first], '\0', it->second*sizeof(char));
        }

        // restore default annotation styles
        for (std::vector<ErrorEntryDesc>::iterator it = errors.begin(); it != errors.end(); ++it) {
            ::SendMessage(it->view, SCI_ANNOTATIONGETSTYLES, it->line - 1, reinterpret_cast<LPARAM>(annotations[it->line]));
            memset(annotations[it->line] + it->start, (char) it->style, it->length*sizeof(char));
            ::SendMessage(it->view, SCI_ANNOTATIONSETSTYLES, it->line - 1, reinterpret_cast<LPARAM>(annotations[it->line]));
        }

        // set hightlight style
        if (annotations[err.line] != NULL) {
            memset(annotations[err.line] + err.start, (char) xmltoolsoptions.annotationHighlightStyle, err.length*sizeof(char));
            ::SendMessage(err.view, SCI_ANNOTATIONSETSTYLES, err.line - 1, reinterpret_cast<LPARAM>(annotations[err.line]));
        }

        // unalloc styles buffers
        for (std::map<size_t, char*>::iterator it = annotations.begin(); it != annotations.end(); ++it) {
            if (it->second != NULL) {
                delete[] (it->second);
            }
        }
    }
}

void highlightFirstError() {
    LRESULT bufferid = ::SendMessage(nppData._nppHandle, NPPM_GETCURRENTBUFFERID, 0, 0);
    dbgln("highlightFirstError()");

    if (xmlErrors[bufferid].size() == 0) return;

    currentError[bufferid] = 0;
    highlightCurrentError();
}

void highlightPreviousError() {
    LRESULT bufferid = ::SendMessage(nppData._nppHandle, NPPM_GETCURRENTBUFFERID, 0, 0);
    dbgln("highlightPreviousError()");

    if (xmlErrors[bufferid].size() == 0) return;

    if (currentError[bufferid] > 0) --currentError[bufferid];
    highlightCurrentError();
}

void highlightNextError() {
    LRESULT bufferid = ::SendMessage(nppData._nppHandle, NPPM_GETCURRENTBUFFERID, 0, 0);
    dbgln("highlightNextError()");

    if (xmlErrors[bufferid].size() == 0) return;

    if (currentError[bufferid] < xmlErrors[bufferid].size() - 1) ++currentError[bufferid];
    highlightCurrentError();
}

void highlightLastError() {
    LRESULT bufferid = ::SendMessage(nppData._nppHandle, NPPM_GETCURRENTBUFFERID, 0, 0);
    dbgln("highlightLastError()");

    if (xmlErrors[bufferid].size() == 0) return;

    currentError[bufferid] = xmlErrors[bufferid].size() - 1;
    highlightCurrentError();
}

void highlightError(size_t num) {
    LRESULT bufferid = ::SendMessage(nppData._nppHandle, NPPM_GETCURRENTBUFFERID, 0, 0);
    dbgln(Report::str_format("highlightError() %zu", num).c_str());

    if (num >= 0 && num < xmlErrors[bufferid].size()) {
        currentError[bufferid] = num;
        highlightCurrentError();
    }
}

void clearBufferAnnnotation() {
    LRESULT bufferid = ::SendMessage(nppData._nppHandle, NPPM_GETCURRENTBUFFERID, 0, 0);
    dbgln("clearBufferAnnnotation()");

    currentError.erase(bufferid);
    xmlErrors[bufferid].clear();
    xmlErrors.erase(bufferid);
    hasAnnotations.erase(bufferid);
}

void deleteAnnotations() {
    hasAnnotations.clear();
}

ErrorEntryDesc displayXMLError(std::wstring wmsg, HWND view, size_t line, size_t linepos, size_t filepos, int forcedMode) {
    // clear final \r\n
    std::string::size_type p = wmsg.find_last_not_of(L"\r\n");
    if (p != std::string::npos && p < wmsg.length()) {
        wmsg.erase(p + 1, std::string::npos);
    }

    if (view == NULL) {
        int currentEdit;
        ::SendMessage(nppData._nppHandle, NPPM_GETCURRENTSCINTILLA, 0, (LPARAM)&currentEdit);
        view = getCurrentHScintilla(currentEdit);
    }

    LRESULT bufferid = ::SendMessage(nppData._nppHandle, NPPM_GETCURRENTBUFFERID, 0, 0);
    UniMode encoding = UniMode(::SendMessage(nppData._nppHandle, NPPM_GETBUFFERENCODING, bufferid, 0));
    ErrorEntryDesc res;
    
    res.view = view; 
    res.style = xmltoolsoptions.annotationStyle;

    if (forcedMode == ERRORS_DISPLAY_MODE_ANNOTATION || (forcedMode == ERRORS_DISPLAY_MODE_DEFAULT && xmltoolsoptions.errorDisplayMode.compare(L"Annotation") == 0)) {
        if (line == 0) {
            line = (size_t) ::SendMessage(nppData._nppHandle, NPPM_GETCURRENTLINE, 0, 0) + 1;
        }

        size_t maxannotwidth = 0;
        char* buffer = NULL;
        if (linepos != 0) {
            if (SendMessage(view, SCI_GETWRAPMODE, 0, 0) == 0) {
                size_t linelen = (size_t) ::SendMessage(view, SCI_LINELENGTH, line - 1, 0);
                buffer = new char[linelen + sizeof(char)];
                memset(buffer, '\0', linelen + sizeof(char));
                ::SendMessage(view, SCI_GETLINE, line - 1, reinterpret_cast<LPARAM>(buffer));

                // add spaces before each line to align the annotation on linepos
                // @todo: scroll horizontally if necessary to make annotation visible in current view
                if (linepos <= linelen) {
                    size_t i;
                    std::wstring tabs, spaces;

                    // calculate tabs width
                    size_t tabwidth = (size_t) ::SendMessage(view, SCI_GETTABWIDTH, 0, 0);
                    if (tabwidth <= 0) tabwidth = 4;
                    for (i = 0; i < tabwidth; ++i) tabs += ' ';

                    // replace all char except tabs with space
                    for (i = 0; i < linepos - 1; ++i) {
                        if ((static_cast<unsigned char>(buffer[i]) & 0xC0) == 0x80 && encoding != UniMode::uni8Bit) continue;	// Qt port: linepos is in bytes here
                        if (buffer[i] == '\t') spaces += tabs;
                        else spaces += ' ';
                    }
                    buffer[linepos - 1] = '\0'; // force buffer end (required for horizontal scrolling)

                    tabs.clear();

                    wmsg.insert(0, spaces);
                    std::string::size_type oldpos = spaces.length(), pos = wmsg.find(L"\r\n");
                    size_t tmpannotwidth;
                    while (pos != std::string::npos) {
                        tmpannotwidth = (size_t) ::SendMessage(view, SCI_TEXTWIDTH, 32, reinterpret_cast<LPARAM>(Report::castChar(wmsg.substr(oldpos, pos - oldpos), encoding).c_str()));
                        if (tmpannotwidth > maxannotwidth) maxannotwidth = tmpannotwidth;

                        pos += 2;
                        wmsg.insert(pos, spaces);
                        oldpos = pos + spaces.length();
                        pos = wmsg.find(L"\r\n", pos);
                    }

                    // calculate last line
                    tmpannotwidth = (size_t) ::SendMessage(view, SCI_TEXTWIDTH, 32, reinterpret_cast<LPARAM>(Report::castChar(wmsg.substr(oldpos, wmsg.length() - oldpos), encoding).c_str()));
                    if (tmpannotwidth > maxannotwidth) maxannotwidth = tmpannotwidth;

                    spaces.clear();
                }
            }
        }

        // Qt port: an editor draws nothing of an annotation with a style that it does not have yet, as those above 39 in a
        // text without a language. Asking for a style adds it.
        for (int style : { xmltoolsoptions.annotationStyle, xmltoolsoptions.annotationHighlightStyle }) {
            ::SendMessage(view, SCI_STYLEGETFORE, style, 0);
        }

        // let's see if another annotation is already present on line
        res.start = 0;              // must be computed
        std::string msg = "";       // must be built

        int annotationLength = (int) ::SendMessage(view, SCI_ANNOTATIONGETTEXT, line - 1, 0);
        if (annotationLength > 0) {
            char* annotationText = new char[annotationLength+1];
            memset(annotationText, '\0', annotationLength+1);
            ::SendMessage(view, SCI_ANNOTATIONGETTEXT, line - 1, reinterpret_cast<LPARAM>(annotationText));

            if (annotationText != NULL) {
                msg.append(annotationText);
                msg.append("\r\n");

                // we have appended a "\r\n" at the end of existing annotation
                // we must apply that modification to the err.length of ErrorEntryDesc
                std::vector<ErrorEntryDesc> errors = xmlErrors[bufferid];
                for (std::vector<ErrorEntryDesc>::iterator it = errors.begin(); it != errors.end(); ++it) {
                    if (it->line == line && it->start + it->length == annotationLength) {
                        it->length += strlen("\r\n");
                        break;
                    }
                }
                xmlErrors[bufferid] = errors;
                res.start = msg.length();
                delete[] annotationText;
            }
        }

        std::string newmsg = Report::castChar(wmsg, encoding);
        res.length = newmsg.length();
        msg.append(newmsg);
        newmsg.clear();

        char* styles = new char[res.start + res.length];
        memset(styles, xmltoolsoptions.annotationStyle, res.start + res.length);
        int stylesLength = (int) ::SendMessage(view, SCI_ANNOTATIONGETSTYLES, line - 1, reinterpret_cast<LPARAM>(styles));

        ::SendMessage(view, SCI_ANNOTATIONSETTEXT, line - 1, reinterpret_cast<LPARAM>(msg.c_str()));

        memset(styles + res.start, xmltoolsoptions.annotationStyle, res.length);

        ::SendMessage(view, SCI_ANNOTATIONSETSTYLES, line - 1, reinterpret_cast<LPARAM>(styles));
        ::SendMessage(view, SCI_ANNOTATIONSETVISIBLE, 1, 0);

        delete[] styles;

        hasAnnotations[bufferid] = true;

        res.positioned = TRUE;
        res.line = line;
        res.linepos = linepos;
        res.filepos = filepos;
        res.numlines = (size_t)std::count(wmsg.begin(), wmsg.end(), '\n');
        res.maxannotwidth = maxannotwidth;

        if (buffer != NULL) {
            res.width = (size_t) ::SendMessage(view, SCI_TEXTWIDTH, 32, reinterpret_cast<LPARAM>(buffer));
            delete[] buffer;
        }

        msg.clear();
    }
    else {
        if (linepos != 0) {
            Report::_printf_err(Report::str_format(L"Line %zu, pos %zu:\r\n%s", line, linepos, wmsg.c_str()));

            res.positioned = TRUE;
            res.line = line;
            res.linepos = linepos;
            res.filepos = filepos;
            res.numlines = (size_t)std::count(wmsg.begin(), wmsg.end(), '\n');
            res.maxannotwidth = 0;
            res.width = 0;
        }
        else {
            Report::_printf_err(wmsg);

            res.positioned = FALSE;
            res.numlines = (size_t)std::count(wmsg.begin(), wmsg.end(), '\n');
        }
    }

    return res;
}

void displayXMLErrors(std::vector<ErrorEntryType> errors, HWND view, const wchar_t* szDesc, int forcedMode) {
    if (forcedMode == ERRORS_DISPLAY_MODE_DIALOG || (forcedMode == ERRORS_DISPLAY_MODE_DEFAULT && xmltoolsoptions.errorDisplayMode.compare(L"Dialog") == 0)) {
        Report::clearLog();
        Report::registerMessage(szDesc);
        Report::registerMessage(L"");

        for (std::vector<ErrorEntryType>::iterator it = errors.begin(); it != errors.end(); ++it) {
            if (xmltoolsoptions.maxErrorsNum >= 0 && (it - errors.begin()) >= xmltoolsoptions.maxErrorsNum) {
                size_t nerrors = errors.end() - it;
                if (nerrors > 1) Report::registerMessage(Report::str_format(L"%zu errors follow but are not displayed", nerrors).c_str());
                else Report::registerMessage(Report::str_format(L"1 error follows but is not displayed").c_str());
                break;
            }

            if (!(*it).positioned) {
                registerError({ view, (*it).positioned, (*it).line, (*it).linepos, (*it).filepos, 1, 0, 0 });
                Report::registerError((*it).reason.c_str());
            }
            else {
                std::wstring text = (*it).reason;
                registerError({ view, (*it).positioned, (*it).line, (*it).linepos, (*it).filepos, 1, 0, 0 });
                Report::registerError(Report::str_format(L"Line %zu, pos %zu: %s", (*it).line, (*it).linepos, text.c_str()).c_str());
            }
        }

        showMessageDlg(Report::getLog());
    }
    else {
        for (std::vector<ErrorEntryType>::iterator it = errors.begin(); it != errors.end(); ++it) {
            if (xmltoolsoptions.maxErrorsNum >= 0 && (it - errors.begin()) >= xmltoolsoptions.maxErrorsNum) break;

            if (!(*it).positioned) {
                std::wstring text = (*it).reason;
                ErrorEntryDesc err = { view, FALSE, 0, 0, 0, (size_t) std::count(text.begin(), text.end(), '\n'), 0, 0 };
                registerError(err);
                Report::_printf_err(text);
            }
            else {
                registerError(displayXMLError((*it).reason, view, (*it).line, (*it).linepos, (*it).filepos, forcedMode));
            }
        }
    }

    if (forcedMode != ERRORS_DISPLAY_MODE_ALERT && xmltoolsoptions.errorDisplayMode.compare(L"Alert") != 0) {
        highlightFirstError();
    }
}

bool hasCurrentDocAnnotations() {
    if (xmltoolsoptions.errorDisplayMode.compare(L"Annotation") != 0) return false;
    try {
        return hasAnnotations[::SendMessage(nppData._nppHandle, NPPM_GETCURRENTBUFFERID, 0, 0)];
    }
    catch (const std::out_of_range&) {}

    return false;
}

void clearAnnotations(HWND view, bool force = false) {
    if (force || hasCurrentDocAnnotations()) {
        if (view == NULL) {
            int currentEdit;
            ::SendMessage(nppData._nppHandle, NPPM_GETCURRENTSCINTILLA, 0, (LPARAM)&currentEdit);
            view = getCurrentHScintilla(currentEdit);
        }
        ::SendMessage(view, SCI_ANNOTATIONCLEARALL, 0, 0);
        LRESULT bufferid = ::SendMessage(nppData._nppHandle, NPPM_GETCURRENTBUFFERID, 0, 0);
        hasAnnotations[bufferid] = false;
    }
}

void clearErrors(HWND view, bool force) {
    LRESULT bufferid = ::SendMessage(nppData._nppHandle, NPPM_GETCURRENTBUFFERID, 0, 0);
    currentError[bufferid] = 0;
    xmlErrors.clear();
    clearAnnotations(view, force);
}

void registerError(ErrorEntryDesc err) {
    LRESULT bufferid = ::SendMessage(nppData._nppHandle, NPPM_GETCURRENTBUFFERID, 0, 0);
    if (xmltoolsoptions.maxErrorsNum >= 0 && xmlErrors.size() > (size_t) xmltoolsoptions.maxErrorsNum) return;
    xmlErrors[bufferid].push_back(err);
}