#!/usr/bin/env python3
"""Validate shipped Qt catalogs and optionally compare real lupdate extraction."""

import argparse
from collections import Counter
from pathlib import Path
import re
import subprocess
import tempfile
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
PLACEHOLDER = re.compile(r"%(?:L?\d+|n)")
MessageKey = tuple[str, str, str, str]
QML_PROBE = "licasa-qml-probe"
# licasa_translation_catalog declares this as its CTest SKIP_RETURN_CODE.
QML_NOT_COMPARED = 77


def _validate_finished_translation(translation: ET.Element, key: MessageKey, language: str) -> None:
    _, source, _, numerus = key
    plural = numerus == "yes"
    variants = translation.findall("numerusform") if plural else [translation]
    if not variants:
        raise ValueError(f"Missing plural translations: {key}")
    if plural and language.startswith("sv") and len(variants) != 2:
        raise ValueError(f"Swedish plurals require two forms: {key}")

    source_placeholders = Counter(PLACEHOLDER.findall(source))
    for variant in variants:
        text = "".join(variant.itertext())
        if not text.strip():
            raise ValueError(f"Empty finished translation: {key}")
        if Counter(PLACEHOLDER.findall(text)) != source_placeholders:
            raise ValueError(f"Translation placeholders changed: {key}")


def messages(path: Path) -> tuple[dict[MessageKey, ET.Element], int]:
    root = ET.parse(path).getroot()
    language = root.get("language")
    if root.tag != "TS" or not language:
        raise ValueError("Expected a Qt TS catalog with a target language")
    found = {}
    finished = 0
    for context in root.findall("context"):
        name = context.findtext("name")
        if not name:
            raise ValueError("Translation context has no name")
        for message in context.findall("message"):
            translation = message.find("translation")
            if translation is None:
                raise ValueError("Translation message has no translation element")
            status = translation.get("type")
            if status in {"obsolete", "vanished"}:
                continue
            source = message.findtext("source", "")
            key = (name, source, message.findtext("comment", ""), message.get("numerus", ""))
            if key in found:
                raise ValueError(f"Duplicate translation message: {key}")
            found[key] = message
            if status != "unfinished":
                _validate_finished_translation(translation, key, language)
                finished += 1
    return found, finished


def reads_qml(lupdate: Path, directory: Path) -> bool:
    """Some lupdate builds (KDE SDK 6.11) ignore QML files and still exit successfully."""
    source, catalog = directory / "probe.qml", directory / "probe.ts"
    source.write_text(f'import QtQml\nQtObject {{ property string text: qsTr("{QML_PROBE}") }}\n',
                      encoding="utf-8")
    subprocess.run([str(lupdate), str(source), "-ts", str(catalog)], capture_output=True, timeout=60)
    return catalog.is_file() and QML_PROBE in catalog.read_text(encoding="utf-8")


def check_sources(catalog: Path, lupdate: Path, root: Path = ROOT) -> bool:
    """Compare the catalog with a fresh extraction.

    False means lupdate cannot read QML: only the strings it did extract were checked for a
    missing translation, and obsolete entries could not be detected.
    """
    target_language = ET.parse(catalog).getroot().get("language", "")
    with tempfile.TemporaryDirectory(prefix="licasa-translations-") as temporary:
        qml_read = reads_qml(lupdate, Path(temporary))
        extracted = Path(temporary) / catalog.name
        subprocess.run([str(lupdate), str(root / "src"), str(root / "qml"),
                        "-no-obsolete", "-locations", "none", "-target-language", target_language,
                        "-ts", str(extracted)], check=True, capture_output=True, text=True, timeout=60)
        expected, _ = messages(extracted)
    actual, _ = messages(catalog)
    missing = expected.keys() - actual.keys()
    obsolete = actual.keys() - expected.keys() if qml_read else set()
    if missing or obsolete:
        raise ValueError(f"Catalog differs from current sources: {len(missing)} missing, "
                         f"{len(obsolete)} obsolete" + ("" if qml_read else " (QML sources not read)"))
    return qml_read


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--catalog", type=Path, default=ROOT / "translations/licasa_sv.ts")
    parser.add_argument("--lupdate", type=Path)
    args = parser.parse_args()
    catalog, finished = messages(args.catalog)
    complete = check_sources(args.catalog, args.lupdate) if args.lupdate else True
    print(f"Validated {len(catalog)} catalog messages; {finished} finished translations")
    if not complete:
        print("QML strings were not compared: this lupdate cannot read QML files")
        raise SystemExit(QML_NOT_COMPARED)


if __name__ == "__main__":
    main()
