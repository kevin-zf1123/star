"""Assemble a locally signed arm64 test APK from the matching SDK and STAR build."""
import os
from pathlib import Path
import secrets
import shutil
import subprocess
import tempfile
import zipfile

from dependencies import ROOT, SOURCES, run


def sign(sdk, apk, signer, output):
    # The test identity stays in the ignored per-target build directory. The
    # key and password are never arguments, assets, logs or repository files.
    key = sdk.build / "signing"
    key.mkdir(mode=0o700, exist_ok=True)
    password = key / "password"
    store = key / "test.p12"
    if not store.exists():
        if not password.exists():
            with password.open("x", encoding="ascii") as file:
                file.write(secrets.token_hex(24) + "\n")
            password.chmod(0o600)
        run("keytool", "-genkeypair", "-keystore", store, "-storetype", "PKCS12",
            "-storepass:file", password, "-alias", "star-test", "-dname", "CN=STAR local test",
            "-keyalg", "RSA", "-keysize", "3072", "-validity", "3650")
        store.chmod(0o600)
    run(signer, "sign", "--ks", store, "--ks-pass", "file:" + str(password),
        "--ks-key-alias", "star-test", "--out", output, apk)
    run(signer, "verify", "--verbose", output)


def assemble(sdk, version):
    home = os.environ.get("ANDROID_HOME") or os.environ.get("ANDROID_SDK_ROOT")
    if not home:
        raise ValueError("Set ANDROID_HOME to the Android SDK with platform 36 and build-tools 36.0.0")
    tools = Path(home) / "build-tools/36.0.0"
    android = Path(home) / "platforms/android-36/android.jar"
    sdl_jar = sdk.prefix / "share/java/SDL3" / ("SDL3-" + SOURCES["sdl"]["version"] + ".jar")
    host, = (sdk.ndk / "toolchains/llvm/prebuilt").glob("*/bin/llvm-strip*")
    aapt = tools / "aapt2"
    apksigner = tools / ("apksigner.bat" if os.name == "nt" else "apksigner")
    build = sdk.build / "app"
    major, minor, patch = map(int, version.split("."))
    code = major * 1000000 + minor * 1000 + patch
    artifacts = sdk.build / "artifacts"
    artifacts.mkdir(exist_ok=True)
    out = artifacts / f"STAR-{version}-android-arm64.apk"
    with tempfile.TemporaryDirectory(dir=sdk.build) as temp:
        base = Path(temp)
        classes = base / "classes"
        classes.mkdir()
        java = ROOT / "tools/android"
        run("javac", "--release", "11", "-encoding", "UTF-8", "-classpath",
            os.pathsep.join(map(str, [android, sdl_jar])), "-d", classes, java / "StarActivity.java",
            sdk.prefix / "share/spiderUI/android/org/spiderui/TextRenderer.java")
        dex = base / "dex"
        dex.mkdir()
        run("java", "-cp", tools / "lib/d8.jar", "com.android.tools.r8.D8", "--min-api", "29", "--lib",
            android, "--output", dex, sdl_jar, *sorted(classes.rglob("*.class")))
        resources = base / "res/drawable-nodpi"
        resources.mkdir(parents=True)
        run("rsvg-convert", "-w", "192", "-h", "192", "-o", resources / "star.png",
            ROOT / "resources/studio/AppIcon.svg")
        run(aapt, "compile", "--dir", resources.parent, "-o", base / "resources.zip")
        assets = base / "assets"
        shutil.copytree(build / "locales", assets / "locales")
        notices = assets / "LICENSE"
        shutil.copytree(sdk.notices, notices)
        for filename in ("STAR.txt", "spiderUI.txt", "PhotoSpider.txt"):
            shutil.copyfile(build / filename, notices / filename)
        shutil.copyfile(ROOT / "src/studio/extensions/hover_picker/LICENSE.txt", notices / "HoverPlanePicker.txt")
        apk = base / "app.apk"
        run(aapt, "link", "-I", android, "--manifest", java / "AndroidManifest.xml", "--version-code",
            str(code), "--version-name", version, "-A", assets, "-o", apk, base / "resources.zip")
        with zipfile.ZipFile(apk, "a") as output:
            output.write(dex / "classes.dex", "classes.dex", compress_type=zipfile.ZIP_DEFLATED)
            for library in (build / "libmain.so", sdk.prefix / "lib/libSDL3.so"):
                stripped = base / library.name
                run(host, "--strip-unneeded", "-o", stripped, library)
                # The manifest requests extraction. Compress the native payload
                # in transit and let Android install the aligned ELF files.
                output.write(stripped, "lib/arm64-v8a/" + library.name,
                             compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
        aligned = base / "aligned.apk"
        run(tools / "zipalign", "-P", "16", "4", apk, aligned)
        signed = base / "signed.apk"
        sign(sdk, aligned, apksigner, signed)
        run(tools / "zipalign", "-c", "-P", "16", "4", signed)
        metadata = subprocess.check_output([aapt, "dump", "badging", signed], text=True)
        if "name='org.star.animation'" not in metadata or "native-code: 'arm64-v8a'" not in metadata:
            raise ValueError("Unexpected application identifier or target ABI")
        signed.replace(out)
    print(f"Verified {out}", flush=True)
    return out
