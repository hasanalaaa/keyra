"""Exercise release verification and signer loss on throwaway, non-bootable data."""
from pathlib import Path
import subprocess
import sys
import tempfile


def drill():
    with tempfile.TemporaryDirectory(prefix="keyra-drill-") as directory:
        root = Path(directory)
        payload = b"Keyra signing exercise - not firmware".ljust(4096, b"\0")
        (root / "fixture").write_bytes(payload)

        def esp(*args, expect_success=True):
            result = subprocess.run([sys.executable, "-m", "espsecure", *args],
                                    cwd=root, capture_output=True, text=True)
            if (result.returncode == 0) != expect_success:
                raise RuntimeError(f"Unexpected result for {args[0]}: {result.stdout} {result.stderr}")

        for label in ("first", "replacement"):
            esp("generate-signing-key", "--version", "2", "--scheme", "rsa3072", label + ".pem")
            esp("extract-public-key", "--version", "2", "--keyfile", label + ".pem", label + ".pub")
            esp("sign-data", "--version", "2", "--keyfile", label + ".pem",
                "--output", label + ".signed", "fixture")
            (root / (label + ".pem")).unlink()
            esp("verify-signature", "--version", "2", "--keyfile", label + ".pub", label + ".signed")
        # The old public verifier must still trust its old fixture after loss of
        # the private material. It must not accept a replacement signer on its own.
        esp("verify-signature", "--version", "2", "--keyfile", "first.pub", "first.signed")
        esp("verify-signature", "--version", "2", "--keyfile", "first.pub",
            "replacement.signed", expect_success=False)
        print("Two disposable signatures verified. Original trust did not accept a new signer.")


if __name__ == "__main__":
    drill()
