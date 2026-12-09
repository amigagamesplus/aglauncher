from __future__ import annotations
import html
import json
import re
import urllib.error
import urllib.parse
import urllib.request
from difflib import SequenceMatcher
from pathlib import Path


BASE_URL = "https://openretro.org"
TITLE_SUGGESTION_THRESHOLD = 0.92
MAX_TITLE_SUGGESTIONS = 3
MAIN_FIELDS = (
    "game_name",
    "publisher",
    "developer",
    "year",
    "players",
    "languages",
    "description",
    "front_sha1",
)
VARIANT_FIELDS = (
    "variant_name",
    "whdload_archive",
    "whdload_url",
    "whdload_version",
    "kickstart",
    "chip_memory",
    "slow_memory",
    "fast_memory",
    "floppy_list",
    "file_list",
)


def _clean_text(value: str) -> str:
    value = re.sub(r"<[^>]+>", " ", value)
    value = html.unescape(value)
    return re.sub(r"\s+", " ", value).strip()


def normalize_name(value: str) -> str:
    value = value.casefold()
    value = re.sub(r"[^a-z0-9]+", " ", value)
    value = re.sub(r"\bthe\b", "", value)
    return re.sub(r"\s+", " ", value).strip()


def fetch_html(url: str) -> str:
    request = urllib.request.Request(
        url,
        headers={"User-Agent": "AG-Database-Builder/0.1 POC"},
    )
    with urllib.request.urlopen(request, timeout=30) as response:
        return response.read().decode("utf-8")


def fetch_game_index() -> list[dict[str, str]]:
    games = []
    for first_letter in "0123456789abcdefghijklmnopqrstuvwxyz":
        try:
            page = fetch_html(
                f"{BASE_URL}/browse/amiga/{urllib.parse.quote(first_letter)}"
            )
        except urllib.error.HTTPError as error:
            if error.code == 404:
                continue
            raise
        pattern = re.compile(
            r'href="/amiga/([^"]+)".*?alt="Cover for ([^"]+)"',
            re.IGNORECASE | re.DOTALL,
        )
        for slug, title in pattern.findall(page):
            games.append({"slug": slug, "title": html.unescape(title)})
    return games


def match_openretro_title(
    title: str,
    index: list[dict[str, str]],
    threshold: float = TITLE_SUGGESTION_THRESHOLD,
) -> dict:
    normalized = normalize_name(title)
    ranked = []
    for candidate in index:
        score = SequenceMatcher(
            None,
            normalized,
            normalize_name(candidate["title"]),
        ).ratio()
        ranked.append({**candidate, "similarity": score})

    ranked.sort(key=lambda item: (-item["similarity"], item["title"], item["slug"]))
    exact = [
        candidate
        for candidate in ranked
        if normalize_name(candidate["title"]) == normalized
    ]
    suggestions = ranked[:MAX_TITLE_SUGGESTIONS]

    if len(exact) == 1:
        status = "exact"
    elif len(exact) > 1:
        status = "ambiguous"
    elif suggestions and suggestions[0]["similarity"] >= threshold:
        top_score = suggestions[0]["similarity"]
        tied = [
            candidate
            for candidate in ranked
            if candidate["similarity"] == top_score
        ]
        status = "ambiguous" if len(tied) > 1 else "pending_review"
    else:
        status = "no_match"

    return {
        "status": status,
        "candidates": [
            {
                **candidate,
                "similarity": round(candidate["similarity"], 4),
                "url": f"{BASE_URL}/amiga/{urllib.parse.quote(candidate['slug'])}",
            }
            for candidate in suggestions
        ],
    }


def fetch_edit_page(slug: str) -> str:
    return fetch_html(f"{BASE_URL}/amiga/{urllib.parse.quote(slug)}/edit")


def parse_edit_page(html_text: str) -> dict:
    row_pattern = re.compile(
        r"<tr[^>]*>\s*"
        r"<td[^>]*>([^<]+)</td>\s*"
        r"<td[^>]*>(.*?)</td>",
        re.IGNORECASE | re.DOTALL,
    )

    result = {
        "main": {},
        "variants": [],
    }
    sections = re.split(r"<div id=['\"]game-", html_text, flags=re.IGNORECASE)
    for section_index, section in enumerate(sections):
        rows = {}
        for key, value in row_pattern.findall(section):
            key = _clean_text(key)
            value = _clean_text(value)
            if key:
                rows[key] = value

        if section_index == 0:
            continue
        main_fields = {
            key: rows[key]
            for key in MAIN_FIELDS
            if key in rows
        }
        if main_fields:
            result["main"].update(main_fields)

        variant_fields = {
            key: rows[key]
            for key in VARIANT_FIELDS
            if key in rows
        }
        if variant_fields:
            heading_match = re.search(
                r"<h2[^>]*>(.*?)</h2>",
                section,
                re.IGNORECASE | re.DOTALL,
            )
            if heading_match:
                variant_fields["variant_name"] = _clean_text(
                    heading_match.group(1)
                )
            result["variants"].append(variant_fields)

    if "game_name" not in result["main"]:
        page_title = re.search(
            r"<title>(.*?)\s*\(Amiga\)\s*-",
            html_text,
            re.IGNORECASE | re.DOTALL,
        )
        if page_title:
            result["main"]["game_name"] = _clean_text(page_title.group(1))

    return result


