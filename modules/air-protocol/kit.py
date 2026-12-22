"""Create or resolve a version-independent, product-specific local EAP4 kit."""
import argparse
import os
from pathlib import Path
import re
import secrets
import stat


def resolve(base, product, kit, create=False):
    if (product not in ("ea3", "eaair") or len(kit) > 32
            or not re.fullmatch(product + r"_mk[1-9][0-9]*", kit)):
        raise ValueError(f"Invalid kit ID for {product}: expected {product}_mk1, {product}_mk2, ...")
    folder = base / product / kit
    header = folder / "eap4_root.h"
    if folder.resolve() != folder.absolute():
        raise ValueError("Kit directory must not use symlinks")
    if create:
        folder.mkdir(mode=0o700, parents=True, exist_ok=True)
        fd = os.open(header, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        with os.fdopen(fd, "w") as stream:
            stream.write(f'#define EAP4_ROOT_HEX "{secrets.token_hex(16)}"\n')
    info = header.lstat()
    if not stat.S_ISREG(info.st_mode) or info.st_mode & 0o077 or info.st_uid != os.getuid():
        raise ValueError("Expected a private regular kit header")
    if not re.fullmatch(rb'#define EAP4_ROOT_HEX "[0-9a-f]{32}"\n', header.read_bytes()):
        raise ValueError("Invalid kit header")
    return header


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("product", choices=["ea3", "eaair"])
    parser.add_argument("kit")
    parser.add_argument("--create", action="store_true", help="create once, never replace")
    args = parser.parse_args()
    try:
        path = resolve(Path(__file__).resolve().parents[3] / ".local/eap4",
                       args.product, args.kit, args.create)
    except (ValueError, OSError) as exc:
        parser.error(str(exc))
    print(path)
