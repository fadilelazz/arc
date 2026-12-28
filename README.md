# arc (working name)

A C++20 engine over `7z.dll` and `libzstd`, a Win32 window (`arc-gui.exe`), an Explorer context menu
(`arcshell.dll`) and a command-line tool (`arc.exe`). Free, no ads, no nags.

## Install
Run `arc-<version>-setup.exe` (from the `arc-setup` artifact of a GitHub Actions build). It installs for
your account only, needs no administrator rights, and has options for the right-click menu and the file
associations. The installer is not signed, so SmartScreen may warn: choose **More info > Run anyway**.
Uninstall from Settings > Apps.

Without the installer, run `arc-gui.exe --register` in the folder where you keep it, and
`arc-gui.exe --unregister` before you move or delete that folder.

## Requirements (Windows 10/11 x64)
- Visual Studio Community 2022 or later, workload **Desktop development with C++** (includes CMake)
- Git
- 7-Zip x64, version 26.05 or later (for `7z.dll`)
- Python 3, only for the tests

## Build (Developer PowerShell for VS, in this folder)
```powershell
git clone --depth 1 --branch 26.06 https://github.com/ip7z/7zip.git third_party/7zip
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
Copy-Item "$env:ProgramFiles\7-Zip\7z.dll" build\Release\
```
CMake downloads zstd 1.5.7 during the first configure.

## Test
```powershell
py tests\smoke.py build\Release\arc.exe build\Release\7z.dll
```

## Use
```powershell
cd build\Release
.\arc a out.7z C:\data -p --encrypt-names          # AES-256, asks for the password twice
.\arc a out.zip C:\data --split 100m --level maximum
.\arc a out.tar.zst C:\data --threads 8 --low-priority
.\arc l some.rar
.\arc t some.7z
.\arc x some.rar                                   # into .\some\
.\arc x some.zip --here --overwrite rename
```
`-pSECRET` also works, but other programs can see command lines, so prefer `-p`.

## Behaviour worth knowing
- Files are extracted to a temporary file first, so a wrong password or bad data never damages an existing file.
- Links inside archives are not created. Paths that try to leave the destination are refused.
- `--delete-after` removes originals only after the new archive passes a full test.
- ZIP passwords must be ASCII (a 7-Zip limit). Use .7z for other characters.
- One password per archive; entries using a different one are reported as failed.
- Split ZIP files are `.zip.001, .002` (7-Zip style), not WinZip `.z01`.
- Opening `.tar.gz` and similar unpacks the tar to the temp folder first, which needs disk space.
- Paths longer than 260 characters are not fully supported yet.

## Window (arc-gui.exe)
Keep `7z.dll` next to it. Open with Ctrl+O, by dropping an archive on the window, or `arc-gui file.zip`.

| Key | Action |
|---|---|
| Ctrl+O / Ctrl+W | Open / close archive |
| Ctrl+F | Search (`*` and `?` work), Esc clears |
| Enter or double-click | Open folder or view file |
| Backspace | Up one folder |
| F2 | Rename in archive |
| Del | Delete from archive |
| Ctrl+A | Select all |

- Drop files on an open `.7z`, `.zip` or `.tar` to add them to the folder you are viewing.
- Drag items out to Explorer to extract them. Extraction starts when you release the mouse.
- Files opened with View are temporary copies: changes to them are not saved back into the archive.
- Temporary copies are removed when arc closes, so let a large drag-out finish first.
- RAR, ISO, CAB, split and `.tar.gz`-style archives are read-only.

## Dialogs
- **Add:** format, level, dictionary, threads, split, AES-256 password, encrypt names (7z), delete after a
  passing test, comment (unsplit ZIP).
- **Extract:** here, into a folder named after the archive, or elsewhere; overwrite policy.
- **Test:** quick CRC test or a full report with per-file SHA-256; copy or save it.
- **Info:** properties, archive SHA-256, comment (editable for ZIP).
- **Scan:** extracts to a temporary folder and runs Microsoft Defender on it. A clean result is Defender's
  opinion, not a guarantee. Encrypted archives are decrypted first, so they are scanned too.

## Explorer
- **Right-click menu** (submenu **arc**): Compress to `<name>.7z` / `.zip`, Add to archive..., and for
  archives Extract Here, Extract to `<name>\`, Extract files..., Test archive. Windows 11 shows it under
  **Show more options** (or Shift+right-click).
- Compressing from the menu never overwrites: a second archive becomes `name (2).7z`.
- **File types:** `.7z .zip .rar .tar .gz .tgz .bz2 .tbz2 .xz .txz .zst .tzst .iso .cab` (and `.001` if you
  tick it), each with its own icon.
- Turn either on or off in **Settings > Explorer integration**.
- Windows does not let a program make itself the default. If a type still opens elsewhere (usual for
  `.zip`, or if you once chose another app), pick arc in Settings > Apps > Default apps. The arc icon
  appears on the types that open with arc.
- After an update, Explorer may keep using the old menu until you sign out and in again.

## Rename
F2 or right-click > Rename, in `.7z`, `.zip` and `.tar`. Nothing is recompressed, but the archive is
rewritten, so a large one takes a moment. From the command line: `arc r archive.7z docs/old.txt new.txt`.

## Dragging out of an encrypted archive
arc asks for the password before the drag, then you drag again. While a drag is extracting, Windows
holds the mouse, so cancel with **Esc**.

## Not yet
SFX builder, Windows 11's top-level menu (needs a signed package).
The toolbar cannot be reached with the Tab key.
The Windows file and folder pickers are drawn by Windows.
