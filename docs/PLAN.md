# Plan

1. **Engine + CLI** (done, see README)
2. **Main window** (done): virtual list, breadcrumbs, search, dark/light, drag and drop
3. **Dialogs** (done): add, extract, password, progress, test, info, comments, Defender scan
4. **Explorer integration and installer** (done): rename, classic context menu, associations, installer (now ARC's own setup, `src/setup`)
5. Later: Windows 11 top-level menu, SFX builder

## Phase 4 requirements
- Per-user classic context menu under `HKCU\Software\Classes` (no signing needed). Windows 11 modern menu later.
- One ProgID per extension (`Arc.zip`, `Arc.rar`, `Arc.7z`, `Arc.tar`, `Arc.gz`, `Arc.bz2`, `Arc.xz`,
  `Arc.zst`, `Arc.iso`, `Arc.cab`), each with its own `DefaultIcon`.
- Multi-resolution `.ico` (16, 24, 32, 48, 64, 256 px): app logo plus a format badge.
  Badges are dropped at 16 px if they are unreadable.
- Register under `OpenWithProgids` and `RegisteredApplications`, so the app appears in Default apps.
- Call `SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr)` after register and unregister.
- **Windows limit:** an app cannot make itself the default silently. The user picks it once in
  Settings > Apps > Default apps, and the custom icon applies to the types they picked.
- Uninstall removes only the keys the app created.
