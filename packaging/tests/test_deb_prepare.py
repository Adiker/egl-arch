"""Exercise the PKGBUILD prepare step without executing the launcher."""
import io
import os
from pathlib import Path
import subprocess
import tarfile
import tempfile
import unittest


PKGBUILD = Path(__file__).resolve().parents[1] / "arch" / "PKGBUILD"
VERSION = "0.132.0+g6db2b82"


class DebPrepareTests(unittest.TestCase):
    def prepare(self, control, launcher, control_path="./control"):
        with tempfile.TemporaryDirectory() as temp:
            work = Path(temp)
            (work / "egl-arch/proton-gui").mkdir(parents=True)
            cargo = work / "cargo"
            cargo.write_text("#!/bin/sh\nexit 0\n")
            cargo.chmod(0o755)
            (work / "debian-binary").write_text("2.0\n")

            for archive, path, data in (
                ("control.tar.xz", control_path, control.encode()),
                ("data.tar.xz", "./usr/bin/EpicGamesLauncher", launcher),
            ):
                with tarfile.open(work / archive, "w:xz") as tar:
                    entry = tarfile.TarInfo(path)
                    entry.size = len(data)
                    tar.addfile(entry, io.BytesIO(data))
            deb = f"EpicGamesLauncher-{VERSION}-x86_64.deb"
            subprocess.run(
                ["ar", "rcs", deb, "debian-binary", "control.tar.xz", "data.tar.xz"],
                cwd=work, check=True,
            )
            return subprocess.run(
                ["bash", "-eo", "pipefail", "-c",
                 'CARCH=x86_64; source "$1"; pkgver=0.132.0; '
                 '_epic_gitrev=6db2b82; srcdir=$PWD; prepare', "bash", str(PKGBUILD)],
                cwd=work, env={**os.environ, "PATH": f"{work}:{os.environ['PATH']}"},
                text=True, capture_output=True,
            )

    def test_accepts_split_and_contiguous_launcher_strings(self):
        for name, payload in (
            ("./control", b"EpicGamesLauncher/\0" + VERSION.encode()),
            ("control", b"EpicGamesLauncher/" + VERSION.encode()),
        ):
            with self.subTest(name=name):
                result = self.prepare(f"Version: {VERSION}\n", payload, name)
                self.assertEqual(result.returncode, 0, result.stderr)

    def test_rejects_missing_mismatched_and_duplicate_versions(self):
        for control in ("Package: example\n", "Version: 0.132.0+g6db2b821\n",
                        f"Version: {VERSION}\nVersion: {VERSION}\n"):
            with self.subTest(control=control):
                result = self.prepare(control, VERSION.encode())
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("Expected exactly one DEB Version field", result.stderr)

    def test_rejects_incorrect_launcher_even_with_matching_metadata(self):
        result = self.prepare(f"Version: {VERSION}\n", b"0.131.0+g4f9ec1e")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Expected launcher version", result.stderr)
