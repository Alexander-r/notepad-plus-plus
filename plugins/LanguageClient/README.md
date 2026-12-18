# Language Client

A client for the [Language Server Protocol](https://microsoft.github.io/language-server-protocol/), written for the Qt
port of Notepad++ after the one of [Qt Creator](https://doc.qt.io/qtcreator/creator-language-servers.html). It is set up
for clangd (C, C++, Objective-C) and gopls (Go), and takes any other server that talks over standard input and output.
A server starts by itself when its program is installed and a project or file for it is opened. GPL 3 or later, as
Notepad++.

## Using it

Everything is in **Plugins > Language Client**, and what a server can do with a document also in the editor's context
menu. The keys can be changed in the Shortcut Mapper. Which server a document has, and what it is doing, is in the status
bar, where a click opens its log.

| Feature | Where |
|---|---|
| Code completion | While typing, or Ctrl+Space. Enter or Tab puts the name in, with the `#include` or import that it needs, and Tab goes on through its arguments |
| Function hints | While typing arguments, or Ctrl+Shift+Space. Up and Down go through overloads |
| Tooltips | Under the mouse: what the symbol is, and the problems there. Show Symbol and Problems has them at the caret |
| Problems | Underlined in the text, and listed in the Results Panel. gopls tells those of the whole project, clangd those of open files |
| Highlighting | The symbol under the caret, and semantic highlighting in the colours of the light or dark theme |
| Hints within the text | The names of parameters before arguments, and the types of variables. They are not in the file, and can be turned off in the settings |
| Definition, declaration, type definition, implementation | Alt+F12 and the menu. Alt+Left and Alt+Right go back and forward. Ctrl+click too, if chosen in the settings |
| Locator | Ctrl+Alt+K. A file name, also as `main.cpp:12`, or `.` symbol of the document, `:` symbol of the project, `c ` type, `m ` function, `l ` line |
| Symbols list | Ctrl+Shift+O for the document, Ctrl+Alt+O for the project |
| Outline | Outline Panel, which follows the caret |
| References | Shift+F12, in the Results Panel |
| Callers and callees, base and derived classes | Call Hierarchy and Type Hierarchy, in the Results Panel |
| Rename | Ctrl+Shift+N |
| Code actions | Alt+Enter: fixes for the problem at the caret, refactorings, organizing imports |
| Formatting | Ctrl+Shift+I, Format Selection, or at each save if chosen in the settings |

**Open Folder as Project** shows the folder in the Project Panel, starts the servers for the files in it with the folder
as their root, and makes its files known to the locator. Several projects can be open, and they are there again at the next
start. In a Git repository the locator leaves out what Git ignores.

A file in no project has the nearest folder above it with one of the server's root markers as its root, such as
`go.mod`. A file of a library that a server led to stays with that server.

clangd needs to know how a project is compiled, from a `compile_commands.json` in the project's folder or its `build`
folder. CMake writes it with `-DCMAKE_EXPORT_COMPILE_COMMANDS=ON`.

## Settings

Plugins > Language Client > Settings. A server has an executable and arguments, the files it is for, when it starts, its
initialization options, and its workspace configuration, which it asks for by section. The files are told by patterns
such as `*.{c,h}`, or by the protocol's language IDs, which follow the Language menu.

gopls is told to give hints and to check with all of staticcheck, unless its own settings here say something about `hints` or
`staticcheck`. The latter takes it more memory, and can be turned off.

They are kept in `plugins/Config/LanguageClient.json` in the settings folder. Only there can the colours of semantic
highlighting be changed, by token type: `"darkColors": { "parameter": "#e0b080" }`, and `lightColors`.

## Limits

- Other servers than clangd and gopls are untested.
- A document has one server, the first in the list that is for it.
- A server gets a document when it is first shown, as Notepad++ loads the others only then. Formatting at a save is for
  documents in view, so Save All does not format the others.
- Renaming changes open documents in the editor, where it can be undone, and other files on disk, after asking.
- Changes that other programs make to files are noticed when Notepad++ becomes the active window.
- Documents over 8 MB have no server.
- Folding and code lenses of servers are not used.

## How it works

- `LanguageServer` is the process and the conversation with it, `Protocol`, `DocumentText` and `Snippet` the protocol's
  data. Positions are counted in what the server chooses, UTF-8, UTF-16 or UTF-32.
- `Client` has the documents and their servers. Before each request it compares the editor's text with what the server
  has and sends the difference, rather than follow the editor's notifications: these come twice for a document in both
  views, and not at all for a reload. `Decorations`, `Features`, `Tooltips` and `Events` are the other parts of it.
- Marks in the text are five of the indicators that Notepad++ gives to plugins. Semantic highlighting is one of them, with
  the colour as its value.
- The hints within the text are drawn by Scintilla, to which the port adds `SCI_SETINLINEHINTS` for them.
- The popups are windows of their own that never take the focus. Their keys, the tooltips and the context menu come through
  event filters on Notepad++'s widgets, as in DSpellCheck.

## Tests

`test/unitTest.cpp` runs as `languageClientUnit`. `plugins/tests/languageClientTest.cpp` runs the plugin in Notepad++ as
`languageClientFake`, with the server `fakeLanguageServer.cpp` that checks what the plugin sends, and as
`languageClientClangd` and `languageClientGopls` with the real ones, where they are installed.
