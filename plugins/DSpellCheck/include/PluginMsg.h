// Messages that other plugins can send to this one, through Notepad++'s NPPM_MSGTOPLUGIN. The module name is
// DSpellCheck.so, and DSpellCheck.dll on Windows. From upstream after 1.5.0.

#pragma once

#define DSPELLCHECK_SETLANG_MSG 1          // See DSpellCheckSetLangMsgInfo
#define DSPELLCHECK_GETLANGUAGELIST_MSG 2  // See DSpellCheckGetLanguageListMsgInfo
#define DSPELLCHECK_ENABLESPELLCHECK_MSG 3 // See DSpellCheckEnableSpellCheckMsgInfo

// Sets the language to lang_name, such as en_GB. If was_success is not null, it is set to whether there is that language.
struct DSpellCheckSetLangMsgInfo {
  const wchar_t *lang_name;
  bool *was_success; // optional out param
};

// language_callback is called once for each language, with payload
struct DSpellCheckGetLanguageListMsgInfo {
  void (*language_callback)(void *payload, const wchar_t *lang_name);
  void *payload;
};

struct DSpellCheckEnableSpellCheckMsgInfo {
  bool enabled;
};
