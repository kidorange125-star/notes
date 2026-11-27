<p align="center">
  <img src="res/icon-256.png" width="112" alt="notes icon: a yellow pencil">
</p>

<h1 align="center">notes</h1>

<p align="center">
  A tiny notes app for Windows. Type, and it's saved.<br>
  Native Win32, no runtime, no account, about 1.5 MB of RAM.
</p>

<p align="center">
  <a href="https://gitlab.com/kidorange125/notes/-/releases"><b>Download for Windows</b></a>
  &nbsp;·&nbsp; <a href="#features">Features</a>
  &nbsp;·&nbsp; <a href="#keyboard-shortcuts">Shortcuts</a>
  &nbsp;·&nbsp; <a href="#build-from-source">Build</a>
</p>

![notes showing a list of notes on the left and the open note on the right](docs/screenshot.png)

> **Looking for a text editor?** Try **[text](https://gitlab.com/kidorange125/text)**: the same tiny
> approach with a blue pen icon. It opens any text file and saves it back in the same encoding and
> line endings.

## Features

- **Autosave.** Notes are saved about a second after you stop typing, and again when you switch notes,
  minimise, close or shut down Windows. Each save writes a temporary file first and then swaps it in,
  so a crash can't leave a note half-written.
- **Plain files.** Every note is a UTF-8 `.txt` file in `Documents\Notes`, so you can open, back up or
  sync them with anything. Any `.txt` file you drop into that folder shows up too.
- **Search** across titles and full text, ignoring case and accents.
- **Safe delete.** Deleted notes go to the Recycle Bin.
- **Opens instantly**, with no sign-in and no setup. A second launch brings back the window you already have.
- **Follows Windows light/dark mode**, is sharp on high-DPI screens, and remembers its size and text size.

## Keyboard shortcuts

| Keys | Action |
| --- | --- |
| Ctrl+N | New note |
| Ctrl+F | Search (Enter opens the top result, Esc clears) |
| Ctrl+S | Save now (never needed, but it's there) |
| Ctrl+Plus / Ctrl+Minus / Ctrl+0, Ctrl+wheel | Text size |
| Del (in the list) | Move the note to the Recycle Bin |
| Ctrl+Backspace | Delete previous word |
| Right-click a note | New, show in folder, delete, open the notes folder |

## Install

Download `notes.exe` from [Releases](https://gitlab.com/kidorange125/notes/-/releases) and run it. It's a
single file with nothing to install. The exe isn't code-signed, so Windows SmartScreen may ask first:
choose **More info → Run anyway**.

## Build from source

Needs the Visual Studio C++ Build Tools.

```powershell
.\build.cmd             # -> build\notes.exe
.\install.ps1           # copies it to %LOCALAPPDATA%\Programs\notes and adds a Start Menu shortcut
.\install.ps1 -Desktop  # also a desktop shortcut
.\install.ps1 -Uninstall
```

`tools\make_icon.py` (Pillow) draws the icon.

## Limits

- Undo is one step deep, like classic Notepad, because notes uses the built-in Windows edit control.
- There is no spell check, which keeps memory use down.

## License

[MIT](LICENSE) © Noah Ward
