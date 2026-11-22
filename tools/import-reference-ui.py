# +-------------------------------------------------------------------+
# | EN  Imports Delphi form layouts and verifies Fluent icon assets.  |
# | UK  Імпортує описи форм Delphi й перевіряє ресурси іконок Fluent. |
# +-------------------------------------------------------------------+

import hashlib
import json
import re
import shutil
import struct
import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
REFERENCE = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(r"C:\GIT\Only Torrent")
LANGUAGES = ROOT / "Languages"
LANGUAGES.mkdir(exist_ok=True)
catalogs = {
    locale: json.loads(path.read_text(encoding="utf-8-sig")) if path.exists() else {}
    for locale in ("uk-UA", "en-US")
    for path in [LANGUAGES / f"{locale}.json"]
}
reference = {
    locale: json.loads((REFERENCE / "Languages" / f"{locale}.json").read_text(encoding="utf-8-sig"))
    for locale in catalogs
}
translations = {text: reference["en-US"][key] for key, text in reference["uk-UA"].items()
                if key in reference["en-US"]}
KINDS = """Panel Splitter ToolBar ToolButton StatusBar TreeView PageControl TabSheet
Label PaintBox Memo ListView Button GroupBox ComboBox Edit CheckBox ProgressBar
RadioGroup MainMenu MenuItem PopupMenu""".split()
ANCHORS = ["akLeft", "akTop", "akRight", "akBottom"]
FLAGS = ["Enabled", "Visible", "ReadOnly", "Checked", "Default", "Cancel", "MultiSelect"]


def pascal_text(value):
    parts = re.findall(r"'(?:[^']|'')*'|#\d+", value)
    return "".join(chr(int(part[1:])) if part.startswith("#")
                   else part[1:-1].replace("''", "'") for part in parts)


def wide(value):
    return 'L"' + value.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\r\\n") + '"'


def text_key(key, ukrainian):
    if not ukrainian or ukrainian == "-":
        return wide(ukrainian)
    catalogs["uk-UA"][key] = ukrainian
    lookup = ukrainian.replace("\n", "\r\n")
    catalogs["en-US"][key] = catalogs["en-US"].get(
        key, translations.get(ukrainian, translations.get(lookup, ukrainian)))
    return wide(key)


def header(english, ukrainian):
    rows = [f"EN  {english}", f"UK  {ukrainian}"]
    width = max(map(len, rows))
    border = "// +" + "-" * (width + 2) + "+\n"
    return border + "".join(f"// | {row:<{width}} |\n" for row in rows) + border


def parse(source):
    nodes, stack = [], []
    lines = iter(source.splitlines())
    for raw in lines:
        line = raw.strip()
        declaration = re.fullmatch(r"object (\w+): T(\w+)", line)
        if declaration:
            name, kind = declaration.groups()
            index = -1
            if not stack or (stack[-1] >= 0 and kind in KINDS):
                index = len(nodes)
                nodes.append((name, kind, stack[-1] if stack else -1, {}))
            stack.append(index)
        elif line == "end":
            stack.pop()
        elif " = " in line:
            key, value = line.split(" = ", 1)
            closer = {"<": ">", "{": "}", "(": ")"}.get(value[:1])
            if closer and not value.endswith(closer):
                continuation = []
                depth = 1
                for following in lines:
                    following = following.strip()
                    continuation.append(following)
                    if closer == ">" and following.endswith("<"):
                        depth += 1
                    if following.endswith(closer):
                        depth -= 1
                    if depth == 0:
                        break
                value += "\n" + "\n".join(continuation)
            if stack[-1] >= 0:
                nodes[stack[-1]][3][key] = value
    return nodes


