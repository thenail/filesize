<div align="center">

<img src="packaging/store/Images/Square150x150Logo.png" width="72" alt="">

# File Size

**See what takes up the space on your drives, and delete what you don't need.**

</div>

## What it does

- **Every folder, sized.** File Size scans your drives and shows how much each folder and file takes, in a table like Explorer's: open folders in place, or step into one and follow the breadcrumb back.
- **Sizes as it scans.** The table fills in while the scan runs, with every folder's size growing as its files are found.
- **Stays current.** While File Size is open it follows changes as they happen. It keeps the last scan of each drive - a few MB, compressed - so it opens with your results straight away, where you left off, with the largest folders opened on a first look.
- **Your columns.** Size on disk, share, size, files, folders, type and date modified: right-click the headings to choose them and put them in order, and click one to sort by it. Folders come first, as in Explorer. On a narrow window the last columns step aside until there is room.
- **Find things.** Filter by name, or by extension with `.mp4`. Or show every file under a folder in one list, largest first.
- **Collect, then act.** Tick files and folders in any folder, on any drive: they gather in the Selected pane beside the table, which opens at the first tick, grouped by where they were picked - a drive, one of the lists below, or an AI app - each group with its own Clear. The button at its foot moves them to the Recycle Bin, with their total on it; *Delete permanently* beside it skips the Recycle Bin. It acts on that list and nothing else, always with a confirmation, and then says how much was freed. File Size won't delete Windows itself or the folders Windows needs, and warns about files that belong to installed programs.
- **What is worth deleting.** Below the drives, seven lists, drawn up across all the drives: things that come back by themselves (temp files, caches, crash dumps, build output, old installers); what is in the Recycle Bin, with a button to empty it; downloads left alone for three months; copies and disk images; what Windows leaves behind (the previous Windows after an upgrade, downloaded updates, crash dumps); older versions of SDKs and tools, older phone backups, and Unity editors none of your projects uses; and large files unchanged for years. Each opens as a page like a drive's, with the reason beside every item and a box in its heading that selects them all.
- **From Explorer.** Right-click a folder, or the empty space inside one, and choose *Open in File Size*. No administrator rights needed: the Store version adds it to Windows 11's menu, the installer (an option, on by default) under *Show more options*, for drives too.
- **Looks like Windows.** Settings' layout: drives down the left (drag the pane's edge to widen it), the page beside them, Mica behind it all.
- **19 languages**, following your Windows language.

## Install

From the [Microsoft Store](https://apps.microsoft.com/detail/9P0FSLPLM85S) (or `winget install 9P0FSLPLM85S`), or the installer from the [latest release](https://github.com/thenail/filesize/releases/latest):

| Your PC | File |
| --- | --- |
| Most PCs (Intel and AMD) | `FileSize-setup-<version>.exe` |
| ARM-based PCs (e.g. Snapdragon) | `FileSize-setup-ARM64-<version>.exe` |

It installs for your user account, with no administrator password needed. Windows 11, and Windows 10 from version 1809 onwards. There are zips too, to run it without installing.

## How sizes are counted

- **Size on disk** is what a file really takes on the drive: less for compressed and sparse files and for OneDrive files that are online only, and nothing for tiny files kept inside the drive's own file table. **Size** is the bytes in the file, as Explorer shows it.
- Files with more than one name (hard links; Windows is full of them) are counted once.
- Junctions, symbolic links and mount points are shown but not followed, so nothing is counted twice.
- OneDrive files are never downloaded: File Size only reads folder listings.
- File Size runs without administrator rights, so it cannot see into folders that belong to Windows or to other users. The summary says how much of the used space that is.
- The one-list view reads every file under a folder of up to 3,000 folders; for a bigger one it lists the drive's 5,000 largest files that are in it.
- Removable drives are scanned when you open them, and not watched: a watch would stop Windows from ejecting them.

## For AI apps (MCP)

File Size comes with an MCP server, `filesize-mcp.exe`, so AI apps on the same PC - Claude Desktop, Claude Code, VS Code, Cursor, Windows' own agents - can ask what takes up the space and pick out what to clear up - the deleting stays with you. It answers from File Size's saved scans (or scans a folder there and then), and nothing leaves the computer.

| Tool | What it does |
| --- | --- |
| `list_drives` | The drives, how full they are, and when each was last scanned |
| `get_folder` | What is in a folder, largest first, with sizes and shares |
| `find_largest_files` | The largest files under a folder, optionally of one type |
| `select_for_deletion` | Puts files and folders worth deleting in File Size's Selected pane, each with the reason - deletes nothing |
| `get_selection` | What is in the Selected pane, and how much deleting it would free |
| `unselect` | Takes items out of the Selected pane, or empties it |
| `open_in_file_size` | Shows a folder in the File Size app |

The server cannot delete anything. It selects what is worth deleting, and you look it over in the app - reasons under each item, ticks in the table - and press the delete button yourself. The selection is kept in `%LOCALAPPDATA%\FileSize\selection.json`, shared by the app and the server; an open File Size picks up changes at once.

**Store version:** Windows lists the server for its own agents, and `filesize-mcp` works on the command line. In Claude Code:

```powershell
claude mcp add filesize -- filesize-mcp
```

**Installer or zip:** use the full path, e.g. `%LOCALAPPDATA%\Programs\File Size\filesize-mcp.exe`. In Claude Desktop's `claude_desktop_config.json`:

```json
{ "mcpServers": { "filesize": { "command": "C:\\Users\\you\\AppData\\Local\\Programs\\File Size\\filesize-mcp.exe" } } }
```

`filesize-mcp --manifest` writes the MCP bundle manifest the Store package carries; the server itself is in `src/FileSize.Core/McpServer.cpp`.

## Building from source

Needs Visual Studio 2026 (or 2022) with the *Desktop development with C++* workload and the *Windows App SDK C++* component.

```powershell
.\build.ps1                               # Debug x64, runs the tests
.\build.ps1 -Configuration Release -Platform ARM64
.\build.ps1 -Installer                    # Release build plus the setup exe
.\build.ps1 -Zip                          # Release build plus the zip
.\build.ps1 -Store                        # Release build plus the MSIX (see packaging\store\README.md)
```

The app is C++/WinRT on WinUI 3, built the same way as [Astro Dimmer](https://github.com/thenail/astrodimmer). `src/FileSize.Core` holds everything that is not UI: the scanner, the folder tree and its saved form, the change watcher, the delete rules and the settings, covered by `tests/FileSize.Tests`.

Translations live in one table, [tools/strings.json](tools/strings.json); after changing it, run `.\tools\Generate-Strings.ps1` to write the `.resw` files.

Handy switches: `--theme=dark|light`, `--lang=de`, and `--trace`, which writes timings to `%LOCALAPPDATA%\FileSize\trace.txt`. Ctrl+F goes to the filter, F5 scans again, Backspace goes up a folder.

## Privacy

File Size does not collect any data. It has no account, no analytics and no tracking, and it never connects to the internet. Its settings and saved scans are stored only on your computer, in `%APPDATA%\FileSize` and `%LOCALAPPDATA%\FileSize`.

## License

[MIT](LICENSE)

## Code signing policy

See [the website](https://thenail.github.io/filesize/#code-signing).
