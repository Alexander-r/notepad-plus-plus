#include "StringXml.h"
#include <vector>
#include <cstring>

namespace StringXml {
    static inline std::string& ltrim(std::string& str, const std::string& chars = "\t\n\v\f\r ") {
        str.erase(0, str.find_first_not_of(chars));
        return str;
    }

    static inline std::string& rtrim(std::string& str, const std::string& chars = "\t\n\v\f\r ") {
        str.erase(str.find_last_not_of(chars) + 1);
        return str;
    }

    static inline std::string& trim(std::string& str, const std::string& chars = "\t\n\v\f\r ") {
        return ltrim(rtrim(str, chars), chars);
    }

    // Qt port: the last character of the next delimiter, or of the text when there is none, where the original started again
    // at the beginning of the text
    static std::string::size_type findEnd(const std::string& str, const char* delimiter, std::string::size_type pos) {
        const std::string::size_type found = str.find(delimiter, pos);
        return (found == std::string::npos) ? str.length() - 1 : found + ::strlen(delimiter) - 1;
    }

    // Qt port: no exception behind the end
    static char charAt(const std::string& str, std::string::size_type pos) {
        return (pos < str.length()) ? str[pos] : '\0';
    }

    XmlFormater::XmlFormater(std::string *str) {
        this->init(str, this->getDefaultParams());
    }

    XmlFormater::XmlFormater(std::string *str, XmlFormaterParamsType params) {
        this->init(str, params);
    }

    XmlFormater::~XmlFormater() {
        this->str = NULL;
    }

    void XmlFormater::init(std::string *str) {
        this->init(str, this->getDefaultParams());
    }

    void XmlFormater::init(std::string *str, XmlFormaterParamsType params) {
        this->str = str;
        this->params = params;
        this->reset();
    }

    void XmlFormater::reset() {
        this->indentLevel = 0;
        this->levelCounter = 0;
    }

    void XmlFormater::linearize() {
        std::string::size_type curpos = 0, nexwchar_t;
        bool enableInsert = false;

        while ((curpos = this->str->find_first_of(this->params.eolChars, curpos)) != std::string::npos) {
            nexwchar_t = this->str->find_first_not_of(this->params.eolChars, curpos);
            this->str->erase(curpos, nexwchar_t - curpos);

            // Let erase leading space chars on line
            if (curpos != std::string::npos && curpos < this->str->length()) {
                nexwchar_t = this->str->find_first_not_of(" \t", curpos);
                if (nexwchar_t != std::string::npos && nexwchar_t >= curpos) {
                    // And if the 1st char of next line is not '<' and last char of preceding
                    // line is not '>', then we consider we are in text content, then let put
                    // a space char
                    enableInsert = false;
                    if (curpos > 0 && charAt(*this->str, nexwchar_t) != '<' && charAt(*this->str, curpos - 1) != '>') {
                        enableInsert = true;
                        if (nexwchar_t > curpos) --nexwchar_t;
                    }

                    if (nexwchar_t > curpos) this->str->erase(curpos, nexwchar_t - curpos);
                    else if (enableInsert) this->str->insert(nexwchar_t, " ");
                }
            }
        }
    }

