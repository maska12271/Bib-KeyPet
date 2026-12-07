"""What the panel and the Android app take their updates from (GitHub Pages serves docs/):
   docs/firmware/firmware.js  the firmware, every part of it, from firmware/build
   docs/latest.json           the newest versions, small: the app asks this first
Build first (idf.py -C firmware build), then:
   python tools/publish.py          the firmware
   python tools/publish.py --app-only   the APK alone, the firmware left as published
   python tools/publish.py --app    and the built APK as the newest app: it prints the command that puts it into a
                                    GitHub release; run that, then commit and push (the app sees docs/latest.json)
What is new in each version is written in tools/notes.json (the app and the panel show it): {"ru", "en", "et"} lines
(old versions: Russian only, a plain list); the current version must have all three.
The app updates itself only from an APK signed with the same key as the one installed (this computer's debug key)."""
import base64
import hashlib
import json
import os
import re
import shutil
import sys
import time

REPO = "maska12271/Bib-KeyPet"
APK = "app/build/app/outputs/flutter-apk/app-release.apk"


def notes(kind, version):
    """[{version, new: [Russian lines, all older apps read], en, et}], newest first, from tools/notes.json."""
    all_notes = json.loads(read("tools/notes.json"))[kind]
    if not isinstance(all_notes.get(version), dict) or not all(all_notes[version].get(k) for k in ("ru", "en", "et")):
        sys.exit(f"tools/notes.json: write what is new in {kind} {version} in ru, en and et")
    newest_first = sorted(all_notes, key=lambda v: [int(x) for x in v.split(".")], reverse=True)
    return [{"version": v, "new": n["ru"], "en": n["en"], "et": n["et"]} if isinstance(n, dict) else {"version": v, "new": n}
            for v in newest_first for n in [all_notes[v]]]


def read(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


def main():
    os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
    app_only = "--app-only" in sys.argv
    build = "firmware/build"
    if not app_only:
        args = read(os.path.join(build, "flash_args")).split()
        parts = [{"address": int(a, 16), "file": f} for a, f in zip(args[6::2], args[7::2])]  # after the --flash_* pairs
        for p in parts:
            with open(os.path.join(build, p.pop("file")), "rb") as f:
                p["data"] = base64.b64encode(f.read()).decode()
        version = re.search(r'PROJECT_VER "([^"]+)"', read("firmware/CMakeLists.txt")).group(1)
        info = {"version": version, "built": time.strftime("%Y-%m-%d"), "notes": notes("firmware", version), "parts": parts}
        with open("docs/firmware/firmware.js", "w", newline="\n") as f:
            f.write("/* Bib's firmware for the panel: made by tools/publish.py, do not edit */\nwindow.BIB_FIRMWARE = ")
            json.dump(info, f)
            f.write(";\n")
        print("firmware", version)

    latest = json.loads(read("docs/latest.json")) if os.path.exists("docs/latest.json") else {}
    if not app_only:
        latest["firmware"] = {"version": version, "notes": info["notes"]}
    if "--app" in sys.argv or app_only:
        name, code = re.search(r"^version:\s*([\d.]+)\+(\d+)", read("app/pubspec.yaml"), re.M).groups()
        with open(APK, "rb") as f:
            sha = hashlib.sha256(f.read()).hexdigest()
        os.makedirs("backup/release", exist_ok=True)
        shutil.copyfile(APK, "backup/release/bib.apk")
        latest["app"] = {"version": name, "code": int(code), "sha256": sha, "notes": notes("app", name),
                         "url": f"https://github.com/{REPO}/releases/download/app-{name}/bib.apk"}
        print("app", name, f"(build {code})")
        print(f'gh release create app-{name} backup/release/bib.apk --repo {REPO} --target main '
              f'--title "Приложение «Биб» {name}" --notes "Приложение для Android {name}"')
    with open("docs/latest.json", "w", encoding="utf-8", newline="\n") as f:
        json.dump(latest, f, indent=1, ensure_ascii=False)
        f.write("\n")


if __name__ == "__main__":
    main()