def emit_form(nodes):
    form_name, _, _, form = nodes[0]
    output = []
    items_by_index = {}
    for index, (name, kind, _, props) in enumerate(nodes[1:], 1):
        items = []
        if "Columns" in props or "Panels" in props:
            for item in re.findall(r"\bitem\s+(.*?)\bend", props.get("Columns", props.get("Panels")), re.S):
                caption = re.search(r"^Caption = (.*)$", item, re.M)
                width = re.search(r"^Width = (\d+)$", item, re.M)
                items.append((pascal_text(caption[1]) if caption else "", int(width[1]) if width else 50))
        if "Items.Strings" in props:
            items.extend((pascal_text(value), 0) for value in re.findall(r"'(?:[^']|'')*'", props["Items.Strings"]))
        if name == "ListViewTrackers":
            items = [("Адреса трекера", 350), ("Локальна адреса", 165), ("Стан", 115),
                     ("Наступне звернення", 145), ("Помилка / примітка", 290)]
        if name == "ListViewTorrents":
            items[0] = ("Черга", 50)
        if form_name == "FormAddTorrent" and name in ("ListViewFiles", "ListViewOrder"):
            widths = (500, 110, 75) if name == "ListViewFiles" else (50, 490, 105, 115)
            items = [(text, width) for (text, _), width in zip(items, widths)]
        if name == "ListViewTasks":
            items = [(text, width) for (text, _), width in zip(items, (245, 290, 275))]
        if items:
            items_by_index[index] = items
            output.append(f"constexpr Item {form_name}{name}[] = {{")
            output.extend(f"    {{{text_key(f'form.{form_name}.{name}.item.{index}', text)}, {width}}},"
                          for index, (text, width) in enumerate(items))
            output.append("};")

    output.append(f"constexpr Node {form_name}Nodes[] = {{")
    for index, (name, kind, parent, props) in enumerate(nodes[1:], 1):
        flags = 0
        for bit, key in enumerate(FLAGS):
            if props.get(key, "True" if bit < 2 else "False") == "True":
                flags |= 1 << bit
        for bit, enabled in enumerate([
            props.get("Style") == "csDropDownList", props.get("Style") == "tbsSeparator",
            props.get("BorderStyle") == "bsNone", props.get("ScrollBars") == "ssVertical",
            "fsBold" in props.get("Font.Style", ""), props.get("NumbersOnly") == "True",
            props.get("TabVisible") == "False",
        ], len(FLAGS)):
            if enabled:
                flags |= 1 << bit
        anchors = sum(1 << bit for bit, anchor in enumerate(ANCHORS)
                      if anchor in props.get("Anchors", "[akLeft, akTop]"))
        geometry = ", ".join(props.get(key, "-1" if key in ("Width", "Height") else "0")
                             for key in ("Left", "Top", "Width", "Height"))
        icon = props.get("ImageIndex", pascal_text(props.get("ImageName", ""))[4:] or "-1")
        text = pascal_text(props.get("Caption", props.get("Text", props.get("Lines.Strings", ""))))
        if name == "MemoInfo":
            text = "Виберіть торрент, щоб переглянути відомості."
        if name == "MemoAbout":
            text = catalogs["uk-UA"].get("form.FormAbout.MemoAbout.text", about)
        item_source = f"{form_name}{name}, {len(items_by_index[index])}" if index in items_by_index else "nullptr, 0"
        hint = pascal_text(props.get("TextHint", props.get("Hint", "")))
        key = f"form.{form_name}.{name}"
        output.append(f"    {{Kind::{kind}, {parent - 1}, {wide(name)}, {text_key(key + '.text', text)}, "
                      f"{{{geometry}}}, Align::{props.get('Align', 'alNone')[2:]}, {anchors}, {flags}, "
                      f"{icon}, {props.get('ItemIndex', '-1')}, {props.get('ShortCut', '0')}, "
                      f"{item_source}, {text_key(key + '.hint', hint)}}},")
    output.append("};")
    dimensions = ", ".join(form.get(key, default) for key, default in
                           [("ClientWidth", "640"), ("ClientHeight", "480"),
                            ("Constraints.MinWidth", "0"), ("Constraints.MinHeight", "0")])
    resizable = str(form.get("BorderStyle") != "bsDialog").lower()
    output.append(f"constexpr Form {form_name}{{{text_key(f'form.{form_name}.title', pascal_text(form['Caption']))}, {dimensions}, "
                  f"{resizable}, {form_name}Nodes, std::size({form_name}Nodes)}};")
    return "\n".join(output)


def import_icons(main_source):
    fluent = REFERENCE / "resources/icons/fluent"
    generated = json.loads((fluent / "generated.json").read_text(encoding="utf-8"))
    assets = {icon["index"]: icon["asset"] for icon in generated["icons"]}
    folder = ROOT / "resources" / "icons"
    folder.mkdir(exist_ok=True)
    resources = [header("Declares Fluent UI icons and the Only Torrent application mark.",
                        "Оголошує іконки Fluent UI і фірмовий знак Only Torrent.").rstrip()]
    for name, blocks in re.findall(r"Name = '((?:light|dark)-\d+)'\s+SourceImages = <(.*?)>",
                                    main_source, re.S):
        files = [bytes.fromhex(block) for block in re.findall(r"Image.Data = \{([^}]+)\}", blocks)]
        palette, index_text = name.split("-")
        index = int(index_text)
        offset = 6 + 16 * len(files)
        directory = bytearray(struct.pack("<HHH", 0, 1, len(files)))
        for png in files:
            width, height = struct.unpack_from(">II", png, 16)
            key = f"png/{palette}/{index:02d}-{assets[index]}-{width}.png"
            if hashlib.sha256(png).hexdigest() != generated["files"].get(key):
                raise ValueError(f"Unverified Fluent icon: {key}")
            directory.extend(struct.pack("<BBBBHHII", width, height, 0, 0, 1, 32, len(png), offset))
            offset += len(png)
        (folder / f"{name}.ico").write_bytes(directory + b"".join(files))
        resources.append(f'{(200 if palette == "light" else 300) + index} ICON "icons/{name}.ico"')
    shutil.copyfile(REFERENCE / "resources/otorrent.ico", folder / "otorrent.ico")
    shutil.copyfile(fluent / "LICENSE", folder / "FLUENT-LICENSE.txt")
    shutil.copyfile(fluent / "manifest.json", folder / "fluent-source.json")
    resources.append('100 ICON "icons/otorrent.ico"')
    (ROOT / "resources/Icons.rc").write_text("\n".join(resources) + "\n", encoding="utf-8")


description = (REFERENCE / "ABOUT.md").read_text(encoding="utf-8-sig")
ukrainian = re.search(r"(?ms)^Версія:.*\Z", description)
about = (ukrainian[0] if ukrainian else description).strip()
about = re.sub(r"(?m)^Версія:.*$", "Версія: {version}", about)
forms = []
for source in sorted((REFERENCE / "src/ui").glob("Ot.*Form.dfm")):
    contents = source.read_text(encoding="utf-8-sig")
    forms.append(emit_form(parse(contents)))
    if source.name == "Ot.MainForm.dfm":
        import_icons(contents)
(ROOT / "src/ui/ReferenceForms.inc").write_text(
    header("Stores reference form layouts generated by import-reference-ui.py.",
           "Містить описи форм еталона, згенеровані import-reference-ui.py.") + "\n"
    + "\n\n".join(forms) + "\n", encoding="utf-8")
for locale, catalog in catalogs.items():
    (LANGUAGES / f"{locale}.json").write_text(
        json.dumps(catalog, ensure_ascii=False, indent=2, sort_keys=True) + "\n", encoding="utf-8")
