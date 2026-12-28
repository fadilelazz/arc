#!/usr/bin/env python3
"""End-to-end tests of the arc CLI. Usage: python smoke.py <arc[.exe]> [path to 7z.dll / 7z.so]"""
import filecmp, hashlib, os, random, shutil, subprocess, sys, tarfile, tempfile, zipfile
from pathlib import Path

ARC = str(Path(sys.argv[1]).resolve())
LIB = ["--lib", str(Path(sys.argv[2]).resolve())] if len(sys.argv) > 2 else []
failures = []


def arc(*args, stdin=""):
    r = subprocess.run([ARC, *map(str, args), *LIB], input=stdin.encode(), capture_output=True, timeout=300)
    return r.returncode, (r.stdout + r.stderr).decode("utf-8", "replace")


def check(name, cond, detail=""):
    print(("PASS " if cond else "FAIL ") + name)
    if not cond:
        failures.append(name)
        print(detail[-600:])


def same(a: Path, b: Path):
    c = filecmp.dircmp(a, b)
    if c.left_only or c.right_only:
        return False
    _, bad, err = filecmp.cmpfiles(a, b, c.common_files, shallow=False)
    return not bad and not err and all(same(a / d, b / d) for d in c.common_dirs)


root = Path(tempfile.mkdtemp(prefix="arctest-"))
src = root / "data"
(src / "sub" / "empty").mkdir(parents=True)
(src / "hello.txt").write_text("hello archive\n" * 500)
(src / "sub" / "random.bin").write_bytes(random.Random(1).randbytes(700_000))
(src / "sub" / "ünïcode – ملف.txt").write_text("unicode", encoding="utf-8")
(src / "zero.dat").write_bytes(b"")


def roundtrip(label, archive, extra=(), pw=()):
    rc, out = arc("a", archive, src, *extra, *pw)
    check(f"{label}: create", rc == 0, out)
    first = Path(str(archive) + ".001") if "--split" in extra else archive
    rc, out = arc("t", first, *pw)
    check(f"{label}: test", rc == 0, out)
    dest = root / ("x-" + label)
    rc, out = arc("x", first, "-o", dest, *pw)
    check(f"{label}: extract matches", rc == 0 and same(src, dest / "data"), out)


for ext in ["7z", "zip", "tar", "tar.gz", "tar.xz", "tar.zst", "tgz"]:
    roundtrip(ext.replace(".", "-"), root / f"a.{ext}" if ext != "tgz" else root / "b.tgz")

for level in ["store", "fastest", "maximum", "ultra"]:
    roundtrip("7z-" + level, root / f"{level}.7z", ["--level", level])

pw = ["-pS3cret päss"]
roundtrip("7z-aes", root / "enc.7z", pw=pw)
roundtrip("7z-aes-names", root / "encn.7z", ["--encrypt-names"], pw)
roundtrip("zip-aes", root / "enc.zip", pw=["-pS3cret pass"])
rc, out = arc("a", root / "uni.zip", src, *pw)
check("non-ASCII ZIP password refused clearly", rc == 2 and "ASCII" in out, out)
roundtrip("7z-split", root / "split.7z", ["--split", "100k"])
roundtrip("7z-split-aes", root / "splite.7z", ["--split", "100k", "--encrypt-names"], pw)
roundtrip("zip-split", root / "split.zip", ["--split", "100k"])
check("split volume sizes", all(p.stat().st_size <= 102400 for p in root.glob("split.7z.*")))

for name in ["enc.7z", "encn.7z", "enc.zip"]:
    dest = root / ("wrong-" + name)
    rc, out = arc("x", root / name, "-o", dest, "-pnope")
    left = [p for p in dest.rglob("*") if p.is_file()] if dest.exists() else []
    check(f"wrong password rejected, nothing written ({name})", rc == 2 and "wrong password" in out and not left, out)
    rc, out = arc("x", root / name, "-o", root / ("retry-" + name), stdin="bad\n" + ("S3cret pass" if name == "enc.zip" else "S3cret päss") + "\n")
    check(f"retry after wrong password ({name})", rc == 0, out)

rc, out = arc("l", root / "encn.7z", "-pnope")
check("encrypted names are hidden", rc == 2 and "hello.txt" not in out, out)

