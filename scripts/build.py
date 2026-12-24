"""Build one product in an isolated Docker west workspace."""
import argparse
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess as sp
import sys
import tempfile

root = Path.cwd()
modules = Path(__file__).resolve().parents[1] / "modules"
cache = root / "build/deps"
image = "zmkfirmware/zmk-build-arm@sha256:edb1c953438c6f720ddb79c3762f3972013b7fbbaf4fff3592fc869983e7afc5"
sdk = "/opt/zephyr-sdk-0.16.9"
xtensa = "xtensa-espressif_esp32s3_zephyr-elf"
user = f"{os.getuid()}:{os.getgid()}"
port = root / "ports/esp32s3"


def run(*args, **kw):
    sp.run(args, check=True, **kw)


def checkout(path, repo, revision):
    if not path.exists():
        path.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=path.parent) as tmp:
            dest = Path(tmp) / "src"
            run("git", "init", "-q", dest)
            run("git", "-C", dest, "fetch", "-q", "--depth=1",
                f"https://github.com/{repo}.git", revision)
            run("git", "-C", dest, "checkout", "-q", "--detach", revision)
            dest.rename(path)
    git = ["git", "-C", path]
    if (sp.check_output(git + ["rev-parse", "HEAD"], text=True).strip() != revision
            or sp.check_output(git + ["status", "--porcelain"])):
        sys.exit(f"Unexpected dependency state: remove {path} and rebuild")


def dependencies(ws, air):
    lock = json.loads(Path(__file__).with_name("deps.json").read_text())
    core = re.search(r"name: zmk\s+url: \S+\s+revision: ([a-f0-9]{40})",
                     (root / "config/west.yml").read_text())[1]
    checkout(cache / "zmk", "c1od25/zmk", core)
    # Keep the pinned checkout pristine and retain Git metadata for Nordic's version check.
    fork = ws / "fork"
    run("git", "-c", "advice.detachedHead=false", "clone", "-q", "--no-local", cache / "zmk", fork)
    run("git", "apply", Path(__file__).with_name("zmk-build.patch"), cwd=fork)
    projects = []
    for name, (repo, sha) in lock.items():
        if name in ({"modules/hal/espressif"} if air else {"esb", "nrf", "nrfxlib"}):
            continue
        checkout(cache / name, repo, sha)
        if name == "zephyr" or name.startswith("modules/"):
            project = dict(name=repo.split("/")[-1], path=name, revision=sha,
                           url=f"https://github.com/{repo}")
            if name == "zephyr":
                project["west-commands"] = "scripts/west-commands.yml"
            projects.append(project)
    for folder in (".west", "modules", "nrfxlib", "zephyr"):
        (ws / folder).mkdir()
    (ws / ".west/config").write_text("[manifest]\npath = config\n[zephyr]\nbase = zephyr\n")
    (ws / "config").mkdir()
    (ws / "config/west.yml").write_text(json.dumps({"manifest": {"projects": projects}}))
    if not air:
        # Only the EA3 halves use the PCA GPIO expander. Patch a private copy.
        driver = Path("drivers/gpio/gpio_pca_series.c")
        (ws / driver.parent).mkdir(parents=True)
        shutil.copy2(cache / "zephyr" / driver, ws / driver)
        run("git", "apply", Path(__file__).with_name("zephyr-pca.patch"), cwd=ws,
            env={**os.environ, "GIT_CEILING_DIRECTORIES": str(ws.parent)})
    if air:
        nrf = ws / "nrf"
        # NCS generates ncs_commit.h from the checkout and its Git index.
        run("git", "-c", "advice.detachedHead=false", "clone", "-q", "--no-local", cache / "nrf", nrf)
        for name in ("subsys/esb", "include/esb.h"):
            src = cache / "esb" / name
            if src.is_dir():
                shutil.copytree(src, nrf / name, dirs_exist_ok=True)
            else:
                shutil.copy2(src, nrf / name)
        run(sys.executable, modules / "esb/scripts/native_esb_compat.py", nrf)
        run("git", "apply", modules / "esb/patches/nordic-esb-close.patch", cwd=nrf,
            env={**os.environ, "GIT_CEILING_DIRECTORIES": str(ws)})


