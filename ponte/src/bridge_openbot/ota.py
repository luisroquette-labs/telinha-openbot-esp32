"""Firmware images staged for the Desk to fetch (GET /fw/<sha256>.bin, bearer auth)."""
import hashlib
import json
import re
import shutil
import struct
from pathlib import Path

APP_DESC_MAGIC = 0xABCD5432
SHA_RE = re.compile(r"^[0-9a-f]{64}$")


def image_version(data: bytes) -> str:
    """Version string from the image's esp_app_desc_t (right after the first segment header)."""
    if len(data) < 0x50 or data[0] != 0xE9:
        raise ValueError("not an ESP-IDF app image")
    magic, _ = struct.unpack_from("<II", data, 0x20)
    if magic != APP_DESC_MAGIC:
        raise ValueError("app description not found")
    return data[0x30:0x50].split(b"\0", 1)[0].decode()


def stage(image: Path, data_dir: Path) -> dict:
    data = Path(image).read_bytes()
    meta = {"version": image_version(data), "sha256": hashlib.sha256(data).hexdigest()}
    fw = Path(data_dir) / "fw"
    fw.mkdir(parents=True, exist_ok=True)
    for old in fw.glob("*.bin"):
        old.unlink()
    shutil.copyfile(image, fw / f"{meta['sha256']}.bin")
    (fw / "fw.json").write_text(json.dumps(meta))
    return meta


def staged(data_dir: Path) -> dict | None:
    try:
        meta = json.loads((Path(data_dir) / "fw" / "fw.json").read_text())
    except (OSError, ValueError):
        return None
    return meta if (Path(data_dir) / "fw" / f"{meta.get('sha256')}.bin").exists() else None


def image_path(data_dir: Path, name: str) -> Path | None:
    """Only <64 hex>.bin inside fw/ — never a path the request made up."""
    sha = name.removesuffix(".bin")
    if not name.endswith(".bin") or not SHA_RE.match(sha):
        return None
    p = Path(data_dir) / "fw" / name
    return p if p.is_file() else None
