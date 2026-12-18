# Change Marks

Marks beside the text which lines are new or changed, and where lines are gone. Written for the Qt port of Notepad++.
GPL 3 or later, as Notepad++.

| Mark | |
|---|---|
| Green bar | New lines |
| Blue bar | Changed lines |
| Red wedge | Lines are gone between these two |

**What it compares with**

- A file in a Git repository: with the last commit, also after saving. A file that was added but not committed yet: with what
  was added.
- Any other file: with the file as it was opened or last saved. When another program changes it and it is loaded again, what
  came new is marked, until the next save or reload.

A commit, or going to another one, is noticed by itself.

## Using it

A click on a mark shows the text that was there before, to copy it or put it back. In **Plugins > Change Marks**:

| | |
|---|---|
| Next Change, Previous Change | Alt+F3, Alt+Shift+F3 |
| Show Previous Text, Revert Change | For the change at the caret. Undo takes a revert back |
| Clear Marks of a File without Git | Takes the text as it is for seen |
| Show Changes in the Margin | On or off |
| Compare with the Last Git Commit | Off compares all files with what was saved |
| Hide the Margin of Change History | Notepad++'s own orange and green marks, which only know the changes since a file was opened. Its commands in the Search menu go on working |

The settings are in `plugins/Config/ChangeMarks.json` in the settings folder.

## Limits

- Other version control systems than Git count as none.
- Line ends are not compared, so a file that only has other ones is not marked.
- Files over 20 MB have no marks, and files in Git LFS are compared as files without Git, as the commit has only their number.
- A commit in an encoding that Notepad++ does not tell plugins is read by finding the one that fits the file on the disk. If
  none fits, the file is compared as one without Git.

## How it works

- `Diff` finds the differences with Myers' algorithm, and divides texts that differ much at the lines that both have once.
- `Git` runs `git cat-file`, which neither changes the repository nor runs filters, hooks or other commands that its settings
  name, as opening a file of an unknown repository must do no harm. It watches the `.git` folder and the log of `HEAD`.
- `Marks` compares the text anew after changes instead of following them, as Notepad++ does not tell plugins of a reload.
  The margin is the editors' sixth, as the fifth is the Golang plugin's. The markers are four of those for plugins.
- With its margin hidden, the markers of the Change History are made empty, as Scintilla would colour whole lines for them.

`test/unitTest.cpp` runs as `changeMarksUnit`, and `plugins/tests/changeMarksTest.cpp` in Notepad++ as `changeMarks`, with a
real repository, and `changeMarksRestored`.
