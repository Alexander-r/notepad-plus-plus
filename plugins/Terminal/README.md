# Terminal

A Linux terminal in a panel of Notepad++, written for the Qt port around
[QTermWidget](https://github.com/lxqt/qtermwidget), the terminal of LXQt's QTerminal, which comes from KDE's Konsole. It
runs any shell and any program for a terminal, such as `vim`, `htop`, `ssh` or `tmux`. GPL 3 or later, as Notepad++.

NppExec's console is for running tools on the document and scripting them. This one is a terminal.

## Using it

**Plugins > Terminal > Terminal**, or Ctrl+Shift+Y, goes to the terminal, and from the terminal hides it. The shell goes
on while the panel is hidden, and starts in the document's folder.

| In the terminal | |
|---|---|
| Ctrl+Shift+T, Ctrl+PageUp and PageDown | A new tab, and from tab to tab |
| Ctrl+Shift+E, Ctrl+Shift+O | Split to the right, or down |
| Ctrl+Shift+N, Ctrl+Shift+W | To the next one of a split, and close this one |
| Ctrl+Shift+C, Ctrl+Shift+V | Copy and paste. The middle button pastes the selection |
| Ctrl+Shift+F | Find in the output |
| Ctrl+Shift++, Ctrl+Shift+- | Larger and smaller text |
| Ctrl+click | Opens a link, or a file in Notepad++, also as compilers name a place: `src/main.cpp:12:5` |

All other keys go to the program in the terminal, so Ctrl+W deletes a word and does not close the document. Only the key
of the Terminal command keeps working, which can be changed in the Shortcut Mapper.

From the editor, **Run Selection or Line in Terminal** enters what is selected, or the caret's line, and **Go to the
Document's Folder** changes the folder, in a new tab if a program is running.

The settings have the shell, the font, the colours, how far to scroll back and the cursor. The colours are those of the
editor's theme unless another scheme is chosen. They are kept in `plugins/Config/Terminal.json` in the settings folder.

## Limits

- Closing a terminal asks first while a program runs in it, but closing Notepad++ does not, as it tells plugins too late
  for that. Programs then end as they do when a terminal is closed.
- The terminals themselves are not brought back at the next start, only the panel, with a new shell.
- A right click always opens the menu, also in programs that use the mouse.

## How it works

- It builds against the system's `qtermwidget6`, 2.1 or later, and is left out of the build with a warning where that is
  not installed.
- `TerminalView` is a terminal with its keys, links and menu, `TerminalPanel` the panel with the tabs and splits. The view
  takes `ShortcutOverride` of every key, as the library only does so for a few.
- The theme's colours are given to the library as a colour scheme file, with a name for each set of colours, as it keeps
  schemes by name.
- The shells are ended at `NPPN_SHUTDOWN`, as the panel belongs to the main window, which is never deleted.

`plugins/tests/terminalTest.cpp` runs as `terminal`, with real shells.
