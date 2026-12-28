# Plugins that come with Notepad++

The plugins in the Windows package of Notepad++ 8.9.9.1, built for the Qt port. They are kept apart from the editor's
code so that they can move to a repository of their own.

| Plugin | Version | Upstream |
|---|---|---|
| `mimeTools/` MIME Tools | 3.2 | [npp-plugins/mimetools](https://github.com/npp-plugins/mimetools) at `7a54297`, by Don Ho, GPL |
| `NppConverter/` Converter | 4.7 | [npp-plugins/converter](https://github.com/npp-plugins/converter) at `d3837f3`, by Don Ho, GPL |
| `NppExport/` NppExport | 0.4.0 | [chcg/NPP_ExportPlugin](https://github.com/chcg/NPP_ExportPlugin) at `ff15bcd` |
| `NppExec/` NppExec | 0.8.12.1 | [d0vgan/nppexec](https://github.com/d0vgan/nppexec) at `7a5d279`, by Vitaliy Dovgan, GPL 3 |
| `DSpellCheck/` DSpellCheck | 1.5.0 | [Predelnik/DSpellCheck](https://github.com/Predelnik/DSpellCheck) at `e214b57` (`v1.5.0`), with the changes up to `a152beb13` that apply here, by Sergey Semushin, GPL |
| `NPPJSONViewer/` JSON Viewer | 2.2.1.0 | [NPP-JSONViewer/JSON-Viewer](https://github.com/NPP-JSONViewer/JSON-Viewer) at `6a32dfc`, by Kapil Ratnani and Rajendra Singh, MIT, with its fork of RapidJSON at `e6b5421` |
| `XMLTools/` XML Tools | 3.1.1.14 beta | [morbac/xmltools](https://github.com/morbac/xmltools) at `771a82c`, by Nicolas Crittin, GPL 3 |
| `nppAutoDetectIndent/` Auto Detect Indention | 2.3 | [Chocobo1/nppAutoDetectIndent](https://github.com/Chocobo1/nppAutoDetectIndent) at `1c8af15`, by Mike Tzou, GPL 3 |
| `ComparePlus/` ComparePlus | 3.1.0 | [pnedev/comparePlus](https://github.com/pnedev/comparePlus) at `65cebf0`, by Pavel Nedev, GPL 3 |
| `LanguageClient/` Language Client | | None: written for the Qt port, GPL 3 |
| `Terminal/` Terminal | | None: written for the Qt port, GPL 3 |
| `Golang/` Golang | | None: written for the Qt port, GPL 3 |
| `ChangeMarks/` Change Marks | | None: written for the Qt port, GPL 3 |

Only their sources are here, without the copies of the Notepad++ headers that they carry and their Visual Studio
projects. NppExport's repository is an unofficial copy of the SourceForge project and has no license file.

Language Client gives C, C++, Go and other languages completion, navigation and refactoring through language servers such
as clangd and gopls. Terminal is a full Linux terminal in a panel, around the system's QTermWidget (`qtermwidget` on
Arch, `libqtermwidget-dev` on Debian), without which it is not built. Golang runs, debugs, tests, profiles and inspects Go
programs with Go's own tools and Delve. Change Marks shows in a margin what has changed since the last Git commit, or since a file was
opened or saved. Their own `README.md` files have their use, settings
and design.

The first three are those of the Windows package. NppExec, DSpellCheck, JSON Viewer, XML Tools, Auto Detect Indention
and ComparePlus are not in it, but are installed by many through Plugins Admin, which the port lacks. The Windows package also has `Config/nppPluginList.dll`, which is the list of Plugins
Admin, removed from the port.

DSpellCheck builds against the system's Hunspell, and with the copy in its `deps/` where there is none, as usual on
Windows, or with `-DNPP_BUNDLED_HUNSPELL=ON`. iconv is the system's, except on Windows, which has none, so that the
plugin is built with win-iconv there. `DSpellCheck/deps/README.md` has their versions.

XML Tools does the same with libxml2 and libxslt (`libxml2` and `libxslt` on Arch, `libxml2-dev` and `libxslt1-dev` on
Debian), whose copies are in its `deps/`, or with `-DNPP_BUNDLED_LIBXML2=ON`. `XMLTools/deps/README.md` has their versions
and how to update them, which their security fixes call for.

## Building

Inside the Notepad++ tree, the main build builds them into `build/bin/plugins/Name/Name.so`, beside the program,
which is where Notepad++ looks for the plugins it comes with. A user's own go in `~/.config/notepad++/plugins`.

On their own they need the Notepad++ source for the headers listed in `CMakeLists.txt`:

```
cmake -S plugins -B build-plugins -DNPP_SOURCE_DIR=/path/to/notepad-plus-plus
cmake --build build-plugins -j
```

A plugin takes nothing from Notepad++ but `SendMessage`, which the program exports, and exports only the six
functions of the plugin interface, as a DLL does.

## Tests

`tests/pluginsTest.cpp` runs the plugins in Notepad++ itself, as a user does: from `bin/plugins`, through the
Plugins menu, with their dialogs and panels. It links Notepad++'s `nppapp` library, so it is only built inside the
Notepad++ tree, by `ctest` as `plugins` and `pluginsConverterSettings`.

`tests/data` has what the original NppExport writes on Windows for the document of `exportToFiles`, made with the
comparison kit through Proton, with one difference: the original's RTF names the default font by a number it never
set, which the port makes 0. The outputs of Converter in the tests are also those of the original.

DSpellCheck's own unit tests, from `DSpellCheck/test`, run as `dspellcheckUnit`. The in-app tests give it the small
English dictionary of `tests/data/hunspell`, and stand in for GitHub with a local server for the downloads, which
`NPP_TEST_DSPELLCHECK_SERVER` points the plugin to. Against the original DSpellCheck 1.5.0 under Proton, with the
same dictionary, its menu, the controls of its dialogs and the words it marks in text and code are the same.

NppExec's unit tests, from `NppExec/UnitTests`, run as `nppexecUnit`. The in-app tests type in its console as a user does,
and wait for NppExec to be ready through `NPPM_MSGTOPLUGIN`, as another plugin would. Against the original NppExec 0.8.12.1
under Proton, its menu with the commands' IDs, the controls of its dialogs and the output of a script of its own commands
are the same.

`tests/textPluginsTest.cpp` runs JSON Viewer, XML Tools and Auto Detect Indention in Notepad++, as `textPlugins`. Upstream's
own unit tests of JSON Viewer and XML Tools run as `jsonViewerUnit` and `xmlToolsUnit`, with GoogleTest, which replaces
Microsoft's framework. Without it they are left out, with a warning. Six of XML Tools' are turned off: four expect of the
StringXml engine what it does not do, two of these different results for the same input, and two do not match the SimpleXml
engine, which is unchanged here. `test/LibXml2WrapperTests.cpp` there is new and tests the libxml2 engine.

The tests of ComparePlus, Language Client and Terminal are in their `README.md` files. The other tests run without any language server.

## How NppExec is ported

Its engine is as it was. What NppExec took from Windows is in `NppExec/src/qtport`:

- **Threads and waits:** NppExec's scripts run on threads that wait on events, threads and processes through handles
  (`WaitForMultipleObjects`). `NppExecSync` gives these the meaning they have on Windows with the standard library.
- **Child processes** (`NppExecProcess`) start with fork and exec, with pipes, or with a pseudo terminal (`forkpty`) for
  the pseudo console option. The default run policy starts the program itself, found through `PATH`; the one of
  `COMSPEC` runs the line with `/bin/sh -c`. Ctrl+C, Ctrl+Break and `WM_CLOSE` of the kill methods are `SIGINT`,
  `SIGQUIT` and `SIGTERM` to the child's process group, and `TerminateProcess` is `SIGKILL`.
- **Windows and dialogs:** the window classes of the original (`CAnyWindow`, `CAnyRichEdit`...) work on Qt widgets, and
  every call is made on the GUI thread, as Windows sends the messages of a window to its thread. The dialogs are Qt forms
  (`NppExecForms.cpp`) with the control IDs in `nppId`, whose procedures of the original get their messages from the
  widgets (`NppExecDialog`), as do Notepad++'s messages to them, such as the docking notifications to the console, which
  come as `NppMessageEvent`. The console's key and mouse events reach NppExec's handler as RichEdit's `EN_MSGFILTER`
  notification, and the subclassed edits get theirs through an event filter, so that the input line, history,
  completion and find work as they did.
- **Files:** paths start at `/`, without drives. `%ABSFILE%` of the console's filters matches a path from `/` as well as
  one with a drive. NppExec's text files, such as the saved scripts, are UTF-16LE with a BOM, as on Windows, so they
  move between the two. `NppExec.ini` is read and written by the `GetPrivateProfileString` of `compat/`.
- **Beside the plugin** are `NppExec/`, the headers whose constants scripts may name (Notepad++'s and Scintilla's of this
  build), and `doc/NppExec`, the HTML manual of the Help menu.

## How NppExec differs from the original

- The console encodings ANSI and OEM are both UTF-8, the system's here.
- File > Exit closes Notepad++ without a close event, so NppExec cannot ask there to stop a running program first, as
  it does for the window's close button; it stops it at `NPPN_SHUTDOWN`.
- `$(WORKSPACE_ITEM_PATH)` and `$(WORKSPACE_ITEM_ROOT)` are empty: the original read them from the windows of Folder as
  Workspace.
- The transparency of the floating console is the window's opacity, which Wayland does not give.

## How JSON Viewer, XML Tools and Auto Detect Indention are ported

**Auto Detect Indention** is nearly unchanged. A document that ends in the middle of its indention no longer has it read past
the end. As in the original, "Disable plugin" is forgotten when Notepad++ closes.

**JSON Viewer** keeps its parser and formatter. Its panel and dialogs are Qt forms with the control IDs in `nppId`.

- What it called ANSI is the system's encoding, which is UTF-8 here.
- Its settings are written when Notepad++ closes and when they change, and not at every action.
- Repaired: with "Replace undefined" the tree crashed or had nodes twice, an empty key (`""`) closed its parent twice,
  sorting an object with a repeated key lost values, the selection of a node ended at the wrong place, and the labels of
  CR LF and CR were exchanged. Enter in the search box searches.

**XML Tools** keeps its formatters (QuickXml, the default, SimpleXml and StringXml) and its menu. `LibXml2Wrapper` does with
libxml2 and libxslt what MSXML does in the original, behind the same interface, and the dialogs are written anew.

- **Nothing is downloaded.** A schema, DTD or stylesheet at an `http` address is taken from the system's XML catalog, and
  otherwise the message says that it is not on this computer. MSXML would fetch it.
- Validation follows the schemas of `xsi:schemaLocation` and `xsi:noNamespaceSchemaLocation`, relative to the document's
  folder, or else the DTD, or else asks for a schema. The wording of the errors is libxml2's, and all errors are shown, up
  to "Max displayed errors", where MSXML shows the first by default.
- "Prevent XXE" keeps external entities out. The document's own DTD is still read when it is validated. A stylesheet cannot
  write files, and reads others with `document()` only if the options allow it.
- XPath is 1.0, as with MSXML, and expressions that give a number, text or a boolean show it. XSLT is 1.0 with EXSLT and
  `msxsl:node-set()`, without MSXML's scripts. The text of a parameter is its value.
- The options have those of MSXML that libxml2 also has. The others and the proxy stay in `XMLTools.ini`, unused.
- **The tool bar icons are off**, where the original adds all 19 of them. Options > Toolbar turns them on.
- Repaired: the parsers of QuickXml and StringXml read past the end of unfinished XML or never ended, in QuickXml also at a
  move of the caret for the path on the status bar. StringXml lost the indentation after the first element of a level. The
  view scrolled away from a shown error. Annotations were not cleared on typing. Styles above 39 could draw nothing.
  SimpleXml formats a selection alone, as the others do.

**ComparePlus** has a `README.md` of its own, with how it is ported and how it differs from the original.

**Shared shortcuts:** JSON Viewer and XML Tools both have Ctrl+Alt+Shift+M and Ctrl+Alt+Shift+C by default. Of commands with
the same keys the first one gets them, as in Windows' accelerator tables, so JSON Viewer's run, and XML Tools' "Validate now"
and "Comment selection" need the menu or other keys from the Shortcut Mapper. ComparePlus' "Find Unique Lines" also has
Ctrl+Alt+Shift+C in the original, and has no keys here.

## On Windows

The plugins are `.dll` files there. All but NppExec and Terminal compile for it, and those two are off by default. Each
plugin has an option to leave it out, such as `-DNPP_PLUGIN_Golang=OFF`. `BUILD.md` of Notepad++ has the list.

- **`SendMessage()` and `PostMessage()`** of a plugin look for the program's own by name, in `NppQt/NppPluginHost.cpp`,
  as a library on Windows is linked to a program of one name. So a plugin does not need the program to be built.
- **The real `<windows.h>`** cannot be in a file with the headers of Notepad++, whose names mean other things there. Put
  such code in a library of its own with `npp_add_windows_code()`, behind a header of plain types, as Golang does in
  `Golang/src/windows`.
- **Paths** come from Notepad++ with backslashes. Change Marks, Golang and Language Client turn them into slashes as they
  come in, and back where they give one to Notepad++.

## How DSpellCheck differs from the original

- **Dictionaries:** downloads come only from GitHub (LibreOffice's dictionaries), as the FTP source and the zip files
  it gave are dropped. The user's dictionaries are in `plugins/Config/Hunspell` of the settings folder, as on
  Windows, and the system path defaults to `/usr/share/hunspell`, where distributions put theirs.
- **After 1.5.0:** upstream's changes since that release are in, such as more languages, the messages for other plugins
  (`DSpellCheck/include/PluginMsg.h`), the warning without dictionaries and the hidden setting
  `always_suggest_capitilized_word` of `DSpellCheck.ini`, whose entry in upstream's menu has the ID after its own. Those
  for the toolbar icon, the Windows speller, ARM64 and the folder of relative dictionary paths do not apply.
- **Spellers:** Hunspell and Aspell, which is loaded from `libaspell.so.15` when installed. The Windows speller is
  not there.
- **Words:** as on a Western Windows, East Asian characters do not count as letters, so they are never checked.
- **The suggestions button** over a misspelled word is a child of the editor, and the suggestions of the context
  menu are added to the editor's menu as Notepad++ builds it, through event filters on its widgets in place of
  Windows' hooks and subclassing.
- **Proxy:** the connection settings only offer a web proxy, which applies to the downloads from GitHub.
- **Printing:** the original turns auto-check off while Notepad++ prints, so that the marks of misspellings are not
  printed, by catching the Print commands in its subclass of the main window. The port's commands go straight from
  the menu to Notepad++, so a plugin cannot see them first, and the marks are printed.

## Porting a plugin

What a plugin needs, and what changes, is in `PowerEditor/Test/plugins/README.md`. Each change in the sources here is
marked `Qt port:`. In short:

- **`compat/`** is first on the include path, and its `windows.h` is included before every C++ file, as the plugin
  headers bring it in on Windows. It has types, constants, string, path and memory helpers that work as their Windows
  namesakes, `GetModuleFileName` for the plugin's own file, and `MessageBox`. It does not emulate windows: anything
  that makes a window, uses the clipboard or opens a file dialog is rewritten with Qt in the plugin's source.
- **`DllMain` is not called,** also on Windows, where the compat header gives it another name. Call it from a function
  that starts with `NPP_COMPAT_ON_LOAD(name)`, or, when the plugin has
  global C++ objects that it sets up, from `setInfo`: a constructor function can run before them, as in Converter.
- **Dialogs are rewritten with Qt,** keeping each control's ID in the `nppId` property, as the dialogs of Notepad++ do.
  Converter's panel is a `QWidget` handed to Notepad++ through `NPPM_DMMREGASDCKDLG`, which puts it in a dock.
- **The clipboard takes MIME types:** `text/html` without the header of Windows' CF_HTML, `text/rtf`, and for the
  bytes of Paste Binary Content `application/x-notepad-plus-plus-binary`.
