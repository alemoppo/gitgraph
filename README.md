# GitGraph

GitGraph is a portable Git history viewer for Windows. It shows where branches
split, which commits a merge brought in, and where tags point. When the history
supports more than one interpretation, GitGraph shows the shared commits in a
separate lane.

**[Download GitGraph for Windows x64](bin/gitgraph.exe?raw=true)** ·
[Quick start](#quick-start) · [Configuration](#configure-branch-history) ·
[Command line](#command-line) · [Build from source](#build-from-source)

## Quick start

1. Install [Git for Windows](https://gitforwindows.org/) and check that
   `git --version` works in a terminal. Use Git 2.23 or later for **Go here**.
2. Save `gitgraph.exe` anywhere on Windows 10 or 11 (x64). The executable
   includes its libraries and uses Windows fonts. It is unsigned, so Windows
   SmartScreen may ask for confirmation.
3. Drag a repository folder onto the executable, or run it from PowerShell:

   ```powershell
   .\gitgraph.exe "C:\Projects\my-repo"
   ```

Double-clicking the executable opens the nearest repository containing it,
or a folder picker if there is none. You can also open a file or subfolder
inside a worktree, or drop another repository onto the running window.

**Browsing is read-only.** GitGraph watches local changes to branches, tags,
`HEAD`, and `graph.cfg`. It never schedules a fetch. See
[Repository actions](#repository-actions) before updating or switching branches.

## Read the graph

Read from top to bottom, following each commit back to its parents. The graph
uses topological order, so a child always appears above its parents, even when
commit timestamps disagree.

<img src="docs/gitgraph.png" width="620" alt="GitGraph showing main, a merged search branch, two release tags, and a shared commit where the CSV and export branches split">

In this example, `feature/search` was merged into `main` at `v1.1.0`.
Both `feature/csv` and `feature/export` descend from `977b8cbc`. Git records
the commit links but does not say which branch name came first.

| Visual cue | Meaning |
| --- | --- |
| Red commit | The current `HEAD`. Use **Current Pos** to center it. |
| Green block | A branch name below its first visible exclusive commit. Names sharing the same anchor appear together. |
| Yellow label | A tag attached to the commit it identifies. |
| Thin blue line and blue commit | A merge and the exact commit it integrated. The line bends around intervening commits. |
| Purple commits and dashed branches | Shared history with unresolved ownership. A dashed fork also marks an inferred relationship that remains ambiguous. |
| Muted gray commit | History without a current branch, such as a branch deleted after merging. |

Click a commit to inspect its parents and children. Click a branch to highlight
its own commits and the adjacent shared segment along its first-parent history.
**Details** shows the selected reference, commit metadata, and the reasoning
behind the proposed parent. Some interface messages and diagnostics are in Italian.

### Navigation and shortcuts

Drag the graph to pan, or drag the blue rectangle in the overview to jump
across a large history. Hover over a commit or label for more detail.

| Action | Shortcut |
| --- | --- |
| Search / run a query | `Ctrl+F` / `Enter` |
| Next / previous result | `F3` / `Shift+F3` |
| Open the Repository menu | `Ctrl+G` |
| Toggle Details | `Tab` |
| Copy the selected branch name or full commit hash | `C` |
| Toggle local history | `R` |
| Toggle ancestors of the selected branch | `B` |
| Clear selection and filters | `A` |
| Fetch and reload | `F5` |
| Scroll / move one screen | Mouse wheel or arrow keys / `Page Up`, `Page Down` |
| Zoom around the pointer / zoom by steps | `Ctrl` + mouse wheel / `+`, `-` |
| Clear the selection, then exit | `Esc` |

**Local** keeps commits reachable from local branches, tags, or `HEAD` and
hides remote branch labels. **Current Pos** clears a filter if it hides `HEAD`.
**1:1** restores 100% zoom. **Default** clears the search, selection, and filters.

### Search and file history

Search for a branch, tag, full hash, hash prefix (at least four characters),
or text in the author or commit message (at least two characters). For more
specific queries, use **Repository → Advanced search** or type filters directly:

```text
author:"Alex Morgan" message:fix since:2026-01-01 until:2026-03-31
date:2026-01-10 message:"export format"
```

All supplied filters must match. Dates use the committer's UTC date and
include both endpoints. Text matching ignores ASCII case. The toolbar accepts
up to 127 bytes per query.

- **Repository → File history** follows a file across renames from `HEAD`
  using `git log --follow`. Enter a repository-relative path to inspect a
  deleted file. Use `F3` and `Shift+F3` to navigate visible results.
- **Repository → Uncommitted changes** shows staged and unstaged changes
  separately. Select a file to preview up to 512 KiB, or double-click it for
  its history. Untracked files appear as `??` without a preview. Ignored
  files are excluded, and renames appear as a deletion and an addition.

### Compare two commits

1. Click the commit you want on the left, then `Ctrl`-click the one you want
   on the right.
2. Right-click either selected commit and choose **Check for modifications...**.

GitGraph runs `git difftool --dir-diff`. Choose a tool that supports directory
comparison and stays open until the comparison is complete. Git removes the
temporary directories when the tool exits.

Set **Settings → WinMerge executable** to the full path of `WinMergeU.exe`
to use it explicitly. Otherwise GitGraph checks `diff.guitool`, then
`diff.tool`, and finally tries WinMerge.

## Repository actions

| Action | Effect |
| --- | --- |
| **Repository → Reload local graph** | Rereads local history without contacting a remote. |
| **Refresh** (`F5`) | Runs `git fetch` in the background and reloads the graph. Leaves the working tree unchanged. |
| **Update** | Fetches, then fast-forwards the current branch to its configured upstream. Can change working files. |
| **Go here** | Switches branches or checks out a commit after confirmation. |
| **Repository → Local tags** | Creates or deletes local tags. Nothing is pushed. |

### Update safely

**Update** requires a branch with an upstream. After a successful fetch,
GitGraph runs `git merge --ff-only --no-autostash --no-overwrite-ignore @{upstream}`.
Git refuses to merge divergent histories or overwrite ignored files.
GitGraph reloads the graph even if the fast-forward fails, since the fetch
may already have updated remote references.

Both fetch commands respect Git's pruning settings. To remove stale
remote-tracking references, review your fetch refspecs before enabling
`git config --local fetch.prune true`. Explicit tag refspecs can cause
local tags to be pruned too.

### Switch branches or inspect an earlier commit

Commit or stash tracked changes first. Right-click a commit or branch and
choose **Go here**. GitGraph never forces a switch and protects ignored files
from being overwritten.

- **Commit:** switches to detached `HEAD`. If you are already at that commit,
  GitGraph simply centers the view.
- **Local branch:** switches to that branch. Use this to leave detached
  `HEAD`, even when the branch points to the current commit.
- **Remote branch:** switches to the same-named local branch without pulling,
  or creates a tracking branch if it does not exist. An existing branch keeps
  its upstream.

To keep commits made in detached `HEAD`, create a branch before switching
away, for example `git switch -c saved-work`.

### Manage local tags

Check **Target** before creating a tag. It defaults to the selected commit
or `HEAD` when nothing is selected. Leave the annotation blank for a
lightweight tag. Creation never replaces an existing tag. Deletion requires
confirmation and checks that the tag has not changed.

## Configure branch history

GitGraph works without a configuration file. By default, it looks for `main`,
`master`, then `trunk` as the primary branch. To define long-lived branches
or record relationships known to your team, create `graph.cfg` in the
repository root:

```ini
[long-lived]
main
release/hotfix-*
release/*

[parents]
feature/export = main
feature/csv = feature/export
```

In the example above, the second parent rule assigns the purple segment in
the screenshot to `feature/export`. Setting both branches to `main` would
leave that segment shared: the two rules identify a common ancestor but
do not establish which branch continued the original line.

### Matching rules

- **`[long-lived]`** sets lane priority from left to right. The first matching
  entry wins. `*` matches any sequence, including `/`. Matches within a pattern
  use natural order, so `release/2` comes before `release/10`.
- **`[parents]`** uses `child = parent`, with no wildcards. Exact names take
  precedence. A short name can identify a unique remote-only branch; use
  `origin/feature` when several remotes match.
- Put comments on their own lines starting with `#` or `;`. These characters
  are valid inside branch names. Use spaces around the separator when a name
  contains `=`, as in `feature=experimental = main`.
- A missing file is fine. An unreadable or invalid file triggers a diagnostic
  and GitGraph falls back to defaults. Warnings such as unmatched patterns
  allow the other rules to apply. The status bar shows a diagnostic;
  `gitgraph_dump` writes the full list to standard error.

### How GitGraph infers relationships

GitGraph follows first parents to find branch points. A merge makes commits
reachable from another branch without transferring their ownership. Branch
names and commit dates alone cannot establish which sibling was the parent.

Local and remote references keep their actual tips. A same-named pair such
as `main` and `origin/main` can share a lane when their first-parent histories
align. Divergent histories stay separate. If `git switch -c feature origin/develop`
sets `origin/develop` as the upstream, GitGraph keeps that setting for
**Update** and shows the fork after `feature` gains its own commit.

The details panel and text dump distinguish these parent classifications:

| Output | Interpretation |
| --- | --- |
| `certo` | A matching mirror or an aligned, same-named tracking relationship confirmed by Git. |
| `configurato` | An explicit rule from `[parents]`. |
| `dedotto` | The history supports a single plausible parent. |
| `ambiguo` | Multiple interpretations remain possible. A suggestion may be available. |
| `nessuno` | A root branch or no identifiable parent. |

### Personal preferences

**Settings → Reuse columns** lets branches with disjoint histories reuse
space. **Use a separate column** reserves a lane for each named branch family.
Changing this setting preserves the current filter, selection, and zoom.

GitGraph saves preferences across repositories in
`%LOCALAPPDATA%\GitGraph\settings.ini` when you confirm with **OK**:

```ini
[Graph]
CompactBranches=true

[Tools]
WinMerge=C:\Program Files\WinMerge\WinMergeU.exe
```

## Command line

The following PowerShell examples assume `gitgraph.exe` is in the current
directory. `--help` lists all options.

```powershell
.\gitgraph.exe --select main "C:\Projects\my-repo"
.\gitgraph.exe --filter local --search "message:fix" "C:\Projects\my-repo"
.\gitgraph.exe --filter ancestors:main --screenshot main.bmp "C:\Projects\my-repo"
.\gitgraph.exe --headless --frames 2 "C:\Projects\my-repo"
```

`--select` accepts a branch name, full commit hash, or unique hash prefix.
The selection must be visible under the active filter. `--screenshot`
renders a BMP without opening a window. Use `--width`, `--height`, and
`--font` to control the output.

Headless runs use the current directory when no path is supplied, use
compact lanes regardless of GUI preferences, and return an error for an
invalid repository or selection. Set `GITGRAPH_HEADLESS_SCALE` from `1` to
`4` to simulate display scaling. Set `GITGRAPH_DEBUG_DPI=1` to diagnose
changes when moving the window between monitors.

### Inspect the model with `gitgraph_dump`

The [source build](#build-from-source) also produces a console tool.
Run it without options for references, commits, parent decisions, and layout.

```powershell
.\build-portable\gitgraph_dump.exe --summary "C:\Projects\my-repo"
.\build-portable\gitgraph_dump.exe --layout "C:\Projects\my-repo"
.\build-portable\gitgraph_dump.exe --suggest-parents "C:\Projects\my-repo"
```

| Option | Output |
| --- | --- |
| `--summary` | One line with commit, reference, lane, and parent classification counts. |
| `--layout` | Commit rows, lanes, owners, and edges. |
| `--suggest-parents` | Commented suggestions to review and paste under `[parents]`. It never writes `graph.cfg`. |
| `--full` | Full commit messages in the standard dump. |

## Build from source

GitGraph targets Windows and uses Win32 APIs. You need Git, CMake 3.20 or
later, and a C11 compiler. The commands below use Ninja. Run them from the
repository root with the toolchain on `PATH`.

### Portable Windows x64 build

Use 64-bit MinGW-w64 with GCC and G++, for example in an MSYS2 MINGW64
terminal. The first configuration downloads the dependencies pinned by
version and SHA-256 in [portable.cmake](cmake/portable.cmake).

```sh
cmake -S . -B build-portable -G Ninja -DGG_PORTABLE=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build-portable --parallel 4
ctest --test-dir build-portable --output-on-failure
```

The resulting `build-portable/gitgraph.exe` runs without additional DLLs.
To replace the tracked executable in `bin/`, run:

```sh
cmake --install build-portable --component Portable --prefix bin
```

### Development builds

For a dynamically linked GUI, install SDL3 and SDL3_ttf development packages.
For example, in an MSYS2 UCRT64 terminal:

```sh
pacman -S mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,sdl3,sdl3-ttf}
cmake -S . -B build -G Ninja -DGG_PORTABLE=OFF
cmake --build build
ctest --test-dir build --output-on-failure
```

CMake skips the GUI if it cannot find the SDL packages in this configuration.
For a console-only build, set `-DGG_BUILD_GUI=OFF`. With MSVC, use a separate
build directory, supply SDL through a package manager such as
[vcpkg](https://vcpkg.io/), and use `--config Release` for the build and
`-C Release` for CTest with a multi-configuration generator.

### Tests and source layout

Run `ctest --test-dir build-portable -N` to list the tests in your build.
CTest generates disposable repositories under the build directory. Keep
personal work out of `test-repos/`: the fixtures recreate their directories.

The suite covers Git operations, configuration, branch inference, layout,
search, Unicode paths, and headless rendering. Scale tests include a
50,000-commit repository and a deeply nested branch history. Portable builds
also check embedded licenses and imported DLLs.

| Source | Responsibility |
| --- | --- |
| [gitdata.c](src/gitdata.c), [repo_tools.c](src/repo_tools.c) | Git processes, repository monitoring, updates, file history, and tags |
| [config.c](src/config.c), [history.c](src/history.c) | Configuration, branch relationships, and commit ownership |
| [layout.c](src/layout.c), [render.c](src/render.c) | Lane assignment, edge routing, filtering, and scene geometry without SDL |
| [gui_main.c](src/gui_main.c), [gui_tools.c](src/gui_tools.c) | SDL window, interaction, and repository dialogs |
| [dump_main.c](src/dump_main.c) | Console inspection tool |
| [tests/](tests/) | Test fixtures, regression cases, and scale tests |

## License

GitGraph is distributed under the [MIT License](LICENSE). The portable build
includes SDL3, SDL3_ttf, FreeType, HarfBuzz, and MinGW/GCC runtime components.
Git and Windows fonts are supplied separately.

Keep the embedded notices when redistributing the executable. Run
`.\gitgraph.exe --licenses` to read them. Review [notices.cmake](cmake/notices.cmake)
when changing dependencies, build options, or toolchains.

Portions of this software are copyright (c) 2025 The FreeType Project
(https://freetype.org). All rights reserved.
