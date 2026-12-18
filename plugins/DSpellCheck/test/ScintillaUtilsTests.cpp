// Qt port: what is comments, strings and identifiers in the languages that upstream added after 1.5.0

#include "npp/ScintillaUtils.h"
#include "plugin/Settings.h"

#include <SciLexer.h>
#include <catch.hpp>

TEST_CASE("Styles of languages") {
  using ScintillaUtils::StyleCategory;
  const Settings settings;
  const auto category = [&settings](int lexer, int style) { return ScintillaUtils::get_style_category(lexer, style, settings); };
  CHECK(category(SCLEX_FSHARP, SCE_FSHARP_COMMENTLINE) == StyleCategory::comment);
  CHECK(category(SCLEX_FSHARP, SCE_FSHARP_STRING) == StyleCategory::string);
  CHECK(category(SCLEX_FSHARP, SCE_FSHARP_KEYWORD) == StyleCategory::unknown);
  CHECK(category(SCLEX_NIM, SCE_NIM_COMMENTDOC) == StyleCategory::comment);
  CHECK(category(SCLEX_RAKU, SCE_RAKU_STRING_QQ) == StyleCategory::string);
  CHECK(category(SCLEX_JULIA, SCE_JULIA_IDENTIFIER) == StyleCategory::identifier);
  CHECK(category(SCLEX_GDSCRIPT, SCE_GD_COMMENTBLOCK) == StyleCategory::comment);
  CHECK(category(SCLEX_ASCIIDOC, SCE_ASCIIDOC_COMMENT) == StyleCategory::comment);
  // One that was there before, and follows in the same switch
  CHECK(category(SCLEX_JSON, SCE_JSON_LINECOMMENT) == StyleCategory::comment);
}