# Plain .gz / .xz / .zst of one file
for ext in ["gz", "xz", "zst"]:
    out_file = root / f"hello.txt.{ext}"
    rc, out = arc("a", out_file, src / "hello.txt")
    rc2, out2 = arc("x", out_file, "-o", root / ("one-" + ext))
    got = list((root / ("one-" + ext)).glob("*"))
    check(f"single-file {ext}", rc == 0 and rc2 == 0 and len(got) == 1 and filecmp.cmp(got[0], src / "hello.txt", False), out + out2)

# Hostile paths
evil = root / "evil.zip"
with zipfile.ZipFile(evil, "w") as z:
    z.writestr("../escape.txt", "x")
    z.writestr("a/../../escape2.txt", "x")
    z.writestr("/abs/escape3.txt", "x")
    z.writestr("con.txt", "device")
    z.writestr("ok.txt", "fine")
dest = root / "evil-out" / "inner"
rc, out = arc("x", evil, "-o", dest)
check("zip-slip blocked", not list(root.rglob("escape.txt")) and not list(root.rglob("escape2.txt"))
      and not Path("/abs/escape3.txt").exists() and (dest / "ok.txt").exists() and (dest / "_con.txt").exists(), out)

if os.name != "nt":
    link_tar = root / "link.tar"
    with tarfile.open(link_tar, "w") as t:
        i = tarfile.TarInfo("lnk")
        i.type, i.linkname = tarfile.SYMTYPE, "/etc"
        t.addfile(i)
        t.add(src / "hello.txt", "lnk/pwned.txt")
    dest = root / "link-out"
    rc, out = arc("x", link_tar, "-o", dest)
    check("symlink entry not created", not (dest / "lnk").is_symlink() and not Path("/etc/pwned.txt").exists(), out)

# Overwrite policies
d = root / "ow"
arc("x", root / "a.zip", "-o", d)
(d / "data" / "hello.txt").write_text("mine")
arc("x", root / "a.zip", "-o", d, "--overwrite", "skip")
check("overwrite skip", (d / "data" / "hello.txt").read_text() == "mine")
arc("x", root / "a.zip", "-o", d, "--overwrite", "rename")
check("overwrite rename", (d / "data" / "hello (2).txt").exists() and (d / "data" / "hello.txt").read_text() == "mine")
arc("x", root / "a.zip", "-o", d, "--overwrite", "all")
check("overwrite all", filecmp.cmp(d / "data" / "hello.txt", src / "hello.txt", False))
check("no temp files left", not list(root.rglob(".arc-*")) and not list(root.rglob("*.arc-*")))

# Never overwrite an archive; delete-after
rc, out = arc("a", root / "a.7z", src)
check("existing archive not overwritten", rc == 2, out)
copy = root / "del" / "data"
shutil.copytree(src, copy)
rc, out = arc("a", root / "del.7z", copy, "--delete-after", "--encrypt-names", "-pk")
check("delete after verified archive", rc == 0 and not copy.exists(), out)
rc, out = arc("x", root / "del.7z", "-o", root / "del-x", "-pk")
check("deleted data is recoverable", same(src, root / "del-x" / "data"), out)

# Editing existing archives
extra = root / "extra.txt"
extra.write_text("added later\n" * 100)
for label, name, make, pw2 in [("7z", "ed.7z", [], []), ("zip", "ed.zip", [], []), ("tar", "ed.tar", [], []),
                               ("7z-aes", "ede.7z", ["--encrypt-names"], ["-pk"]), ("zip-aes", "ede.zip", [], ["-pk"])]:
    a = root / name
    arc("a", a, src, *make, *pw2)
    rc, out = arc("u", a, extra, "-o", "data/sub", *pw2)
    rc2, out2 = arc("x", a, "-o", root / ("u-" + name), *pw2)
    got = root / ("u-" + name) / "data" / "sub" / "extra.txt"
    check(f"edit {label}: add", rc == 0 and rc2 == 0 and got.exists() and filecmp.cmp(got, extra, False), out + out2)
    rc, out = arc("d", a, "data/sub/extra.txt", "data/hello.txt", *pw2)
    rc2, out2 = arc("x", a, "-o", root / ("d-" + name), *pw2)
    base = root / ("d-" + name) / "data"
    check(f"edit {label}: delete", rc == 0 and rc2 == 0 and not (base / "hello.txt").exists()
          and not (base / "sub" / "extra.txt").exists() and filecmp.cmp(base / "sub" / "random.bin", src / "sub" / "random.bin", False), out + out2)
    if pw2:
        rc, out = arc("l", a, "-pwrong")
        rc3, out3 = arc("u", a, extra, "-pwrong")
        check(f"edit {label}: wrong password refused", rc3 == 2, out3)
        if make:
            check(f"edit {label}: names stay encrypted", rc == 2 and "random.bin" not in out, out)
