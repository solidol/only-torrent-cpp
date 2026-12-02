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
INSTALL_DIRECTORY = "INSTALLFOLDER"
SHORTCUTS = {"StartMenuShortcut": "ProgramMenuFolder", "DesktopShortcut": "DesktopFolder"}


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
            installed_file = node(component, "File", Id=identifier("F", relative), KeyPath="yes", Source=str(entry))
            if relative == Path("otorrent.exe"):
                for shortcut, destination in SHORTCUTS.items():
                    node(installed_file, "Shortcut", Id=shortcut, Directory=destination,
                         Name="Only Torrent", Advertise="yes", WorkingDirectory=INSTALL_DIRECTORY,
                         Icon="OnlyTorrent.exe")
            node(feature, "ComponentRef", Id=key)


def add_installer_ui(product):
    node(product, "Property", Id="WIXUI_INSTALLDIR", Value=INSTALL_DIRECTORY)
    node(product, "Property", Id="ARPNOMODIFY", Value="1")
    node(product, "UIRef", Id="WixUI_Common")
    ui = node(product, "UI", Id="OnlyTorrentInstaller")
    for style, size in (("Normal", "8"), ("Bigger", "12"), ("Title", "9")):
        attributes = {"Bold": "yes"} if style == "Title" else {}
        node(ui, "TextStyle", Id=f"WixUI_Font_{style}", FaceName="Tahoma", Size=size, **attributes)
    node(ui, "Property", Id="DefaultUIFont", Value="WixUI_Font_Normal")
    for dialog in ("DiskCostDlg", "ErrorDlg", "FatalError", "FilesInUse", "MsiRMFilesInUse",
                   "PrepareDlg", "ProgressDlg", "ResumeDlg", "UserExit"):
        node(ui, "DialogRef", Id=dialog)

    # Stock WiX dialogs supply the folder browser and Windows Installer maintenance UI.
    for dialog, control, event, value, order, condition in (
        ("WelcomeDlg", "Next", "NewDialog", "InstallDirDlg", 1, "NOT Installed"),
        ("WelcomeDlg", "Next", "NewDialog", "VerifyReadyDlg", 2, "Installed AND PATCH"),
        ("InstallDirDlg", "Back", "NewDialog", "WelcomeDlg", 1, "1"),
        ("InstallDirDlg", "Next", "SetTargetPath", "[WIXUI_INSTALLDIR]", 1, "1"),
        ("InstallDirDlg", "Next", "DoAction", "WixUIValidatePath", 2, "1"),
        ("InstallDirDlg", "Next", "SpawnDialog", "InvalidDirDlg", 3, 'WIXUI_INSTALLDIR_VALID <> "1"'),
        ("InstallDirDlg", "Next", "NewDialog", "VerifyReadyDlg", 4, 'WIXUI_INSTALLDIR_VALID = "1"'),
        ("InstallDirDlg", "ChangeFolder", "SpawnDialog", "BrowseDlg", 2, "1"),
        ("BrowseDlg", "OK", "DoAction", "WixUIValidatePath", 3, "1"),
        ("BrowseDlg", "OK", "SpawnDialog", "InvalidDirDlg", 4, 'WIXUI_INSTALLDIR_VALID <> "1"'),
        ("VerifyReadyDlg", "Back", "NewDialog", "InstallDirDlg", 1, "NOT Installed"),
        ("VerifyReadyDlg", "Back", "NewDialog", "MaintenanceTypeDlg", 2, "Installed AND NOT PATCH"),
        ("VerifyReadyDlg", "Back", "NewDialog", "WelcomeDlg", 3, "Installed AND PATCH"),
        ("MaintenanceWelcomeDlg", "Next", "NewDialog", "MaintenanceTypeDlg", 1, "1"),
        ("MaintenanceTypeDlg", "RepairButton", "NewDialog", "VerifyReadyDlg", 1, "1"),
        ("MaintenanceTypeDlg", "RemoveButton", "NewDialog", "VerifyReadyDlg", 1, "1"),
        ("MaintenanceTypeDlg", "Back", "NewDialog", "MaintenanceWelcomeDlg", 1, "1"),
        ("ExitDialog", "Finish", "EndDialog", "Return", 999, "1"),
    ):
        node(ui, "Publish", Dialog=dialog, Control=control, Event=event, Value=value, Order=str(order)).text = condition
    node(ui, "Publish", Dialog="InstallDirDlg", Control="ChangeFolder", Property="_BrowseProperty",
         Value="[WIXUI_INSTALLDIR]", Order="1").text = "1"


def remember_install_directory(product, target, feature, upgrade):
    registry_key = r"Software\Only Torrent\Installer"
    previous_directory = node(product, "Property", Id="PREVIOUSINSTALLFOLDER", Secure="yes")
    node(previous_directory, "RegistrySearch", Id="FindInstallFolder", Root="HKLM", Key=registry_key,
         Name="InstallFolder", Type="raw", Win64="yes")
    node(product, "Property", Id=INSTALL_DIRECTORY, Secure="yes")
    node(product, "SetProperty", Id=INSTALL_DIRECTORY, Value="[PREVIOUSINSTALLFOLDER]",
         Before="CostFinalize", Sequence="both").text = f"PREVIOUSINSTALLFOLDER AND NOT {INSTALL_DIRECTORY}"
    # Keep the registry component identity stable when the user changes the installation path.
    component = node(target, "Component", Id="InstallFolderRegistration", Win64="yes",
                     Guid=str(uuid.uuid5(upgrade, "install-folder-registration")))
    node(component, "RegistryValue", Root="HKLM", Key=registry_key, Name="InstallFolder",
         Type="string", Value=f"[{INSTALL_DIRECTORY}]", KeyPath="yes")
    node(feature, "ComponentRef", Id="InstallFolderRegistration")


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
    directory = node(programs, "Directory", Id=INSTALL_DIRECTORY, Name="Only Torrent")
    for destination in SHORTCUTS.values():
        node(target, "Directory", Id=destination)
    feature = node(product, "Feature", Id="Main", Title="Only Torrent", Level="1")
    node(product, "Icon", Id="OnlyTorrent.exe", SourceFile=str(stage / "otorrent.exe"))
    add_installer_ui(product)
    remember_install_directory(product, target, feature, upgrade)
    populate(directory, feature, stage, stage)
    build = Path("build") / f"package-{version}"
    build.mkdir(parents=True, exist_ok=True)
    source, obj = build / "client.wxs", build / "client.wixobj"
    ET.ElementTree(root).write(source, encoding="utf-8", xml_declaration=True)
    subprocess.run([wix / "candle.exe", "-nologo", "-arch", "x64", "-out", obj, source], check=True)
    subprocess.run([wix / "light.exe", "-nologo", "-ext", wix / "WixUIExtension.dll",
                    "-out", installer, obj], check=True)
    decoded = build / "installer-audit.wxs"
    subprocess.run([wix / "dark.exe", "-nologo", "-o", decoded, installer], check=True)
    audit = ET.parse(decoded)
    assert audit.find(f".//{{{NAMESPACE}}}Product").attrib["Version"] == version
    assert audit.find(f".//{{{NAMESPACE}}}Dialog[@Id='InstallDirDlg']") is not None
    installed_shortcuts = {shortcut.attrib["Id"] for shortcut in audit.findall(f".//{{{NAMESPACE}}}Shortcut")}
    assert SHORTCUTS.keys() <= installed_shortcuts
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
