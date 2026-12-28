# ARC

A fast, free, open-source archive manager for Windows 10 and 11 (x64), written in C++20 on plain Win32.
It is very small, and it stays out of your way: **no ads, no evaluation popups, no Desktop or Start Menu
shortcuts**, no background service.

**[Download the latest release](../../releases/latest)**

## Features
- Browse, search, extract, test, rename and delete inside archives.
- Right-click menu in Explorer, with the actions you choose.
- Drag and drop in both directions.
- Split archives, compression levels, threads and low-priority mode.
- Light and dark theme that follows Windows.
- A command-line tool, `arc-cli.exe`.

## Formats

| Format | Create | Extract |
|---|:-:|:-:|
| 7z, ZIP | yes | yes |
| TAR, `.tar.gz`, `.tar.xz`, `.tar.zst` | yes | yes |
| GZ, XZ, ZST | yes | yes |
| BZ2, `.tar.bz2` | no | yes |
| RAR (RAR4 and RAR5) | no | yes |
| ISO, CAB, `.001` split sets | no | yes |

## Security
- **AES-256** passwords for 7z and ZIP, with **encrypted file names** in 7z.
- **Safe extraction:** links inside archives are not created, paths that try to leave the destination are
  refused, and a wrong password or damaged data never overwrites an existing file.
- **Scan with Microsoft Defender:** ARC extracts to a temporary folder and asks Defender to check it. A clean
  result is Defender's opinion, not a guarantee.
- **Built in the open:** releases are compiled from tagged source by [GitHub Actions](.github/workflows/build.yml).

## Download and install
Get `ARC-<version>-setup.exe` from **[GitHub Releases](../../releases)**. That is the only official download.

1. **Install:** pick the folder (the default is inside your user folder), choose whether ARC may check for
   updates, and press Install.
2. **Configure integration:** tick file types, set up the right-click menu, press Finish.

It installs for your account only and needs no administrator rights. **Modify** and **Uninstall** are in
Windows Settings > Apps > Installed apps. Running a newer setup updates in place and keeps your choices.

For scripts: `ARC-<version>-setup.exe --quiet [--dir <folder>] [--types default|none|zip,7z] [--menu on|off]`
and `uninstall.exe --quiet [--keep-integration] [--delete-settings]`.

The release also has `ARC.exe` on its own. It needs the x64 `7z.dll` from 7-Zip 26.05 or later next to it.

### The builds are not signed yet
Windows SmartScreen may say "Windows protected your PC". Verify the file first, then choose
**More info > Run anyway**.

### Verify your download
Download `SHA256SUMS.txt` from the same release, then in PowerShell:

```powershell
Get-FileHash .\ARC-0.6.0-setup.exe -Algorithm SHA256
Get-Content .\SHA256SUMS.txt
```

The two hashes must match (letter case does not matter). This shows that the file arrived intact and is the one
the release lists; it is not a signature.

## Code signing policy
Releases are **currently unsigned**. The project intends to apply to the SignPath Foundation. If accepted,
this section will read: "Free code signing provided by SignPath.io, certificate by SignPath Foundation."

- Committers, reviewers and release approvers: the repository owner
  ([contributors](../../graphs/contributors)).
- Changes from anyone else are reviewed before they are merged.
- Privacy: ARC contacts GitHub only for the update check described in the [privacy policy](PRIVACY.md), which
  you can switch off.

## Credits and licenses
ARC's own code is [MIT licensed](LICENSE). It builds on:

- **[7-Zip](https://www.7-zip.org)** by Igor Pavlov (`7z.dll`): LGPL and BSD, with the **unRAR restriction**:
  its RAR code may not be used to create a RAR compatible archiver. ARC reads RAR and never creates it.
- **[Zstandard](https://github.com/facebook/zstd)** (`libzstd`): BSD license.

Details in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md). Security reports: [SECURITY.md](SECURITY.md).

## Build from source
Requirements:
- Visual Studio Community 2022 or later, workload **Desktop development with C++** (includes CMake)
- Git
- 7-Zip x64, version 26.05 or later (for `7z.dll`)
- Python 3, only for the tests

In **Developer PowerShell for VS**, in the repository folder:
```powershell
git clone --depth 1 --branch 26.06 https://github.com/ip7z/7zip.git third_party/7zip
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
Copy-Item "$env:ProgramFiles\7-Zip\7z.dll" build\Release\
```
CMake downloads zstd 1.5.7 during the first configure.

To also build the setup (into `build\installer-out`), add `-DARC_7Z_DIR="C:/Program Files/7-Zip"` to the
first `cmake` command (it needs `7-Zip-License.txt` next to `7z.dll` to include that license, as the release
build does). Add `-DARC_GITHUB_REPO=owner/name` to switch on the update check; local builds have none.

### Test
```powershell
py tests\smoke.py build\Release\arc-cli.exe build\Release\7z.dll
```

### Command line
```powershell
cd build\Release
.\arc-cli a out.7z C:\data -p --encrypt-names          # AES-256, asks for the password twice
.\arc-cli a out.zip C:\data --split 100m --level maximum
.\arc-cli a out.tar.zst C:\data --threads 8 --low-priority
.\arc-cli l some.rar
.\arc-cli t some.7z
.\arc-cli x some.rar                                   # into .\some\
.\arc-cli x some.zip --here --overwrite rename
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

## Window (ARC.exe)
Keep `7z.dll` next to it. Open with Ctrl+O, by dropping an archive on the window, or `ARC file.zip`.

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
- Temporary copies are removed when ARC closes, so let a large drag-out finish first.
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
- **Right-click menu** (submenu **ARC**): Compress to `<name>.7z` / `.zip`, Add to archive..., and for
  archives Extract Here, Extract to `<name>\`, Extract files..., Test archive. Windows 11 shows it under
  **Show more options** (or Shift+right-click). The setup can ungroup it, hide the icon or hide single actions.
- Compressing from the menu never overwrites: a second archive becomes `name (2).7z`.
- **File types:** `.7z .zip .rar .tar .gz .tgz .bz2 .tbz2 .xz .txz .zst .tzst .iso .cab .001` (`.iso` and `.001` only
  if you tick them). All of them show the same violet zipped-crate icon.
- Turn either on or off in **Settings > Explorer integration**.
- Windows does not let a program make itself the default. If a type still opens elsewhere (usual for
  `.zip`, or if you once chose another app), pick ARC in Settings > Apps > Default apps. The ARC icon
  appears on the types that open with arc.
- After an update, Explorer may keep using the old menu until you sign out and in again.

## Rename
F2 or right-click > Rename, in `.7z`, `.zip` and `.tar`. Nothing is recompressed, but the archive is
rewritten, so a large one takes a moment. From the command line: `arc-cli r archive.7z docs/old.txt new.txt`.

## Dragging out of an encrypted archive
ARC asks for the password before the drag, then you drag again. While a drag is extracting, Windows
holds the mouse, so cancel with **Esc**.

## Not yet
SFX builder, Windows 11's top-level menu (needs a signed package).
The toolbar cannot be reached with the Tab key.
The Windows file and folder pickers are drawn by Windows.
