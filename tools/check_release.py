"""Check ESP-IDF's resolved release configuration before signing or uploading."""
import argparse
from pathlib import Path
import re

FIRMWARE = Path(__file__).resolve().parents[1] / "firmware"

# These must survive Kconfig defaults, choice resolution and IDF upgrades.
REQUIRED = {
    "IDF_TARGET": '"esp32s3"',
    "KEYRA_DEV_CDC": "n",
    "TINYUSB_CDC_ENABLED": "n",
    "TINYUSB_HID_COUNT": "2",
    "LOG_DEFAULT_LEVEL_NONE": "y",
    "BOOTLOADER_LOG_LEVEL_NONE": "y",
    "BOOTLOADER_APP_ROLLBACK_ENABLE": "y",
    "SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT": "y",
    "SECURE_SIGNED_ON_UPDATE": "y",
    "SECURE_SIGNED_APPS_RSA_SCHEME": "y",
    "SECURE_BOOT": "n",
    "SECURE_FLASH_ENC_ENABLED": "n",
    "CJSON_NESTING_LIMIT": "16",
    "PARTITION_TABLE_CUSTOM_FILENAME": '"partitions.csv"',
    "ESPTOOLPY_FLASHSIZE_8MB": "y",
    "BT_NIMBLE_SM_SC": "y",
    "BT_NIMBLE_SM_LEGACY": "n",
}


def config(path):
    values = {}
    for line in path.read_text().splitlines():
        if line.startswith("CONFIG_"):
            key, value = line[7:].split("=", 1)
            values[key] = value
        elif match := re.fullmatch(r"# CONFIG_(\w+) is not set", line):
            values[match[1]] = "n"
    return values


def check(board, sdkconfig):
    if not re.fullmatch(r"[a-z0-9]+(-[a-z0-9]+)*", board):
        raise ValueError("invalid board id")
    profile = config(FIRMWARE / "boards" / (board + ".defaults"))
    # The expected id comes from the build job, independently of the file contents.
    expected = {**profile, **REQUIRED, "KEYRA_BOARD_ID": f'"{board}"'}
    actual = config(sdkconfig)
    return [f"{board}: CONFIG_{key} expected {want}, got {actual.get(key, 'missing')}"
            for key, want in expected.items() if actual.get(key) != want]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("board")
    parser.add_argument("sdkconfig", type=Path)
    args = parser.parse_args()
    errors = check(args.board, args.sdkconfig)
    if errors:
        parser.exit(1, "\n".join(errors) + "\n")
    print(f"{args.board}: release configuration OK")
