# The CuffScript IDE

A desktop editor for CuffScript: tabs, highlighting, a file explorer, search across files, an outline of the file, mistakes
shown as you type, and a terminal that runs your program and takes what it reads with `input()`. It is a Python
program, `ide/ide.py`, built on Tkinter, and it runs programs with `cuffc`, so what a program does in the IDE is what it does on the
command line.

## Starting it

- **From the Windows installer:** "CuffScript IDE" in the Start menu, or double-click a `.cuff` file
  ([Installation](installation.md#the-windows-installer)).
- **From a release or your own build:** the single-file program `ide/dist/CuffScriptIDE.exe` (`CuffScriptIDE` on Linux and macOS);
  [Building](../contributing/building.md) shows how to make it.
- **From the source:** `python3 ide/ide.py` (`python ide\ide.py` on Windows) with Python 3.8 or later and Tkinter, which comes
  with Python on Windows and macOS; on Linux it is a package of its own (`python3-tk` on Debian and Ubuntu).

Files named on the command line are opened in tabs: `CuffScriptIDE.exe notes.cuff`, or `python3 ide/ide.py a.cuff b.cuff`.

### Which `cuffc` it uses

The IDE runs and checks programs with a `cuffc` it finds in this order: the file that the `CUFFC_PATH` environment variable names;
`cuffc` (or `cuffc.exe`) beside the IDE program, then in the folder it was started from; then on your `PATH`. The status bar shows
the one in use. **Settings > Select Compiler...** picks another, and `%ENGINE <path>` in the terminal does the same. Without a
`cuffc` the editor still works, and running says where it looked.

## Editing

- **Tabs.** Each file is a tab; drag a tab to move it, **Ctrl+Tab** and **Ctrl+Shift+Tab** go to the next and the previous one, and
  **Ctrl+W** closes one (asking first if it has unsaved changes). A file that is already open is not opened twice.
- **Files keep their form.** A file is read and written as UTF-8. Its line endings (LF or CRLF; in a file that has both, the kind that most of its lines have) and a byte order mark, if it had
  one, are kept when it is saved. A file that is not valid UTF-8 is not opened, so that saving it cannot damage it, and neither is
  one over 8 MB. Saving over a file that something else changed after it was opened asks first.
- **Highlighting** knows the keywords, the types, the built-in functions and every library function, and colours strings,
  f-strings, patterns, numbers and comments.
- **Parameters.** Typing the `(` of a call, or a `,` in it, shows the function's parameters below the line, with the one being
  written marked, and what the function does. It knows the built-in and library functions, and the functions, classes and
  methods of the file and of the modules it loads with `use ... from`; for these it shows the `note:` lines right above the
  declaration. For a library that the file does not load it names the `use` that is missing. A method is looked up by the type its variable is
  declared with, and where the text does not say, every method of that name is shown, four at most. **Escape** closes it, and so
  does leaving the call. **Edit > Show Parameters** (**Ctrl+Shift+Space**) opens it for the call the cursor is in.
- **Insert.** The right-click menu puts in a keyword, a type, a function of the file, a built-in function or one of a library, by
  name and parameters. A function gets its brackets, around the selection when there is one, and the first call of a library
  adds its `use` line. **Undo** takes both back at once.
- **Autocomplete** (**Ctrl+Space** or **Alt+/**; **⌥Space** or **⌥/** on macOS) completes keywords, type names, built-in
  and library functions, and the functions and classes of the file and its modules; after a dot, methods.
- **Enter** keeps the indentation of the line, goes one level deeper after `do:` and after a bracket that stays open, and comes
  back to the level of the statement when its last bracket is closed.
- **Edit** has the usual commands and these: **Find** (**Ctrl+F**, then **F3** and **Shift+F3**), **Replace** (**Ctrl+H**),
  **Go to Line** (**Ctrl+G**), **Duplicate Line** (**Ctrl+D**), **Delete Line** (**Ctrl+Shift+K**), **Toggle Comment**
  (**Ctrl+Shift+C**, which puts `note: ` in front of each line or takes it away, and unwraps a `note:` ... `endnote` block), and **Tab** and **Shift+Tab** to indent and outdent the selected lines.
- **Format Document** (**Edit**, **Shift+Alt+F**; **⌥⇧F** on macOS) lays out the whole file in the house style with
  [`cufffmt`](../reference/cufffmt.md), as one step that **Undo** takes back; the cursor stays on its line. A file with a syntax
  error is left as it is (the Problems panel shows the error), and so is one whose result fails one of the formatter's checks;
  the status bar says which. The IDE uses the `cufffmt` that the `CUFFFMT_PATH` environment variable names, or the one beside
  the `cuffc` in use, beside the IDE program, in the repository's `formatter/` folder, or on your `PATH`, in that order. The
  Windows installer puts it beside the IDE.
- **View** sets the font size (**Ctrl++**, **Ctrl+-**), and **Settings > Theme** switches between a light and a dark theme.

On macOS, **⌘** stands in for **Ctrl** throughout. The IDE does not save its settings: the theme, the font size, the compiler you
picked and the run options last until it is closed.

## The side bar

**Ctrl+B** shows and hides it; its four views are also on the **View** menu.

- **Explorer** (**Ctrl+Shift+E**) shows a folder opened with **File > Open Folder...** (**Ctrl+Shift+O**). Double-click a file to
  open it. The right-click menu makes files and folders, renames (**F2**), duplicates, deletes, copies a path, shows the item in
  your file manager, opens a terminal there, and runs a `.cuff` file. **Delete removes the file for good**, not to the recycle
  bin, after asking; a tab of a deleted file stays open with its text, as an unsaved document. Deleting a link (a symbolic link,
  or a junction on Windows) removes the link and leaves what it leads to.
- **Search in Files** (**Ctrl+Shift+F**) searches every file under the open folder, open tabs included with their unsaved text,
  and does not follow links to other folders.
  The three buttons beside the box match case (**Aa**), whole words (**ab**) and a regular expression (**.\***, Python's syntax,
  not CuffScript's [patterns](text-and-patterns.md)). **Files** takes names to include and, after a `!`, to leave out, separated
  by commas: `*.cuff, !build`. A search shows at most five thousand results.
- **Outline** (**Ctrl+Shift+L**) lists the classes, functions, methods, fields, constants and top-level variables of the file,
  follows the cursor, and can be filtered by typing.
- **Problems** (**Ctrl+Shift+M**) lists what is wrong with the open files. While you type, the IDE hands the tab's text to
  `cuffc --check`, which reads the program without running it and reports the first syntax error, or every mistake that
  [the check before a run](../reference/check.md) finds; an error that happens only while a program runs shows in the terminal when you run it. Each problem is
  underlined in the editor, the number of its line is red, and clicking it in the list goes there; so do the arrow keys and **Enter**. A long message goes on in the next line. To copy, drag over the text
  and press **Ctrl+C**, or use the right-click menu, which copies one problem or all of them. A `cuffc` from before 7.0.0 only finds syntax errors.
  In a file without mistakes, **an advice** is marked in the same places in amber: a `loop repeat` from 1 to the length of something that may be empty, which would then
  [count down](../reference/language.md#53-loops). Nothing is said when the text tests the length above, or puts something in the list.

## Mending a problem

- **The pointer on an underline** opens a box with the message, the hint and the code of the error.
- **F8** and **Shift+F8** (**Edit > Next Problem**, **Previous Problem**) go from one problem of the file to the next, and show the same box. **Escape** closes it.
- **Quick Fix** (**Ctrl+.**; **⌥Return** on macOS; also in the right-click menu) lists what can be changed for the problem at the cursor, and does what you pick, as one step that **Undo** takes back:

| Problem | What it offers |
| :--- | :--- |
| A library function whose library is not loaded | The `use` line. |
| A name that nothing declares | Names of the file, of the language or of a library that are spelled almost the same. A library function brings its `use` along. |
| A global variable that the function has not [bridged](../reference/language.md#71-reaching-a-global-from-a-function) | A `global` line at the top of the function. |
| A field or a method of the same object without `self.` | The name with `self.` in front. |
| A method or a function without its parentheses | The parentheses. |
| A word of another language, such as `null`, `int` or `len` | The word that CuffScript has for it. |
| A loop that counts down when a list is empty (an advice) | `by 1` behind the range. |

The box says when there is a quick fix. For other problems there is none: what is meant cannot be read from the text.

## Running a program

**Run > Run Script** (**F5**; **⌘R** on macOS) runs the current tab, unsaved changes included. A saved tab with no changes runs
from its file. Otherwise the text is written to a temporary file in the tab's own folder (`.cuffscript_ide_*.cuff`, removed
afterwards), so `use ... from` and the file functions find the files beside it, as they would for the saved file; in a folder you
cannot write to, such as an all-users installation's examples under Program Files, the IDE says so and asks you to save the
script elsewhere or undo the changes. An untitled tab runs in the terminal's working folder.

The output goes to the terminal at the bottom, with error reports in colour; clicking the location in an error report goes to the
line. The terminal keeps its height when the window changes size; drag the line above it to give it more or less room. While the
program runs, the terminal's input line is what it reads: each line you enter there is a line for `input()`. A program that prints
faster than the terminal can show waits for it, so **Stop** works on one that never ends. **Stop** (**Shift+F5**; **⌘.** on macOS)
ends it. **Run > Show Syntax Tree** and **Run and Show Bytecode** run `cuffc --ast` and `cuffc --bytecode` on the tab.

## The terminal's commands

When no program is running, the terminal takes commands. A command is `%` and its name in capitals; **Help > IDE Commands**
lists them, and `%HELP` prints them.

| Command | What it does |
| :--- | :--- |
| `%RUN [file] [options] [arguments]` | Runs a file, or the current tab when no file is named. Options are `cuffc`'s ([`cuffc`](../reference/cuffc.md)); the words after the file reach the program's `args()`, and after `--` so do ones that start with `-`. |
| `%AST [file] [options]` | Prints the tokens and the syntax tree without running. |
| `%BYTECODE [file] [options] [arguments]` | Runs and prints the bytecode as it is compiled. |
| `%SET [options]`, `%SET --reset` | Sets options that every run gets, such as `%SET --timeout 2000`, or clears them. |
| `%FLAGS` | Lists the options the `cuffc` in use accepts. |
| `%CD [folder]`, `%PWD`, `%LS [-a] [folder]`, `%CAT <file>` | Changes and shows the working folder, lists a folder, prints a file. `%LS` and `%CAT` are also `%DIR` and `%TYPE`. |
| `%OPEN <file>...`, `%NEW` | Opens files in tabs, or a new tab. |
| `%ENGINE [path]` | Shows the `cuffc` in use, or uses another. |
| `%CLEAR`, `%HISTORY`, `%HELP [command]` | Clears the terminal (also `%CLS`), shows the commands entered, shows help (also `%?`). |

A file name without an extension finds the `.cuff` file of that name. The up and down arrows go through the commands you entered,
and, while a program runs, through the lines you gave it.

## Editing the input line

The line after the prompt edits as a text box does, and nothing above it can be changed: a selection that reaches into earlier
output copies all of it, but only the part on the input line is deleted or replaced.

| Key | What it does |
| :--- | :--- |
| typing, **Ctrl+V** | Replaces the selected part of the line, or inserts at the caret. Pasted text of several lines is several entries. |
| **Backspace**, **Delete** | Deletes the selected part of the line, or the character before or after the caret. With **Ctrl**, the word. |
| **Ctrl+A** | Selects the line; with nothing to type into, everything in the terminal. |
| **Ctrl+X**, **Ctrl+C** | Cut and copy. **Ctrl+C** with nothing selected stops the running program, or clears the line. |
| **Home**, **End**, **Ctrl+Left**, **Ctrl+Right** | Go to the start or end of the line, or a word back or on. With **Shift**, **Home** and **End** select. |
| **Ctrl+U**, **Ctrl+K** | Delete from the caret to the start, or to the end, of the line. |
| **Escape** | Drops the selection. |
| **Ctrl+L** | Clears the terminal and keeps what you were typing. |
| **Ctrl+D** | On an empty line, ends the program's input, as end of file. |
| **Tab** | Completes a command or a file name, when no program is running. |

A click inside the line puts the caret there; a click anywhere above leaves it at the end of the line.
