"""Compile the PCB firmware UI and simulator into an offline index.html."""
import hashlib
from datetime import datetime, timezone
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
FIRMWARE = HERE.parent / "prog_PCB_ESP_IDF" / "main"
SOURCES = ("ui.c", "store.c", "sensors.c", "protocol.c", "assets.h", "font.h", "beacon.h")


def build():
    if not shutil.which("emcc"):
        raise SystemExit("Emscripten's emcc must be on PATH to build the simulator.")
    material = "".join(
        hashlib.sha256(path.read_bytes()).hexdigest()
        for path in sorted(FIRMWARE.iterdir())
        if path.suffix in {".c", ".h"} and path.name != "migration_data.h"
    )
    digest = hashlib.sha256(material.encode("ascii")).hexdigest()[:12]
    timestamp = datetime.now(timezone.utc).strftime("%Y-%m-%d %H:%M")
    with TemporaryDirectory(prefix="lifebeacon-html-") as folder:
        stage = Path(folder)
        for name in SOURCES:
            shutil.copyfile(FIRMWARE / name, stage / name)
        shutil.copyfile(HERE / "simulator.c", stage / "simulator.c")
        shutil.copytree(HERE / "shim", stage / "shim")
        subprocess.run([
            "emcc", "simulator.c", "store.c", "protocol.c", "-Ishim", "-std=gnu11",
            "-O2", "-Wall", "-Wextra", "-Werror", f'-DLB_HASH="{digest}"',
            f'-DLB_BUILD_UTC="{timestamp}"', '-DLB_LANGUAGE="C / WebAssembly"',
            "--no-entry", "-sSINGLE_FILE=1", "-sENVIRONMENT=web", "-sMODULARIZE=1",
            "-sEXPORT_NAME=createBeacon", "-sFILESYSTEM=0",
            "-sEXPORTED_RUNTIME_METHODS=UTF8ToString", "-o", "runtime.js",
        ], cwd=stage, check=True)
        runtime = (stage / "runtime.js").read_text(encoding="utf-8")
        runtime = "\n".join(line.rstrip() for line in runtime.splitlines())
        template = (HERE / "page.html").read_text(encoding="utf-8")
        client = (HERE / "client.js").read_text(encoding="utf-8")
        html = template.replace("@@WASM@@", runtime.replace("</script", r"<\/script"))
        html = html.replace("@@CLIENT@@", client)
    output = HERE / "index.html"
    temporary = output.with_suffix(".html.tmp")
    temporary.write_text(html, encoding="utf-8")
    temporary.replace(output)
    print(f"{output} ({output.stat().st_size:,} bytes, firmware source {digest})")


if __name__ == "__main__":
    build()
