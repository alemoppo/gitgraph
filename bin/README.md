# GitGraph for Windows x64

**[Download gitgraph.exe](gitgraph.exe?raw=true)** · [Full guide](../README.md)

You need Windows 10 or 11 (x64) and [Git for Windows](https://gitforwindows.org/)
on `PATH`. The executable includes its libraries and uses Windows fonts.
It is unsigned, so SmartScreen may ask for confirmation.

Drag a repository folder onto `gitgraph.exe`, or run it from PowerShell:

```powershell
.\gitgraph.exe "C:\Projects\my-repo"
```

Double-clicking the executable opens the nearest repository containing it,
or a folder picker if there is none.

- `Ctrl+F` searches branches, tags, commits, authors, and messages.
- `Ctrl+G` opens the **Repository** menu for file history, uncommitted
  changes, advanced search, and local tags.
- `F5` fetches remote changes. GitGraph reloads local changes automatically.

Browsing is read-only. **Update** and **Go here** can change working files.
**Local tags** can create and delete tags without pushing them.

Run `.\gitgraph.exe --licenses` to view the embedded license notices.

Portions of this software are copyright (c) 2025 The FreeType Project
(https://freetype.org). All rights reserved.
