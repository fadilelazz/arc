# ARC

A fast, free, open-source archive manager for **Windows 10 and 11 (x64)**.

No ads, no evaluation popups, no Desktop or Start Menu shortcuts, and no background service — ARC stays out of your way and works right from your files.

## Download

**[Download Latest Release (`ARC-Setup.exe`)](https://github.com/skrs3/arc/releases/latest)**

> **Note:** Releases are currently unsigned, so Windows SmartScreen may show *"Windows protected your PC"*. Click **More info → Run anyway** to install. Free code signing via **SignPath Foundation** is planned.

## Install

1. Run **`ARC-<version>-setup.exe`** (no administrator rights needed).
2. Choose your install folder and click **Install**.
3. Pick your file types and Explorer right-click menu options, then click **Finish**.

To modify settings later, open any archive and click **Settings** — or go to **Windows Settings → Apps → Installed apps** to modify or uninstall ARC cleanly.

## Features

- **Modern, lightweight interface** with automatic Dark & Light mode following Windows.
- **Right-click menu in Windows Explorer** with customizable actions (`Extract Here`, `Extract to folder\`, `Extract files...`, `Test archive`, `Compress to .7z/.zip`, `Add to archive...`).
- **One clean, recognizable icon** for all archive files in Explorer.
- **Strong security:** AES-256 encryption (with encrypted file names in `.7z`), safe extraction protection, and built-in **Microsoft Defender** scan.
- **Drag & drop** in both directions (add files in, extract files out).
- **In-archive editing:** browse, search, test, view, rename (`F2`), and delete inside `.7z`, `.zip`, and `.tar`.
- **Silent updates:** checks once a day quietly and notifies you only when a new version is ready (can be turned off during setup or in Settings).

## Supported Formats

| Format | Create | Extract |
| :--- | :---: | :---: |
| **7z, ZIP** | Yes | Yes |
| **TAR, .tar.gz, .tar.xz, .tar.zst** | Yes | Yes |
| **GZ, XZ, ZST** | Yes | Yes |
| **RAR (RAR4 & RAR5)** | No | Yes |
| **BZ2, .tar.bz2** | No | Yes |
| **ISO, CAB, .001 split sets** | No | Yes |

## Keyboard Shortcuts

| Key | Action |
| :--- | :--- |
| `Ctrl+O` / `Ctrl+W` | Open / close archive |
| `Ctrl+F` | Search inside archive |
| `Enter` / Double-click | Open folder or view file |
| `Backspace` | Up one folder |
| `F2` | Rename inside archive |
| `Del` | Delete from archive |
| `Ctrl+A` | Select all |

## Credits & License

ARC's own code is released under the **[MIT License](LICENSE)**. It uses:
- **7-Zip** (`7z.dll`) by Igor Pavlov — LGPL/BSD with the unRAR restriction (ARC only reads RAR and never creates it).
- **Zstandard** (`libzstd`) — BSD license.

For security reports or Defender false positives, see **[SECURITY.md](SECURITY.md)**. For privacy details, see **[PRIVACY.md](PRIVACY.md)**.
