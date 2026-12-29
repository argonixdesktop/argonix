"""Finder helper. Run with isolated Python and an absolute archive path."""
from pathlib import Path
import shutil
import subprocess
import sys
import zipfile


def extract(source):
    if not zipfile.is_zipfile(source):
        raise ValueError("Invalid ZIP archive")
    stem = source.stem if source.stem not in (".", "..") else "Archive"
    number = 1
    while True:
        destination = source.with_name(stem if number == 1 else f"{stem} {number}")
        try:
            destination.mkdir(mode=0o700)
            break
        except FileExistsError:
            number += 1
    try:
        # Keep libarchive's traversal and symlink protections. Never overwrite.
        subprocess.run(["/usr/bin/bsdtar", "-xkf", str(source.absolute()),
                        "--no-same-owner", "--no-same-permissions",
                        "--no-acls", "--no-xattrs", "--no-fflags"],
                       cwd=destination, stdin=subprocess.DEVNULL, check=True)
    except BaseException:
        shutil.rmtree(destination)
        raise
    return destination


if __name__ == "__main__":
    extract(Path(sys.argv[1]))
    sys.stdout.buffer.write(b"1")