def esp_tools(ws, mounts):
    sys.path.insert(0, str(port / "scripts"))
    import prepare_usb_patch as patch
    patches = port / "patches"
    (ws / "zephyr").rmdir()
    patch.prepare(cache / "zephyr", ws / "zephyr", patches)
    patch.prepare_tinyuf2(cache / "zephyr", ws / "zephyr", patches)
    hal = patch.prepare_hal(cache / "modules/hal/espressif", ws / "hal", patches)
    for name in hal["files"]:
        mounts["/ws/modules/hal/espressif/" + name] = ws / "hal" / name
    tools = cache / "tools"
    if not tools.exists():
        with tempfile.TemporaryDirectory(dir=cache) as tmp:
            src = Path(tmp) / "tools"
            src.mkdir()
            archive = cache / "xtensa.tar.xz"
            if not archive.exists():
                url = "https://github.com/zephyrproject-rtos/sdk-ng/releases/download/v0.16.9/"
                run("curl", "-fL", "--retry", "3", url + f"toolchain_linux-x86_64_{xtensa}.tar.xz",
                    "-o", Path(tmp) / "sdk")
                (Path(tmp) / "sdk").rename(archive)
            if hashlib.sha256(archive.read_bytes()).hexdigest() != "7fa37436cd44dc0d3abf9c662779880d853c2836ba7001a65c44cb64ac3d7d19":
                sys.exit(f"Invalid SDK digest: remove {archive}")
            run("tar", "-xJf", archive, "-C", src)
            run("uv", "pip", "install", "--python-version", "3.12", "--target", src / "python",
                "-r", port / "docs/esptool-requirements.txt")
            src.rename(tools)
    mounts[sdk + "/" + xtensa] = tools / xtensa
    mounts["/espdeps"] = tools / "python"