    void trimxml(std::string* str, std::string eolchar, bool breaklines, bool breaktags, bool indentOnly = false, const std::string& chars = "\t\n\v\f\r ") {
        bool in_tag = false, in_header = false;
        std::string tagname = "";
        char cc = '\0';
        std::string::size_type curpos = 0, lastpos = 0, lastlen = 0, lasteolpos = 0, tmppos;
        size_t eolcharlen = eolchar.length();
        size_t eolcharpos = eolchar.find('\n');

        size_t strlen = str->length();

        while (curpos < strlen && (curpos = str->find_first_of("<>\"'\n", curpos)) != std::string::npos) {
            switch (cc = charAt(*str, curpos)) {
                case '<': {
                    if (curpos < strlen - 4 && !str->compare(curpos, 4, "<!--")) {            // is comment start ?
                      // skip the comment
                        curpos = findEnd(*str, "-->", curpos + 1);

                        // add line break if next non space char is "<"
                        if (breaklines) {
                            tmppos = str->find_first_not_of(chars, curpos + 1);
                            if (!indentOnly && tmppos != std::string::npos && charAt(*str, tmppos) == '<' /*&& charAt(*str, tmppos + 1) != '!'*/ && charAt(*str, tmppos + 2) != '[') {
                                str->insert(curpos + 1, eolchar);
                            }
                        }
                    }
                    else if (curpos < strlen - 9 && !str->compare(curpos, 9, "<![CDATA[")) {       // is CDATA start ?
                      // skip the CDATA
                        curpos = findEnd(*str, "]]>", curpos + 1);
                    }
                    else if (curpos < strlen - 2 && !str->compare(curpos, 2, "</")) {              // end tag (ex: "</sample>")
                        curpos = findEnd(*str, ">", curpos + 1);

                        // trim space chars between tagname and > char
                        tmppos = str->find_last_not_of(chars, curpos - 1);
                        if (tmppos < curpos - 1) {
                            str->erase(tmppos + 1, curpos - tmppos - 1);
                            curpos = tmppos + 1;
                        }

                        // add line break if next non space char is "<" (but not if <![)
                        if (breaklines) {
                            tmppos = str->find_first_not_of(chars, curpos + 1);
                            if (!indentOnly && tmppos != std::string::npos && charAt(*str, tmppos) == '<' /*&& charAt(*str, tmppos + 1) != '!'*/ && charAt(*str, tmppos + 2) != '[') {
                                str->insert(curpos + 1, eolchar);
                            }
                        }
                    }
                    else {
                        in_tag = true;
                        if (curpos < strlen - 2 && !str->compare(curpos, 2, "<?")) {
                            in_header = true;
                            ++curpos;
                        }

                        // skip the tag name
                        char endtag = (in_header ? '?' : '/');
                        tmppos = curpos;
                        curpos = str->find_first_of("\t\n\v\f\r ?/>", curpos + 1);
                        if (curpos != std::string::npos) {
                            tagname.clear();
                            tagname = str->substr(tmppos + 1, curpos - tmppos - 1);

                            tmppos = str->find_first_not_of("\t\n\v\f\r ", curpos);
                            if (tmppos != std::string::npos) {
                                // trim space before attribute or ">" char
                                str->erase(curpos, tmppos - curpos);
                                if (charAt(*str, curpos) != '>' && charAt(*str, curpos) != endtag) {
                                    str->insert(curpos, " ");
                                    ++curpos;
                                }
                            }
                            --curpos;
                        }
                        else {
                            curpos = str->length() - 1; // Qt port: an unfinished tag, where the original starts again
                        }
                    }
                    break;
                }
                case '>': {
                    if (in_tag) {
                        in_tag = false;
                        in_header = false;

                        // add line break if next non space char is another opening tag (but not in case of <![)
                        // exceptions:  <sample></sample>  is untouched
                        //              <foo><bar/></foo>  becomes   <foo>
                        //                                             <bar/>
                        //                                           </foo>
                        if (breaklines) {
                            bool is_closing = (curpos > 0 && charAt(*str, curpos - 1) == '/');
                            tmppos = str->find_first_not_of(chars, curpos + 1);
                            if (!indentOnly && tmppos != std::string::npos && charAt(*str, tmppos) == '<' && (charAt(*str, tmppos + 1) != '/' || is_closing) && /*charAt(*str, tmppos + 1) != '!' &&*/ charAt(*str, tmppos + 2) != '[') {
                                str->insert(curpos + 1, eolchar);
                            }
                        }
                    }
                    break;
                }
                case '\"':
                case '\'': {
                    if (in_tag) {
                        // trim spaces arround "=" char
                        tmppos = str->find_last_not_of("\t\n\v\f\r ", curpos - 1);
                        if (tmppos != std::string::npos && tmppos < curpos && charAt(*str, tmppos) == '=') {
                            // remove spaces after "="
                            str->erase(tmppos + 1, curpos - tmppos - 1);
                            curpos = tmppos + 1;
                            // remove spaces before "="
                            tmppos = str->find_last_not_of("\t\n\v\f\r ", tmppos - 1);
                            if (tmppos != std::string::npos) {
                                str->erase(tmppos + 1, curpos - tmppos - 2);
                                curpos = tmppos + 2;
                            }
                        }
                        // skip attribute text
                        tmppos = str->find(cc, curpos + 1);
                        if (tmppos != std::string::npos && tmppos < strlen) {
                            curpos = tmppos;

                            // trim spaces after attribute
                            tmppos = str->find_first_not_of("\t\n\v\f\r ", curpos + 1);
                            if (tmppos != std::string::npos) {
                                char endtag = '/';
                                if (in_header) endtag = '?';

                                // add line break if not the last attribute
                                if (!indentOnly && breaktags && !in_header && charAt(*str, tmppos) != '>' && charAt(*str, tmppos) != endtag) {
                                    str->insert(curpos + 1, eolchar);
                                }
                                else if (!breaktags) {
                                    str->erase(curpos + 1, tmppos - curpos - 1);
                                    if (charAt(*str, curpos + 1) != '>' && charAt(*str, curpos + 1) != endtag) {
                                        str->insert(curpos + 1, " ");
                                        ++curpos;
                                    }
                                }
                            }
                        }
                        else {
                            curpos = strlen - 1;
                        }
                    }
                    break;
                }
                case '\n': {
                    // trim line

                    curpos -= eolcharpos;

                    if (in_tag && !breaktags) {
                        // we must remove line breaks
                        tmppos = str->find_first_not_of("\t\n\v\f\r ", curpos + 1);
                        if (tmppos != std::string::npos) {
                            str->erase(curpos, tmppos - curpos);
                        }
                        if (charAt(*str, curpos - 1) == '"' || charAt(*str, curpos - 1) == '\'') {
                            str->insert(curpos, " ");
                            ++curpos;
                        }
                    }
                    else {  // = if (!in_tag || breaktags)
                        std::string tmp = str->substr(lasteolpos, curpos - lasteolpos);
                        tmp = trim(tmp);
                        str->replace(lasteolpos, curpos - lasteolpos, tmp);
                        curpos = lasteolpos + tmp.length();
                        lasteolpos = curpos;

                        if (!indentOnly) {
                            while (lasteolpos >= eolcharlen && !str->compare(lasteolpos - eolcharlen, eolcharlen, eolchar)) {
                                lasteolpos -= eolcharlen;
                            }
                        }

                        lasteolpos += eolcharlen;
                    }

                    curpos += (eolcharlen - 1);

                    break;
                }
            }

            ++curpos;

            // inifinite loop protection
            strlen = str->length();
            if (curpos == lastpos && lastlen == strlen) {
                //dbgln("TRIM: INIFINITE LOOP DETECTED");
                break;
            }
            lastpos = curpos;
            lastlen = strlen;
        }

        if (lasteolpos < str->length()) {
            std::string tmp = str->substr(lasteolpos, str->length() - lasteolpos);
            str->replace(lasteolpos, str->length() - lasteolpos, trim(tmp));
        }
    }

