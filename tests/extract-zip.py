from pathlib import Path
import subprocess
import tempfile
import zipfile

helper = Path(__file__).resolve().parents[1] / "linux/finder/extract-zip.py"


def run(path):
    result = subprocess.run(["/usr/bin/python3", "-I", helper, path], capture_output=True)
    assert result.stdout == (b"1" if result.returncode == 0 else b"")
    return result.returncode


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    source = root / "Jo's $file.ZIP"
    with zipfile.ZipFile(source, "w") as archive:
        archive.writestr("nested/hello.txt", "hello")
    assert run(source) == 0
    first = root / source.stem / "nested/hello.txt"
    assert first.read_text() == "hello"
    first.write_text("keep")
    assert run(source) == 0 and first.read_text() == "keep"
    assert (root / (source.stem + " 2") / "nested/hello.txt").read_text() == "hello"
    bad = root / "bad.zip"
    bad.write_bytes(b"invalid")
    assert run(bad) and not (root / "bad").exists()
    with zipfile.ZipFile(bad, "w") as archive:
        archive.writestr("ordinary", "partial")
        archive.writestr("../escaped", "unsafe")
    assert run(bad) and not (root / "escaped").exists() and not (root / "bad").exists()