def build(ws, air, side, key, output):
    dongle = side == "dongle"
    esp = dongle and not air
    mounts = {"/ws": ws, "/ws/modules": cache / "modules", "/fork": ws / "fork",
              "/repo": root, "/module": modules / ("esb" if air else "rf24"),
              "/eap4-key/eap4_root.h": key, "/behaviors": modules / "studio-behaviors"}
    if not esp:
        mounts["/ws/zephyr"] = cache / "zephyr"
    extras = ["/repo", "/wireless", "/trimode", "/behaviors", "/update", "/air-protocol"]
    for name in ["wireless", "trimode", "update", "air-protocol"]:
        mounts["/" + name] = modules / name
    opts = []
    args = []
    board = "nice_nano@2//zmk"
    flags = ["EA_NATIVE_WIRELESS", "ERGOASTRA_EAP4_UNIFIED", "ERGOASTRA_UPDATE",
             "ZMK_USB", "LAB_RF24_KEYMAP_SYNC", "LAB_RF24_WIRELESS_SETTINGS", "LAB_RF24_KEYMAP_RESET"]
    flags += (["ZMK_STUDIO", "ZMK_STUDIO_EXTERNAL_USB_TRANSPORT", "ZMK_STUDIO_TRANSPORT_CDC"]
              if dongle else ["ZMK_BLE", "ZMK_SPLIT_DUAL_ROLE"])
    if air:
        mounts["/ws/nrfxlib"] = cache / "nrfxlib"
        extras += ["/ws/nrf", "/ws/nrfxlib"]
        shield = "ergoastra_eaair_" + side
        conf = ["/repo/config/common.conf"]
        flags += ["ESB", "LAB_RF24_NATIVE_ESB"]
        args += ["-DFIRMWARE_VERSION=v0.5.4", "-DCONFIG_MBEDTLS_HEAP_SIZE=8192"]
        if dongle:
            mounts["/lab-tools"] = cache / "EA3"
            opts = ["-S", "studio-rpc-usb-uart"]
            args += ["-DCMAKE_PROJECT_zmk_INCLUDE=/repo/scripts/studio-version.cmake",
                     "-DCONFIG_LAB_RF24_RX_STACK_SIZE=4096"]
        else:
            conf.append("/repo/config/half.conf")
        conf += ["/air-protocol/eap4.conf", "/air-protocol/unified.conf", "/wireless/native.conf"]
    else:
        mounts.update({"/aux": modules / "split-aux",
                       "/screen": root / "modules/dongle-screen", "/lab-policy": root})
        extras += ["/screen", "/aux"]
        args += ["-DDTS_ROOT=/module", "-DCONFIG_ERGOASTRA_UPDATE=y"]
        if esp:
            esp_tools(ws, mounts)
            extras.append("/lab-policy/studio")
            board = "ea3_esp32s3_n16r8/esp32s3/procpu"
            shield = "dongle_screen ergoastra_ea3_dongle_esp32s3"
            flags += ["ZMK_DISPLAY", "LAB_ESP32S3_TINYUF2", "LAB_ESP32S3_DISPLAY_RUNTIME",
                      "ZMK_USB_HID_ASYNC_QUEUE", "LAB_RF24_NRF24_PRX"]
            cfg = "/repo/ports/esp32s3/config"
            conf = [f"{cfg}/{x}.conf" for x in ("screen", "screen_uf2", "screen_uf2_update")]
            overlays = [f"{cfg}/{x}.overlay" for x in ("screen", "screen_runtime", "tinyuf2")]
            args += ["-DESP_IDF_PATH=/ws/modules/hal/espressif"]
            extras[0] = "/repo/ports/esp32s3"
        else:
            cfg = "/repo/config"
            mounts["/ws/zephyr/drivers/gpio/gpio_pca_series.c"] = ws / "drivers/gpio/gpio_pca_series.c"
            shield = "ergoastra_ea3_" + side
            args += ["-DCONF_FILE=/fork/app/prj.conf;/repo/config/lab-half-common.conf"]
            overlays = [f"/repo/boards/shields/ergoastra_ea3/{shield}.overlay", cfg + "/half-update.overlay"]
            conf = [cfg + "/half-update.conf"]
        args += ["-DEXTRA_DTC_OVERLAY_FILE=" + ";".join(overlays)]
        conf.append("/lab-policy/config/eap4-input.conf")
        if not esp:
            conf.append("/repo/config/eap4-ptx.conf")
        conf += ["/air-protocol/unified.conf", "/wireless/native.conf", "/wireless/ea3.conf"]
    if air:
        cfg = "/repo/config"
    cmd = ["docker", "run", "--rm", "--network=none", "--user", user, "-w", "/ws",
           "-e", "ZEPHYR_BASE=/ws/zephyr", "-e", "ZEPHYR_TOOLCHAIN_VARIANT=zephyr",
           "-e", "ZEPHYR_SDK_INSTALL_DIR=" + sdk, "-e", "XDG_CACHE_HOME=/out/cache"]
    if esp:
        cmd += ["-e", "PYTHONPATH=/espdeps"]
    for target, source in mounts.items():
        cmd += ["-v", f"{source}:{target}:ro"]
    out = output / side
    out.mkdir()
    run(*cmd, "-v", f"{out}:/out", image, "west", "build", "-p", "always", "-s", "/fork/app",
        "-b", board, "-d", "/out/build", *opts, "--", "-DZephyr_DIR=/ws/zephyr/share/zephyr-package/cmake",
        "-DZMK_CONFIG=" + cfg, "-DZMK_EXTRA_MODULES=" + ";".join(extras), "-DSHIELD=" + shield,
        "-DEXTRA_CONF_FILE=" + ";".join(conf), "-DUSER_CACHE_DIR=/out/cache", *args)
    generated = out / "build/zephyr"
    config = (generated / ".config").read_text().splitlines()
    for flag in flags:
        if f"CONFIG_{flag}=y" not in config:
            sys.exit(f"{side}: missing {flag}")
    if "CONFIG_ZMK_SETTINGS_RESET_ON_START=y" in config:
        sys.exit("Unexpected settings reset")
    if esp:
        from tinyuf2 import convert
        convert(ws, generated, out)
    uf2 = generated / "zmk.uf2"
    if not uf2.stat().st_size or uf2.stat().st_size % 512:
        sys.exit(f"{side}: invalid UF2 length")
    shutil.copyfile(uf2, output / (side + ".uf2"))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("product", choices=["ea3", "eaair"])
    parser.add_argument("--init-key", action="store_true")
    parser.add_argument("--kit")
    parser.add_argument("targets", nargs="*")
    args = parser.parse_intermixed_args()
    targets = args.targets or ["left", "right", "dongle"]
    if set(targets) - {"left", "right", "dongle"} or len(set(targets)) != len(targets):
        parser.error("expected unique targets: left right dongle")
    sys.path.insert(0, str(modules / "air-protocol"))
    from kit import resolve
    try:
        key = resolve(Path.home() / ".local/share/ergoastra", args.product,
                      args.kit or args.product + "_mk1", args.init_key)
    except (ValueError, OSError) as exc:
        parser.error(f"{exc}; use --init-key once per new kit")
    if args.init_key:
        print("Created", key)
        return
    cache.mkdir(parents=True, exist_ok=True)
    air = args.product == "eaair"
    with (cache / "lock").open("w") as lock, tempfile.TemporaryDirectory(dir=cache) as tmp:
        fcntl.flock(lock, fcntl.LOCK_EX)
        ws = Path(tmp)
        dependencies(ws, air)
        if air and "dongle" in targets:
            checkout(cache / "EA3", "c1od25/ErgoAstra-EA3", (root / "scripts/ea3.rev").read_text().strip())
        output = Path(tempfile.mkdtemp(prefix="images-", dir=root / "build"))
        for side in targets:
            build(ws, air, side, key, output)
        print("Local UF2 images:", output)


if __name__ == "__main__":
    main()