def load_openretro_decisions(path: Path) -> dict[str, dict]:
    try:
        decisions = json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as error:
        raise ValueError(f"Invalid OpenRetro decisions JSON in {path}: {error}") from error
    if not isinstance(decisions, dict):
        raise ValueError(f"OpenRetro decisions must be a JSON object: {path}")
    return decisions


def _validate_decisions(decisions: dict[str, dict], games: list[dict]) -> None:
    game_ids = {game["id"] for game in games}
    unknown_ids = sorted(set(decisions) - game_ids)
    if unknown_ids:
        raise ValueError(f"OpenRetro decisions contain unknown game IDs: {', '.join(unknown_ids)}")

    for game_id, decision in decisions.items():
        if not isinstance(decision, dict) or decision.get("action") not in {"accept", "reject"}:
            raise ValueError(
                f"Decision for {game_id} must have action 'accept' or 'reject'"
            )
        if decision["action"] == "accept" and not decision.get("slug"):
            raise ValueError(f"Accepted OpenRetro decision for {game_id} requires a slug")


def _fetch_metadata(slug: str, similarity: float, match_type: str) -> dict:
    edit_page = fetch_edit_page(slug)
    parsed = parse_edit_page(edit_page)
    provenance = {
        "source": "OpenRetro",
        "identifier": slug,
        "method": "public edit page",
        "similarity": similarity,
    }
    if match_type == "manual_accepted":
        provenance["match_review"] = "manually accepted"
    metadata = {
        key: {"value": value, "provenance": provenance}
        for key, value in parsed["main"].items()
        if key not in ("game_name", "front_sha1")
    }
    return {"metadata": metadata, "variants": parsed["variants"]}


def enrich_catalog(catalog: dict, decisions: dict[str, dict] | None = None) -> dict:
    decisions = decisions or {}
    _validate_decisions(decisions, catalog["games"])
    index = fetch_game_index()
    index_by_slug = {candidate["slug"]: candidate for candidate in index}

    for game in catalog["games"]:
        match = match_openretro_title(game["title"], index)
        candidates = match["candidates"]
        decision = decisions.get(game["id"])
        if decision and decision["action"] == "reject":
            game["openretro"] = {
                "status": "rejected",
                "candidates": candidates,
                "similarity_measure": "SequenceMatcher ratio; not a probability",
                "decision": decision,
            }
            continue

        if decision and decision["action"] == "accept":
            slug = decision["slug"]
            if slug not in index_by_slug:
                raise ValueError(
                    f"Accepted OpenRetro slug {slug!r} for {game['id']} was not found in the Amiga index"
                )
            selected = {
                **index_by_slug[slug],
                "similarity": round(
                    SequenceMatcher(
                        None,
                        normalize_name(game["title"]),
                        normalize_name(index_by_slug[slug]["title"]),
                    ).ratio(),
                    4,
                ),
            }
            match_type = "manual_accepted"
        elif match["status"] == "exact":
            selected = candidates[0]
            match_type = "normalized_exact_title"
        else:
            game["openretro"] = {
                "status": match["status"],
                "candidates": candidates,
                "similarity_measure": "SequenceMatcher ratio; not a probability",
            }
            continue

        try:
            fetched = _fetch_metadata(selected["slug"], selected["similarity"], match_type)
        except (urllib.error.URLError, urllib.error.HTTPError, TimeoutError) as error:
            game["openretro"] = {
                "status": "error",
                "slug": selected["slug"],
                "title": selected["title"],
                "similarity": selected["similarity"],
                "match_type": match_type,
                "error": str(error),
            }
            continue

        game["openretro"] = {
            "status": "matched",
            "match_type": match_type,
            "slug": selected["slug"],
            "title": selected["title"],
            "similarity": selected["similarity"],
            "metadata": fetched["metadata"],
            "variants": fetched["variants"],
            **({"decision": decision} if decision else {}),
        }
    return catalog
