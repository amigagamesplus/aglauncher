from __future__ import annotations

import hashlib
import json
import re
import xml.etree.ElementTree as ET
from pathlib import Path
from typing import Iterable


VERSION_RE = re.compile(r"^v\d", re.IGNORECASE)
VARIANT_TOKENS = {
    "AGA",
    "CD32",
    "DE",
    "ES",
    "FR",
    "IT",
    "NL",
    "PL",
    "NTSC",
    "PAL",
    "FILES",
    "IMAGE",
    "DEMO",
    "512K",
}


def normalize_title(filename: str) -> dict[str, str | None]:
    stem = Path(filename).stem
    parts = stem.split("_")
    title_parts: list[str] = []
    version = None
    variants: list[str] = []
    unidentified: list[str] = []

    for index, part in enumerate(parts):
        upper = part.upper()
        if index > 0 and VERSION_RE.match(part):
            version = part[1:] if part.lower().startswith("v") else part
        elif upper in VARIANT_TOKENS:
            variants.append(part)
        elif index > 0:
            unidentified.append(part)
        else:
            title_parts.append(part)

    title = " ".join(title_parts)
    title = re.sub(r"([a-z])([A-Z])", r"\1 \2", title)
    title = re.sub(r"([A-Z]+)([A-Z][a-z])", r"\1 \2", title)
    title = title.replace("&", " & ").replace("  ", " ").strip()
    return {
        "candidate_title": title or stem,
        "normalized_title": title.casefold(),
        "version": version,
        "variants": ",".join(sorted(set(variants))) or None,
        "uninterpreted": ",".join(unidentified) or None,
    }


def validate_rom_attributes(rom: ET.Element) -> list[str]:
    required = ("name", "size", "crc", "md5", "sha1")
    return [field for field in required if not rom.attrib.get(field)]


def import_dat(dat_path: Path, limit: int | None = None) -> dict:
    tree = ET.parse(dat_path)
    root = tree.getroot()
    header = root.find("./header")

    packages = []
    errors = []
    rom_elements: Iterable[ET.Element] = root.findall(".//rom")
    for rom in rom_elements:
        if limit is not None and len(packages) >= limit:
            break
        attrs = rom.attrib
        missing = validate_rom_attributes(rom)
        if missing:
            errors.append({"name": attrs.get("name"), "missing": missing})
            continue
        parsed = normalize_title(attrs["name"])
        packages.append(
            {
                "name": attrs["name"],
                "size": int(attrs["size"]),
                "crc32": attrs["crc"].lower(),
                "md5": attrs["md5"].lower(),
                "sha1": attrs["sha1"].lower(),
                "normalization": parsed,
            }
        )

    games: dict[str, dict] = {}
    for package in packages:
        normalized = package["normalization"]["normalized_title"]
        if normalized not in games:
            stable_id = "game-" + hashlib.sha1(normalized.encode("utf-8")).hexdigest()[:12]
            games[normalized] = {
                "id": stable_id,
                "title": package["normalization"]["candidate_title"],
                "metadata": {},
                "packages": [],
            }
        games[normalized]["packages"].append(package["name"])

    source_version = header.findtext("version") if header is not None else None
    source_date = header.findtext("date") if header is not None else None
    return {
        "source": {
            "name": "WHDLoad DAT",
            "path": str(dat_path),
            "version": source_version,
            "date": source_date,
            "import_format": "Logiqx XML",
        },
        "games": list(games.values()),
        "packages": packages,
        "errors": errors,
    }


