from pathlib import Path
import subprocess
import sys
import tempfile

from PIL import Image, ImageOps


def main():
    output_dir = Path(sys.argv[1]).resolve()
    output_dir.mkdir(parents=True, exist_ok=True)
    svg = Path(__file__).resolve().parent.parent / "coastal-rolling.svg"
    chrome = "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"
    with tempfile.TemporaryDirectory() as temporary:
        temporary = Path(temporary)
        demo = temporary / "demo.svg"
        demo.write_text(svg.read_text().replace("Updated just now", "DEMO · sample data"))
        rendered = temporary / "rendered.png"
        subprocess.run([
            chrome, "--headless", "--disable-gpu", "--hide-scrollbars",
            "--force-device-scale-factor=1", "--window-size=792,272",
            f"--user-data-dir={temporary / 'chrome'}",
            f"--screenshot={rendered}", demo.as_uri(),
        ], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        image = Image.open(rendered).convert("L")
        if image.size != (792, 272):
            raise ValueError(f"Unexpected render size: {image.size}")
        mono = image.point(lambda pixel: 255 if pixel >= 128 else 0).convert("1")
        mono.save(output_dir / "dashboard.png")
        packed = ImageOps.invert(mono.convert("L")).convert("1").tobytes()
        if len(packed) != 792 * 272 // 8:
            raise ValueError("Incorrect bitmap length")
        rows = [", ".join(f"0x{byte:02x}" for byte in packed[offset:offset + 16])
                for offset in range(0, len(packed), 16)]
        (output_dir / "dashboard_bitmap.h").write_text(
            "#pragma once\n#include <stdint.h>\n"
            "static const uint8_t dashboard_bitmap[] = {\n    "
            + ",\n    ".join(rows) + "\n};\n"
        )


if __name__ == "__main__":
    main()
