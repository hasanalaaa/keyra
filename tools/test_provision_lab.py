"""Use disposable identities only. No network or device access."""
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from cryptography import x509
from cryptography.hazmat.primitives import hashes
from provision_lab import prepare


class LabTest(unittest.TestCase):
    def test_unique_and_private(self):
        with TemporaryDirectory() as tmp:
            a, b = Path(tmp) / "a", Path(tmp) / "b"
            prepare(a)
            prepare(b)
            for path in (a, b):
                self.assertEqual(path.stat().st_mode & 0o077, 0)
                self.assertEqual({f.name for f in path.iterdir()}, {
                    "identity.bin", "device.crt", "setup.txt", "android.txt"})
                for f in path.iterdir():
                    self.assertEqual(f.stat().st_mode & 0o077, 0)
                self.assertEqual((path / "identity.bin").stat().st_size, 24 * 1024)
                self.assertEqual(len((path / "setup.txt").read_text().strip()), 32)
                cert = x509.load_pem_x509_certificate((path / "device.crt").read_bytes())
                self.assertFalse(cert.extensions.get_extension_for_class(x509.BasicConstraints).value.ca)
                hosts = cert.extensions.get_extension_for_class(x509.SubjectAlternativeName).value
                self.assertEqual({str(h.value) for h in hosts}, {"keyra.local", "192.168.4.1"})
                expected = "https://keyra.local/#sha256=" + cert.fingerprint(hashes.SHA256()).hex()
                self.assertEqual((path / "android.txt").read_text().strip(), expected)
            for name in ("setup.txt", "device.crt", "identity.bin"):
                self.assertTrue((a / name).read_bytes() != (b / name).read_bytes())
            with self.assertRaises(FileExistsError):
                prepare(a)

    def test_refuse_repository(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / ".git").touch()
            with self.assertRaises(ValueError):
                prepare(root / "identity")
            self.assertFalse((root / "identity").exists())


if __name__ == "__main__":
    unittest.main()