def validate_catalog(catalog: dict) -> dict:
    ids = [game["id"] for game in catalog["games"]]
    duplicate_ids = sorted({item for item in ids if ids.count(item) > 1})
    package_names = [package["name"] for package in catalog["packages"]]
    duplicate_packages = sorted({item for item in package_names if package_names.count(item) > 1})

    openretro_status = {
        status: sum(
            1
            for game in catalog["games"]
            if game.get("openretro", {}).get("status") == status
        )
        for status in (
            "matched",
            "pending_review",
            "ambiguous",
            "no_match",
            "error",
            "rejected",
        )
    }
    openretro_variants = sum(
        len(game.get("openretro", {}).get("variants", []))
        for game in catalog["games"]
    )

    return {
        "packages_imported": len(catalog["packages"]),
        "games_consolidated": len(catalog["games"]),
        "variants": sum(
            1
            for package in catalog["packages"]
            if package["normalization"]["variants"] is not None
        ),
        "pending_normalization": sum(
            1
            for package in catalog["packages"]
            if package["normalization"]["uninterpreted"] is not None
        ),
        "duplicate_game_ids": duplicate_ids,
        "duplicate_package_names": duplicate_packages,
        "import_errors": catalog["errors"],
        "openretro": {
            **openretro_status,
            "variants": openretro_variants,
        },
    }


def export_master(catalog: dict, output_dir: Path) -> None:
    output_dir.mkdir(parents=True, exist_ok=True)
    (output_dir / "master-database.json").write_text(
        json.dumps(catalog, ensure_ascii=False, indent=2),
        encoding="utf-8",
    )
    report = validate_catalog(catalog)
    (output_dir / "validation-report.json").write_text(
        json.dumps(report, ensure_ascii=False, indent=2),
        encoding="utf-8",
    )
    (output_dir / "openretro-match-review.json").write_text(
        json.dumps(build_match_review_report(catalog), ensure_ascii=False, indent=2),
        encoding="utf-8",
    )

    distribution = build_distribution(catalog)
    export_dir = output_dir.parent / "export"
    export_dir.mkdir(parents=True, exist_ok=True)
    (export_dir / "games.idx").write_text(
        json.dumps(distribution, ensure_ascii=False, indent=2),
        encoding="utf-8",
    )


def build_distribution(catalog: dict) -> list[dict]:
    distribution = []
    export_fields = (
        "publisher",
        "developer",
        "year",
        "players",
        "languages",
        "description",
    )

    for game in catalog["games"]:
        record = {
            "id": game["id"],
            "title": game["title"],
            "packages": game["packages"],
        }

        openretro = game.get("openretro", {})
        metadata = openretro.get("metadata", {}) if openretro.get("status") == "matched" else {}
        for field in export_fields:
            value = metadata.get(field, {}).get("value")
            if value:
                record[field] = value

        distribution.append(record)
    return distribution


def build_match_review_report(catalog: dict) -> dict:
    review_entries = []
    statuses = ("matched", "pending_review", "ambiguous", "no_match", "error", "rejected")
    summary = {
        status: sum(
            1 for game in catalog["games"]
            if game.get("openretro", {}).get("status") == status
        )
        for status in statuses
    }

    for game in catalog["games"]:
        result = game.get("openretro", {})
        status = result.get("status", "not_searched")
        candidates = result.get("candidates", [])
        if status == "matched":
            candidates = [
                {
                    "title": result.get("title"),
                    "slug": result.get("slug"),
                    "similarity": result.get("similarity"),
                    "url": f"https://openretro.org/amiga/{result.get('slug', '')}",
                }
            ]

        if status == "matched":
            note = (
                "Manually accepted association."
                if result.get("match_type") == "manual_accepted"
                else "Exact normalized title; metadata was fetched."
            )
        elif status == "rejected":
            note = "Association rejected manually; no metadata was applied."
        elif status in ("pending_review", "ambiguous"):
            note = "Candidate only; no metadata was applied automatically."
        elif status == "no_match":
            note = "No candidate reached the fuzzy suggestion threshold."
        else:
            note = result.get("error")

        review_entries.append(
            {
                "game_id": game["id"],
                "dat_title": game["title"],
                "status": status,
                "match_type": result.get("match_type"),
                "candidates": candidates,
                "decision": result.get("decision"),
                "note": note,
            }
        )

    summary["not_searched"] = sum(
        1 for entry in review_entries if entry["status"] == "not_searched"
    )
    return {
        "source": "OpenRetro",
        "matching_method": "normalized title equality, then SequenceMatcher suggestions",
        "suggestion_threshold": 0.92,
        "similarity_note": "Scores are string-similarity ratios, not probabilities.",
        "summary": summary,
        "games": review_entries,
    }
