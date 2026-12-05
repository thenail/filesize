# Microsoft Store

The Store package is an MSIX of the same build the installer and the zip take. `build.ps1 -Store` copies the files into `build\store\layout\<platform>`, adds [Package.appxmanifest](Package.appxmanifest) (as `AppxManifest.xml`) and the logos in [Images](Images), and packs them:

```powershell
.\build.ps1 -Platform x64 -Store
.\build.ps1 -Platform ARM64 -Store
```

This gives `build\store\FileSize-store-<version>.msix` and `FileSize-store-ARM64-<version>.msix`. CI builds both for every run as its `store` artifact. They are unsigned: the Store signs what it publishes. On an x64 PC, build x64 first: the ARM64 package takes the MCP server's `manifest.json` from the x64 build, since an ARM64 exe can't run there to write it.

Packaged, the app's settings and saved scans go where Windows keeps a package's own copy of `%APPDATA%` and `%LOCALAPPDATA%`; nothing else differs.

## The app in the Store

| | |
|---|---|
| Store ID | **9P0FSLPLM85S** |
| Page, once live | https://apps.microsoft.com/detail/9P0FSLPLM85S |
| Store link | `ms-windows-store://pdp/?productid=9P0FSLPLM85S` |
| Identity name | `10870thenail.Filstorlek` |
| Publisher | `CN=29C2969E-723A-4E87-9379-787C2F8BA50C` (thenail) |
| Package family name | `10870thenail.Filstorlek_5xp0vwj4530d0` |

[Package.appxmanifest](Package.appxmanifest) holds the identity from **Product management > Product identity** in [Partner Center](https://partner.microsoft.com/dashboard/apps-and-games/overview). The identity name comes from the first name reserved for the app, "Filstorlek", and never changes. The manifest's `Properties/DisplayName` has to be one of the names reserved for it.

## First submission

1. Build both packages, or take the `store` artifact of the latest [Build](https://github.com/thenail/filesize/actions/workflows/build.yml) run.
2. Start a submission:
   - **Pricing and availability**: Free.
   - **Properties**: category *Utilities & tools*. Privacy policy URL: `https://thenail.github.io/filesize/#privacy`. Website: `https://thenail.github.io/filesize/`. Support: `https://github.com/thenail/filesize/issues`. That repository holds only the website, in `docs/`; the source stays on Azure DevOps.
   - **Age ratings**: the questionnaire. No user interaction, sharing or purchases gives the lowest rating. It can only be filled in on the website, and has to be done before the submission is committed.
   - **Packages**: upload both `.msix` files. Leave the device families at Desktop.
   - **Submission options**: `runFullTrust` is a restricted capability and needs a reason. For example: *File Size is a desktop app built with WinUI 3 and Win32. It reads the size of every folder on the user's drives, adds "Open in File Size" to File Explorer's menu, and deletes files the user chooses through Windows' own file operation (IFileOperation). These need a full-trust process.*
   - **Store listings**: English first, and any of the other 18 languages, with the text and screenshots under [Listing](#listing).
3. Submit. Certification usually takes a few days.

## Listing

**Screenshots**, 2880×1620, in this order: [Screenshots/drive.png](Screenshots/drive.png) (a drive, with what is worth deleting ticked in the Selected pane), [Screenshots/list.png](Screenshots/list.png) (Caches and temporary files) and [Screenshots/duplicates.png](Screenshots/duplicates.png) (Duplicates and disk images). All dummy data, made in Windows Sandbox by [tools/screenshots/Take-Screenshots.ps1](../../tools/screenshots/Take-Screenshots.ps1).

**Short description**

> See what takes up the space on your drives, find what is worth deleting, and free it up safely.

**Description**

> File Size scans your drives and shows how much space every folder and file takes, in a table you can sort and open up like File Explorer's. Sizes grow while the scan runs, and stay up to date as files change while File Size is open.
>
> Below the drives, seven lists show what is usually safe to clear away: caches and temporary files, the Recycle Bin, downloads you haven't touched in months, duplicate files and disk images, what Windows leaves behind after updates, older versions of tools and SDKs, and large files nobody has opened in years. Each item says why it is there.
>
> Tick what you want to remove, from any list, folder or drive. Everything you tick gathers in one place, with its total, and one button sends it to the Recycle Bin. File Size won't delete Windows itself or the folders Windows needs, and warns you about files that belong to installed programs.
>
> It keeps the last scan of each drive, so it opens with your results straight away. It needs no account and no administrator rights, and it never sends anything anywhere.

**Features**

> Every folder and file on your drives, sized, in a sortable table
> Sizes fill in while the scan runs, and stay current while the app is open
> Seven lists of what is worth deleting, each item with its reason
> Finds duplicate files, checked byte for byte
> Collect items from anywhere, then delete them in one go, with a confirmation
> Won't delete Windows or the folders it needs
> "Open in File Size" on File Explorer's right-click menu
> Lets AI apps on your PC suggest what to delete, through an MCP server. Only you can delete
> No account, no tracking, no administrator rights, and nothing leaves your PC

**Keywords**: disk space, disk usage, storage, folder size, cleanup, duplicates, free up space

**Note for certification** (under *Submission options > Notes*)

> File Size opens on the PC's first fixed drive and scans it. On a large drive the first scan takes a few minutes, and the table fills as it goes. The lists of what is worth deleting are below the drives in the left pane. Removable and network drives appear when turned on in Settings. Deleting always asks for confirmation. The MCP server (filesize-mcp) can only read sizes and suggest items; it cannot delete anything.

## Later versions

The version comes from `src\FileSize\FileSize.rc`. The Store refuses a package whose version is not higher than the one before.

## Testing a package locally

With Developer Mode on (**Settings > System > For developers**) and no other copy of File Size running:

```powershell
Add-AppxPackage -Register build\store\layout\x64\AppxManifest.xml
```

To remove it: `Get-AppxPackage 10870thenail.Filstorlek | Remove-AppxPackage`.

The Windows App Certification Kit runs the checks the Store runs, from an elevated prompt:

```powershell
& "${env:ProgramFiles(x86)}\Windows Kits\10\App Certification Kit\appcert.exe" test -appxpackagepath build\store\FileSize-store-<version>.msix -reportoutputpath build\store\wack.xml
```