rc, out = arc("u", root / "a.tar.gz", extra)
check("wrapped archive is not editable", rc == 2, out)

# Rename inside an archive: nothing is recompressed, content stays identical
big = src / "sub" / "random.bin"
for label, ext, make_pw, pw2 in [("7z", "7z", [], []), ("zip", "zip", [], []), ("tar", "tar", [], []),
                                 ("7z encrypted", "7z", ["-ps3cret", "--encrypt-names"], ["-ps3cret"]),
                                 ("zip encrypted", "zip", ["-ps3cret"], ["-ps3cret"])]:
    a = root / f"ren-{label.replace(' ', '-')}.{ext}"
    arc("a", a, src, *make_pw)
    rc, out = arc("r", a, "data/hello.txt", "hallo wörld.txt", *pw2)
    rc2, out2 = arc("r", a, "data/sub", "moved", *pw2)
    d = root / f"ren-x-{a.stem}"
    rc3, out3 = arc("x", a, "-o", d, *pw2)
    check(f"rename ({label})", rc == 0 and rc2 == 0 and rc3 == 0
          and filecmp.cmp(d / "data" / "hallo wörld.txt", src / "hello.txt", False)
          and filecmp.cmp(d / "data" / "moved" / "random.bin", big, False)
          and not (d / "data" / "hello.txt").exists() and not (d / "data" / "sub").exists(), out + out2 + out3)
    rc4, out4 = arc("t", a, *pw2)
    check(f"renamed archive tests clean ({label})", rc4 == 0, out4)
    before = a.read_bytes()
    bad = [arc("r", a, "data/moved", name, *pw2)[0] for name in ("a/b", "..", "con", "x.", "HALLO WÖRLD.TXT")]
    check(f"bad or taken names refused ({label})", bad == [2] * 5 and a.read_bytes() == before, str(bad))
    if pw2:
        rc5, out5 = arc("r", a, "data/moved", "other", "-pwrong")
        check(f"rename with wrong password refused ({label})", rc5 == 2 and a.read_bytes() == before, out5)
        if "--encrypt-names" in make_pw:
            rc6, out6 = arc("l", a, "-pwrong")
            check(f"names stay encrypted after rename ({label})", rc6 == 2 and "random.bin" not in out6, out6)

# SHA-256 and comments
rc, out = arc("sum", src / "sub" / "random.bin")
check("sha256 of a file", hashlib.sha256((src / "sub" / "random.bin").read_bytes()).hexdigest() in out, out)
for name, pw2 in [("a.7z", []), ("a.zip", []), ("encn.7z", pw), ("a.tar.gz", [])]:
    rc, out = arc("t", root / name, "--sha256", *pw2)
    ok = all(hashlib.sha256(f.read_bytes()).hexdigest() in out for f in src.rglob("*") if f.is_file())
    check(f"per-file sha256 ({name})", rc == 0 and ok, out)
note = "Release notes: héllo ✓"
rc, out = arc("a", root / "c.zip", src, "--comment", note)
rc2, out2 = arc("l", root / "c.zip")
with zipfile.ZipFile(root / "c.zip") as z:
    stored = z.comment.decode("utf-8")
    intact = z.testzip() is None
check("zip comment written and read", rc == 0 and stored == note and intact and note in out2, out + out2)
arc("u", root / "c.zip", extra)
with zipfile.ZipFile(root / "c.zip") as z:
    check("zip comment survives editing", z.comment.decode("utf-8") == note and z.testzip() is None, repr(z.comment))
rc, out = arc("a", root / "c.7z", src, "--comment", "x")
check("7z comment refused", rc == 2 and not (root / "c.7z").exists(), out)

# Damaged archive must fail
bad = bytearray((root / "a.zip").read_bytes())
bad[len(bad) // 2] ^= 0xFF
(root / "bad.zip").write_bytes(bad)
rc, out = arc("t", root / "bad.zip")
check("corruption detected", rc != 0, out)

shutil.rmtree(root, ignore_errors=True)
print(f"\n{len(failures)} failure(s)")
sys.exit(1 if failures else 0)
