# Security

## Reporting a vulnerability
Please report it privately: open the repository's **Security** tab and choose **Report a vulnerability**.
If that button is missing, open an [issue](../../issues) that only asks for a private contact, without details.
Include the ARC version, your Windows version and the steps to reproduce. Attach a sample archive only if it
contains nothing private.

Only the latest release receives security fixes.

## Ordinary bugs
Open an [issue](../../issues).

## Microsoft Defender or SmartScreen false positives
- **SmartScreen** ("Windows protected your PC") is expected while the builds are unsigned. Check the file
  against `SHA256SUMS.txt` as described in the [README](README.md#verify-your-download).
- **A Defender detection** is different. Do not override it on trust. Open an [issue](../../issues) with the
  file name, its SHA-256, the detection name and the Defender definitions version. You can also submit the
  file to Microsoft at https://www.microsoft.com/en-us/wdsi/filesubmission.

## For reviewers
- Releases are built from tagged source by [GitHub Actions](.github/workflows/build.yml).
- ARC installs per user, never asks for administrator rights, and has no service, driver or scheduled task.
- The only network use is the update check described in [PRIVACY.md](PRIVACY.md). An update runs only after
  you press **Update now** and the download matches its SHA-256 checksum.
- `uninstall.exe` removes itself with a short hidden `cmd` command after it exits, because a running program
  cannot delete its own file.
