# arc (working name): Phase 1, archive engine

A C++20 engine over `7z.dll` and `libzstd`, with a command-line tool for testing it. No UI yet.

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

## Not in Phase 1
Add/delete/rename inside an existing archive, comments, SHA-256 report, Defender scan (Phase 3).
