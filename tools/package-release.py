# +------------------------------------------------------------------------+
# | EN  Builds and checks ZIP and x64 MSI packages from a staged release. |
# | UK  Збирає і перевіряє ZIP та MSI x64 з підготовленого релізу.        |
# +------------------------------------------------------------------------+
import hashlib
import subprocess
import sys
import uuid
import zipfile
from pathlib import Path
import xml.etree.ElementTree as ET

NAMESPACE = "http://schemas.microsoft.com/wix/2006/wi"
ET.register_namespace("", NAMESPACE)


def node(parent, element, **attributes):
    return ET.SubElement(parent, f"{{{NAMESPACE}}}{element}", attributes)


def identifier(prefix, path):
    return prefix + hashlib.sha256(path.as_posix().encode("utf-8")).hexdigest()[:24]


def populate(directory, feature, stage, folder):
    for entry in sorted(folder.iterdir()):
        relative = entry.relative_to(stage)
        if entry.is_dir():
            child = node(directory, "Directory", Id=identifier("D", relative), Name=entry.name)
            populate(child, feature, stage, entry)
        elif entry.is_file():
            key = identifier("C", relative)
            component = node(directory, "Component", Id=key, Guid="*", Win64="yes")
            node(component, "File", Id=identifier("F", relative), KeyPath="yes", Source=str(entry))
            node(feature, "ComponentRef", Id=key)


def main():
    version, stage_arg, output_arg, wix_arg = sys.argv[1:]
    stage, output, wix = (Path(value).resolve() for value in (stage_arg, output_arg, wix_arg))
    if not (stage / "otorrent.exe").is_file():
        raise RuntimeError("Staged otorrent.exe is missing")
    output.mkdir(parents=True, exist_ok=True)
    base = output / f"Only-Torrent-{version}-Win64"
    archive, installer = Path(str(base) + ".zip"), Path(str(base) + ".msi")
    root = ET.Element(f"{{{NAMESPACE}}}Wix")
    upgrade = uuid.uuid5(uuid.NAMESPACE_URL, "https://github.com/solidol/only-torrent-cpp")
    product = node(root, "Product", Id="*", Name="Only Torrent", Language="1033",
                   Version=version, Manufacturer="Only Torrent", UpgradeCode=str(upgrade))
    node(product, "Package", InstallerVersion="500", Compressed="yes", Platform="x64", InstallScope="perMachine")
    node(product, "MediaTemplate", EmbedCab="yes", CompressionLevel="high")
    node(product, "MajorUpgrade", DowngradeErrorMessage="A newer version of Only Torrent is already installed.")
    target = node(product, "Directory", Id="TARGETDIR", Name="SourceDir")
    programs = node(target, "Directory", Id="ProgramFiles64Folder")
    directory = node(programs, "Directory", Id="INSTALLFOLDER", Name="Only Torrent")
    feature = node(product, "Feature", Id="Main", Title="Only Torrent", Level="1")
    populate(directory, feature, stage, stage)
    build = Path("build") / f"package-{version}"
    build.mkdir(parents=True, exist_ok=True)
    source, obj = build / "client.wxs", build / "client.wixobj"
    ET.ElementTree(root).write(source, encoding="utf-8", xml_declaration=True)
    subprocess.run([wix / "candle.exe", "-nologo", "-arch", "x64", "-out", obj, source], check=True)
    subprocess.run([wix / "light.exe", "-nologo", "-out", installer, obj], check=True)
    decoded = build / "installer-audit.wxs"
    subprocess.run([wix / "dark.exe", "-nologo", "-o", decoded, installer], check=True)
    audit = ET.parse(decoded)
    assert audit.find(f".//{{{NAMESPACE}}}Product").attrib["Version"] == version
    files = sorted(path for path in stage.rglob("*") if path.is_file())
    assert len(audit.findall(f".//{{{NAMESPACE}}}File")) == len(files)
    with zipfile.ZipFile(archive, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as package:
        for path in files:
            package.write(path, path.relative_to(stage).as_posix())
    with zipfile.ZipFile(archive) as package:
        assert package.testzip() is None
        for path in files:
            assert package.read(path.relative_to(stage).as_posix()) == path.read_bytes()
    for package in (archive, installer):
        digest = hashlib.sha256(package.read_bytes()).hexdigest()
        Path(str(package) + ".sha256").write_text(f"{digest}  {package.name}\n", encoding="ascii")
        print(f"{package.name}: {digest}")


if __name__ == "__main__":
    main()
