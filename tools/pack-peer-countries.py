# +----------------------------------------------------------------+
# | EN  Packs DB-IP country ranges and public-domain country flags. |
# | UK  Пакує діапазони країн DB-IP і прапори з суспільного надбання. |
# +----------------------------------------------------------------+
from base64 import b64decode
import csv
import gzip
import io
from ipaddress import ip_address
from pathlib import Path
import re
import struct
import sys
import json
import subprocess
from zipfile import ZipFile

from PIL import Image


def country_data(source, output):
    tables = {4: [], 6: []}
    with gzip.open(source, "rt", encoding="ascii", newline="") as stream:
        for first, last, code in csv.reader(stream):
            start, end = ip_address(first), ip_address(last)
            assert start.version == end.version and start <= end
            if re.fullmatch("[A-Z]{2}", code):
                tables[start.version].append((start.packed, end.packed, code.encode("ascii")))
    with output.open("wb") as stream:
        stream.write(struct.pack("<4sII", b"OTC1", len(tables[4]), len(tables[6])))
        for table in tables.values():
            previous = b""
            for start, end, code in sorted(table):
                assert start > previous
                stream.write(start + end + code)
                previous = end


def country_flags(source, output, renderer):
    vectors = {}
    with ZipFile(source) as archive:
        for name in archive.namelist():
            match = re.fullmatch(r"[^/]+/svg/([a-z]{2})\.svg", name)
            if match:
                vectors[match[1].upper()] = archive.read(name).decode("utf-8")
    javascript = """
const { Resvg } = require(process.argv[1]);
const vectors = JSON.parse(require("fs").readFileSync(0, "utf8"));
const flags = Object.fromEntries(Object.entries(vectors).map(([code, svg]) => [
    code, new Resvg(svg, {fitTo: {mode: "width", value: 88}}).render().asPng().toString("base64")
]));
process.stdout.write(JSON.stringify(flags));
"""
    rendered = subprocess.run(["node", "-e", javascript, str(renderer.resolve())],
                              input=json.dumps(vectors), capture_output=True, text=True, check=True)
    flags = {}
    for code, data in json.loads(rendered.stdout).items():
        with Image.open(io.BytesIO(b64decode(data))) as image:
            flag = image.convert("RGBA")
        flag.thumbnail((22, 14), Image.Resampling.LANCZOS)
        flags[code] = flag
    assert len(flags) >= 240
    strip = Image.new("RGB", (24 * len(flags), 16), (255, 0, 255))
    for index, code in enumerate(sorted(flags)):
        flag = flags[code]
        strip.paste(flag, (24 * index + (24 - flag.width) // 2, (16 - flag.height) // 2), flag)
    strip.save(output / "flags.bmp")
    (output / "flags.txt").write_text("\n".join(sorted(flags)) + "\n", encoding="ascii")


if __name__ == "__main__":
    ranges, flags, output, renderer = map(Path, sys.argv[1:])
    output.mkdir(parents=True, exist_ok=True)
    country_data(ranges, output / "countries.bin")
    country_flags(flags, output, renderer)
