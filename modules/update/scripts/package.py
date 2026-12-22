"""Build the application-only updater index from the actual UF2 payloads."""
import hashlib
import json
import re
from pathlib import Path

TARGETS = {
    "EA3": {"EA3_ea3_left.uf2": "00030101", "EA3_ea3_right.uf2": "00030201",
            "EA3-ESP32S3-screen_tinyuf2.uf2": "00030302"},
    "EAair": {"EAair_left.uf2": "01010101", "EAair_right.uf2": "01010201",
              "EAair_dongle.uf2": "01010301"},
}


def index(directory: Path, model: str, core: str):
    images = []
    for name, target in TARGETS[model].items():
        data = (directory / name).read_bytes()
        payload = b"".join(data[i+32:i+32+int.from_bytes(data[i+16:i+20], "little")]
                           for i in range(0, len(data), 512))
        matches = re.findall(rb"EAU1:[0-9A-F]{8}:[A-Z0-9]{3}:[NE]:v\d+\.\d+\.\d+:[0-9a-f]{16}\0", payload)
        if len(matches) != 1:
            raise ValueError(f"Missing or ambiguous application identity: {name}")
        _, actual, board, lineage, version, build = matches[0][:-1].decode().split(":")
        if actual != target:
            raise ValueError(f"Unexpected target {actual} in {name}")
        images.append(dict(file=name, target=target, board=board, lineage=lineage,
                           version=version, build=build, sha256=hashlib.sha256(data).hexdigest()))
    if len({i["version"] for i in images}) != 1:
        raise ValueError("Mixed firmware versions")
    manifest = dict(schema=1, model=model, core=core, images=images)
    (directory / "firmware.json").write_text(json.dumps(manifest, indent=2) + "\n")