    void XmlFormater::prettyPrint(bool autoindenttext, bool addlinebreaks, bool indentattributes, bool indentonly) {
        // some state variables
        std::string tagname = "";
        bool in_tag = false;

        // some counters
        std::string::size_type curpos = 0, lastpos = 0, lastlen = 0, tmppos, xmllevel = 0, tagnamelen = 0;
        // some char value (pc = previous char, cc = current char, nc = next char, nnc = next next char)
        char cc = '\0';

        size_t eolcharlen = this->params.eolChars.length();
        size_t eolcharpos = this->params.eolChars.find('\n');

        // first pass: trim lines
        trimxml(this->str, this->params.eolChars, true, indentattributes, indentonly);

        // second pass: indentation
        size_t strlen = this->str->size();
        while (curpos < strlen && (curpos = this->str->find_first_of("<>\"'\n", curpos)) != std::string::npos) {
            switch (cc = charAt(*this->str, curpos)) {
                case '<': {
                    if (curpos < strlen - 2 && !this->str->compare(curpos, 2, "<?")) {                   // is "<?xml ...?>" definition ?
                        // skip the comment
                        curpos = findEnd(*this->str, "?>", curpos + 1);
                    }
                    else if (curpos < strlen - 4 && !this->str->compare(curpos, 4, "<!--")) {            // is comment start ?
                        // skip the comment
                        curpos = findEnd(*this->str, "-->", curpos + 1);
                    }
                    else if (curpos < strlen - 9 && !this->str->compare(curpos, 9, "<![CDATA[")) {       // is CDATA start ?
                        // skip the CDATA
                        curpos = findEnd(*this->str, "]]>", curpos + 1);
                    }
                    else if (curpos < strlen - 2 && !this->str->compare(curpos, 2, "</")) {              // end tag (ex: "</sample>")
                        curpos = findEnd(*this->str, ">", curpos + 1);
                        if (xmllevel > 0) --xmllevel;
                    }
                    else {                                                                              // beg tag
                        in_tag = true;
                        ++xmllevel;

                        // skip the tag name
                        tmppos = this->str->find_first_of("\t\n\v\f\r />", curpos + 1);
                        if (tmppos != std::string::npos) {
                            // calculate tag name length
                            tagnamelen = tmppos - curpos - 1;
                            tagname.clear();
                            tagname = this->str->substr(curpos + 1, tagnamelen);

                            curpos = tmppos - 1;
                        }
                    }
                    break;
                }
                case '>': {
                    if (in_tag) {
                        in_tag = false;
                        if (this->params.autoCloseTags && !this->str->compare(curpos + 1, 3 + tagname.length(), "</" + tagname + ">")) {
                            // let's replace <a></a> with <a/>
                            this->str->insert(curpos++, "/");
                            this->str->erase(curpos + 1, 3 + tagname.length());
                        }
                        if (curpos > 0 && !this->str->compare(curpos - 1, 1, "/")) {                             // auto-closing tag (ex: "<sample/>")
                            if (xmllevel > 0) --xmllevel;
                        }
                    }
                    break;
                }
                case '\"':
                case '\'': {
                    if (in_tag) {
                        // skip attribute text
                        tmppos = this->str->find(cc, curpos + 1);
                        if (tmppos != std::string::npos && tmppos < strlen) {
                            curpos = tmppos;
                        }
                        else {
                            curpos = strlen - 1;
                        }
                    }
                    break;
                }
                case '\n': {
                    // fix indentation
                    curpos -= eolcharpos;   // line break may have several chars

                    if (xmllevel > 0) {
                        size_t delta = 0;
                        tmppos = curpos + eolcharlen;
                        if (tmppos < strlen - 1 && charAt(*this->str, tmppos) == '<' && charAt(*this->str, tmppos + 1) == '/') {
                            ++delta;
                        }
                        if (in_tag && indentattributes) {
                            ++delta;
                        }

                        // apply indentation
                        for (size_t i = delta; i < xmllevel; ++i) { // Qt port: with more to take off than there is, too
                            this->str->insert(curpos + eolcharlen, this->params.indentChars);
                            curpos += this->params.indentChars.length();
                        }
                    }

                    // Qt port: to the last character before the text, as the original skipped the "<" there and lost the level
                    curpos += eolcharlen - 1;

                    if (in_tag && indentattributes) {
                        // add indentation for attribute
                        this->str->insert(curpos + 1, tagnamelen + 2, ' ');
                    }

                    break;
                }
            }

            ++curpos;

            // inifinite loop protection
            strlen = this->str->length();
            if (curpos == lastpos && lastlen == strlen) {
                //dbgln("PRETTYPRINT: INIFINITE LOOP DETECTED");
                break;
            }
            lastpos = curpos;
            lastlen = strlen;
        }
    }

    void XmlFormater::prettyPrint() {
        this->prettyPrint(false, true, false);
    }

    void XmlFormater::prettyPrintAttr() {
        this->prettyPrint(false, true, true);
    }

    void XmlFormater::prettyPrintIndent() {
        this->prettyPrint(false, true, false, true);
    }

    XmlFormaterParamsType XmlFormater::getDefaultParams() {
        XmlFormaterParamsType params;
        params.indentChars = "  ";
        params.eolChars = "\n";
        params.autoCloseTags = false;
        return params;
    }
}