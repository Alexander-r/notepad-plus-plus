# ComparePlus

Compares two files, or two selections, side by side. This is [ComparePlus](https://github.com/pnedev/comparePlus) 3.1.0 by
Pavel Nedev at `65cebf0`, GPL 3 or later, ported to the Qt port of Notepad++. `Help.md` is its own manual. The changes to its
code are marked `Qt port:`.

## How it is ported

- **The comparison** (`src/Engine`) is unchanged but for the width of the marker masks and the regular expressions, which get a
  UTF-8 locale. Boost's regex library is the plugin's own copy, as in the original.
- **`QtPort`** has the Windows names that the code still uses, and the conversion between bytes and characters. Bytes that are
  no valid text are kept, so that they come back as they were.
- **The dialogs, the progress window and the navigation bar** are written with Qt, with the control IDs of the original in `nppId`.
- **Git** is the installed `git` program in place of libgit2, and **SVN** diffs read the working copy's database with the
  system's SQLite (`libsqlite3.so.0`, `winsqlite3` on Windows), which is loaded when it is needed. Without them these commands are
  greyed out.
- **Markers:** the original uses markers 0 to 15, which it takes from other plugins and gives back. Here Scintilla has 63
  markers instead of 32, and ComparePlus has 32 to 47, so that its marks do not meet those of Golang and Change Marks. It takes a
  margin after theirs and one indicator, at startup.
- **The translations** are in `localization` beside the plugin, and follow the language of Notepad++.

## How it differs from the original

- **Find Unique Lines has no shortcut.** The original's, Ctrl+Alt+Shift+C, is also that of JSON Viewer and XML Tools, and the
  first plugin with it would take it from them. The Shortcut Mapper can give it one.
- Git Diff since Commit takes anything that names a commit, such as `HEAD~1`, a tag, a branch or a short hash. The file from
  Git goes through the filters of the repository, such as those for line ends.
- Text from the clipboard gets the line ends of the file it is compared with.
- A regular expression that is not valid leaves all settings of Compare Options as they were.
- Ignoring case leaves alone the few letters whose other case has another length in UTF-8.
- As on Windows, the first click on a mark in the view without the focus only goes to that view.

## Tests

`plugins/tests/comparePlusTest.cpp` runs it in Notepad++, as `comparePlus`, with Git repositories and an SVN database made for the
test. Against the original 3.1.0 under Proton, Compare and Find Unique Lines gave the same marked lines, blank lines and marked
characters for ten pairs of files, eight of them with random changes. The other commands and options were not compared with
it, and the plugin was only compiled for Windows, with MinGW.
