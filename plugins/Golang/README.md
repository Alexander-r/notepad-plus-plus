# Golang

Development in Go, with what IDEs such as GoLand have for it: running, debugging, tests, coverage, profiles, inspections
and a monitor of what a program uses. Written for the Qt port of Notepad++ around Go's own programs. GPL 3 or later, as
Notepad++.

It needs [Go](https://go.dev), and [Delve](https://github.com/go-delve/delve) for debugging. A tool that is missing is
offered to be installed with `go install` when it is first used. Completion, navigation and refactoring in Go are the
Language Client's, with gopls.

## Using it

Everything is in **Plugins > Golang** and in the panel that it shows. The project is the folder with the `go.mod` above
the document, or the document alone. Changed Go files are saved before anything is built.

| | |
|---|---|
| Run, Debug, Stop | Shift+F10, Shift+F9, Ctrl+Shift+F2. Stop asks the program to end, as Ctrl+C does, and ends it at once when used again |
| Build all packages | Ctrl+F9. Errors are in the Problems page, where a click goes to them |
| Test or debug the test at the caret | Ctrl+Shift+F10, Ctrl+Shift+F9. Also benchmarks |
| Breakpoint | Ctrl+F8, or a click in the margin beside the text. Ctrl+Shift+F8 or a right click there for a condition, a number of times, or a message to write in place of stopping |
| Step over, into, out | F8, F7, Shift+F8. F7 and F8 have this meaning only while a program is debugged |
| Resume, run to the caret | F9, Alt+F9 |
| Evaluate an expression | Alt+F8 |

The keys are GoLand's where Notepad++ has not given them another meaning, and can be changed in the Shortcut Mapper.
Green arrows in the margin run, debug or profile `main()` or the test beside them.

**Configurations** have a package or file, its arguments, working folder, build flags, environment variables and a file
with more of them. **All Go Commands** there is for the whole project: variables such as `GOPATH`, `GOPROXY` or `GOOS`, and
flags such as `-tags`. A value may use others, as in `PATH=$PATH:/opt/bin`, with `$$` for a dollar sign. Without a
configuration the document's package is run, or the project's main package.

**Debugging** shows the goroutines, their frames, the variables and watches. A double click on a value changes it, and a
changed one is orange. Values are also beside the code, and under the mouse. The line for expressions takes Delve's too,
such as `call f(1)`. A program that runs already can be debugged, and a core dump opened.

**A program on another machine** or in a container is debugged with a configuration of its own, from **Add Remote** in the
configurations. Delve has to wait for a debugger there, with a command that the page shows, and is not needed here. The
connection is direct or through SSH. Files are matched by their names, whatever folder they were built in. When debugging
is stopped the program goes on, or is ended if chosen.

**Tests** are in a tree with their results and output. Failed ones can be run again alone.

**Coverage**, of the tests or of a program, marks the lines in the margin: green was reached, red was not, yellow in part.

**Profiles** are of processor time, memory, waiting, locks, or an execution trace, for a program or the test at the caret.
A flame graph and a list show where it goes, and a double click opens the function. Profiles can also come from a file, or
from a program that serves `net/http/pprof`. The trace opens in the browser.

**Inspections** are `go vet`, staticcheck, golangci-lint and govulncheck. A package is also checked with golangci-lint when
a file of it is saved, if that is installed, or with what the settings have. What they find is underlined, with a tooltip. **Tools** has Go's other commands.

The **monitor** shows processor time, memory, threads, open files and disk use of what runs, with the processes that it
starts, and of any other process. Goroutines, heap and garbage collections are there too if chosen.

## Limits

- A program gets pipes rather than a terminal. One that draws on the whole screen needs the Terminal plugin.
- A profile of a program is written when `main()` returns or with Stop, so one that ends through `os.Exit` or `log.Fatal`
  has none.
- Numbers and the like can be changed in any frame, but texts only in the innermost one, and no whole structs. A new value can
  only use other variables in the innermost frame.
- Closing Notepad++ ends the programs that run, without asking.
- A remote program has no input or output here, and SSH cannot ask for a password, so it needs a key.
- What gopls finds too, as `go vet` and staticcheck do, is only underlined by the Language Client where that has a server.
- A debugger can attach to programs started here. For others the system may forbid it (`kernel.yama.ptrace_scope`).

## How it works

- `Ide` does the commands. `Process` is a program in a process group of its own, `Debugger` the conversation with Delve over
  the Debug Adapter Protocol. Delve calls back on a Unix socket in a private folder, and the program's input is a pipe. On Windows it calls back on a port of this computer.
  Delve before 1.27.2 changes variables in the innermost frame only, so those of another frame or goroutine are changed by their address.
- `GoOutput` reads what Go's programs write, and `Settings` has the projects. Both need neither Notepad++ nor Go, and
  `test/unitTest.cpp` tests them.
- `EditorMarks` has the fifth margin of the editors, which Notepad++ leaves free, with nine of the markers for plugins, and
  the annotations at line ends. Breakpoints are kept as line numbers that follow the changes, as markers get lost when a
  file is loaded again.
- Profiling a program, and its goroutines in the monitor, need code in it. `Instrument` adds that with the `-overlay` flag
  of `go build`, to that build alone. `main()` is renamed in a copy, and the helper's `main()` calls it. For coverage the
  helper is in Go's own coverage package, as the coverage tool does not see added files. Both look for a file that asks
  them to write, as a signal may be one that the program uses.
- Settings are in `plugins/Config/Golang.json` in the settings folder, readable by the user only, as variables may be secrets.

`plugins/tests/golangTest.cpp` runs as `golangRun`, `golangDebug` and `golangTest` with the Go and Delve of the machine, on a
small project. What is not installed is skipped, so install Delve to test debugging.
