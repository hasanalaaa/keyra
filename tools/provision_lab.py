#!/usr/bin/env python3
"""Create a per-board identity for an empty lab board. Never opens USB or writes a device."""
import argparse
import csv
import datetime as dt
from ipaddress import ip_address
import os
from pathlib import Path
import secrets
import subprocess
import sys
from tempfile import TemporaryDirectory

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.x509.oid import ExtendedKeyUsageOID, NameOID


def prepare(directory):
    out = Path(directory).resolve()
    if any((p / ".git").exists() for p in (out, *out.parents)):
        raise ValueError("Keep device credentials outside version control")
    # Never merge two boards' materials or replace an earlier identity.
    out.mkdir(mode=0o700)
    key = ec.generate_private_key(ec.SECP256R1())
    name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "keyra.local")])
    now = dt.datetime.now(dt.timezone.utc)
    cert = (x509.CertificateBuilder().subject_name(name).issuer_name(name)
            .public_key(key.public_key()).serial_number(x509.random_serial_number())
            .not_valid_before(now - dt.timedelta(minutes=5))
            .not_valid_after(now + dt.timedelta(days=365))
            .add_extension(x509.BasicConstraints(ca=False, path_length=None), critical=True)
            .add_extension(x509.SubjectAlternativeName([
                x509.DNSName("keyra.local"), x509.IPAddress(ip_address("192.168.4.1"))
            ]), critical=False)
            .add_extension(x509.ExtendedKeyUsage([ExtendedKeyUsageOID.SERVER_AUTH]), critical=False)
            .sign(key, hashes.SHA256()))
    pem = serialization.Encoding.PEM
    leaf = cert.public_bytes(pem)
    private = key.private_bytes(pem, serialization.PrivateFormat.TraditionalOpenSSL,
                                serialization.NoEncryption())
    password = secrets.token_urlsafe(24)
    fingerprint = cert.fingerprint(hashes.SHA256()).hex()
    with TemporaryDirectory(dir=out) as tmp:
        work = Path(tmp)
        with (work / "input.csv").open("x", newline="", encoding="ascii") as stream:
            csv.writer(stream, lineterminator="\n").writerows([
                ("key", "type", "encoding", "value"),
                ("keyra_tls", "namespace", "", ""),
                ("setup", "data", "string", password),
                ("cert", "data", "string", leaf.decode("ascii")),
                ("key", "data", "string", private.decode("ascii")),
            ])
        subprocess.run([sys.executable, "-m", "esp_idf_nvs_partition_gen", "generate",
                        "input.csv", "identity.bin", "0x6000"], cwd=work, check=True,
                       stdout=subprocess.DEVNULL)
        image = (work / "identity.bin").read_bytes()
        if len(image) != 0x6000 or not all(v + b"\0" in image for v in (password.encode(), leaf, private)):
            raise ValueError("NVS generation did not preserve the expected credentials")
    for filename, data in (("identity.bin", image), ("device.crt", leaf),
                           ("setup.txt", (password + "\n").encode()),
                           ("android.txt", f"https://keyra.local/#sha256={fingerprint}\n".encode())):
        with os.fdopen(os.open(out / filename, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600), "wb") as f:
            f.write(data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("new_private_directory")
    prepare(parser.parse_args().new_private_directory)
    print("Created lab materials only. Keep identity.bin and setup.txt private. No device accessed.")
