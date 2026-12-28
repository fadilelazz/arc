![ARC — Fast. Modern. Open Source.](assets/arc-banner.png)

<div align="center">

**A fast, free, open-source archive manager for Windows.**

[Download Latest Release](https://github.com/skrs3/arc/releases/latest) · [Report a Bug](https://github.com/skrs3/arc/issues) · [View Source](https://github.com/skrs3/arc)

![Windows 10/11](https://img.shields.io/badge/Windows-10%20%7C%2011-0078D6?style=flat-square&logo=windows)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?style=flat-square&logo=cplusplus)
![License](https://img.shields.io/badge/License-MIT-00b894?style=flat-square)
![Free](https://img.shields.io/badge/Price-Free-00b894?style=flat-square)

**No ads. No evaluation popups. No unnecessary background services.**

</div>

---

## Overview

ARC is a modern Windows archive manager built around a native C++20 engine powered by `7z.dll` and `libzstd`.

Designed to stay out of your way, ARC integrates directly into Windows Explorer and provides a clean desktop interface alongside a dedicated command-line tool.

- No administrator rights required for installation.
- No Desktop or Start Menu shortcuts.
- No background service.
- No ads or evaluation nags.

## Download

<div align="center">

### Get ARC for Windows

**[Download Latest Release →](https://github.com/skrs3/arc/releases/latest)**

<sub>Windows 10 / 11 · x64 · Free and Open Source</sub>

</div>

> [!WARNING]
> Current releases are unsigned. Windows SmartScreen may display "Windows protected your PC". Click **More info → Run anyway** to proceed with installation.
>
> Free code signing through [SignPath Foundation](https://signpath.org/) is planned.

## Installation

1. Download `ARC-<version>-setup.exe` from the [latest release](https://github.com/skrs3/arc/releases/latest).
2. Run the installer. No administrator rights are required.
3. Choose your installation directory and click **Install**.
4. Select your preferred file associations and Windows Explorer context-menu options.
5. Click **Finish**.

**Managing ARC**

To change settings later, open any archive and select **Settings**.

You can also modify or uninstall ARC through:

`Windows Settings → Apps → Installed apps → ARC`

## Features

| Feature | Description |
|:--|:--|
| **Native Interface** | Lightweight Win32 interface with automatic Windows Dark and Light mode. |
| **Explorer Integration** | Customizable right-click actions directly inside Windows Explorer. |
| **Archive Icons** | One consistent, recognizable icon for supported archive files. |
| **Encryption** | AES-256 encryption, including encrypted filenames in 7z archives. |
| **Safe Extraction** | Built-in protection against unsafe extraction paths. |
| **Defender Scan** | Integrated Microsoft Defender scanning. |
| **Drag & Drop** | Add files to archives and extract files using drag and drop. |
| **Archive Editing** | Browse, search, test, view, rename and delete archive contents. |
| **Silent Updates** | Checks once daily and notifies you when an update is available. Optional during setup or in Settings. |

### Windows Explorer Integration

Available context-menu actions:

- Open archive
- Extract Here
- Extract to Folder
- Extract Files...
- Test Archive
- Compress to `.7z` / `.zip`
- Add to Archive...

### In-Archive Editing

Work directly with archive contents without manually extracting everything first.

- Browse folders and files.
- Search archive contents.
- Test archive integrity.
- View files.
- Rename entries using `F2`.
- Delete entries using `Del`.

Supported for `.7z`, `.zip` and `.tar`.

## Supported Formats

| Format | Create | Extract |
|:--|:---:|:---:|
| **7z** | ✓ | ✓ |
| **ZIP** | ✓ | ✓ |
| **TAR** | ✓ | ✓ |
| **TAR.GZ / TAR.XZ / TAR.ZST** | ✓ | ✓ |
| **GZ / XZ / ZST** | ✓ | ✓ |
| **RAR4 / RAR5** | — | ✓ |
| **BZ2 / TAR.BZ2** | — | ✓ |
| **ISO / CAB** | — | ✓ |
| **.001 Split Archives** | — | ✓ |

## Keyboard Shortcuts

| Shortcut | Action |
|:--|:--|
| `Ctrl + O` | Open Archive |
| `Ctrl + W` | Close Archive |
| `Ctrl + F` | Search Inside Archive |
| `Enter` / Double-click | Open Folder or View File |
| `Backspace` | Go Up One Folder |
| `F2` | Rename Entry |
| `Del` | Delete Entry |
| `Ctrl + A` | Select All |

## Technology

ARC is built with:

- **C++20** — Core engine and application logic.
- **7-Zip SDK (`7z.dll`)** — Archive format support.
- **Zstandard (`libzstd`)** — Zstandard compression.
- **Win32 API** — Native Windows desktop interface.
- **Windows Shell Extension** — Explorer context-menu integration.

### Project Components

| Component | Description |
|:--|:--|
| `ARC.exe` | Windows desktop application. |
| `arcshell.dll` | Windows Explorer integration. |
| `arc-cli.exe` | Command-line interface. |

## Build From Source

ARC is open source. You can inspect, build and modify its code.

See the repository's build instructions for dependencies, configuration and compilation steps.

## Credits & Licensing

ARC's original code is released under the **[MIT License](LICENSE)**.

Third-party components:

- **[7-Zip](https://www.7-zip.org/)** by Igor Pavlov — LGPL/BSD licensing with the unRAR restriction. ARC supports RAR extraction only and does not create RAR archives.
- **[Zstandard](https://github.com/facebook/zstd)** by Meta — BSD license.

See the respective third-party license notices for full terms.

## Security & Privacy

- [Security Policy](SECURITY.md)
- [Privacy Policy](PRIVACY.md)

For security vulnerabilities, please follow the responsible disclosure instructions in `SECURITY.md`.

---

<div align="center">

**ARC**

*Build. Compress. Explore.*

Free software, built to stay out of your way.

**Made with C++20 by [skrs3](https://github.com/skrs3)**

[GitHub Repository](https://github.com/skrs3/arc) · [Latest Release](https://github.com/skrs3/arc/releases/latest)

</div>
