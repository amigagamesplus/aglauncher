import argparse
from pathlib import Path

from .core import export_master, import_dat
from .openretro import enrich_catalog, load_openretro_decisions


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="AG+ Database Builder POC")
    parser.add_argument("dat", type=Path, help="Logiqx XML DAT file")
    parser.add_argument("--limit", type=int, default=50, help="Maximum package entries to import")
    parser.add_argument("--workspace", type=Path, default=Path("workspace"))
    parser.add_argument(
        "--openretro-decisions",
        type=Path,
        help="JSON file containing manual OpenRetro accept/reject decisions",
    )
    parser.add_argument(
        "--openretro",
        action="store_true",
        help="Fetch metadata for exact title matches and report fuzzy suggestions",
    )
    return parser


def main() -> int:
    args = build_parser().parse_args()
    catalog = import_dat(args.dat, args.limit)
    if args.openretro:
        default_decisions_path = args.workspace / "master-database" / "openretro-decisions.json"
        decisions_path = args.openretro_decisions or default_decisions_path
        decisions = (
            load_openretro_decisions(decisions_path)
            if decisions_path.is_file()
            else {}
        )
        if args.openretro_decisions and not decisions_path.is_file():
            raise FileNotFoundError(f"OpenRetro decisions file does not exist: {decisions_path}")
        catalog = enrich_catalog(catalog, decisions)
    export_master(catalog, args.workspace / "master-database")
    print(
        "Imported "
        f"{len(catalog['packages'])} packages into "
        f"{len(catalog['games'])} candidate games."
    )
    print(f"Master: {args.workspace / 'master-database' / 'master-database.json'}")
    print(f"OpenRetro review: {args.workspace / 'master-database' / 'openretro-match-review.json'}")
    if args.openretro:
        print(f"OpenRetro decisions: {decisions_path}")
    print(f"Distribution: {args.workspace / 'export' / 'games.idx'}")
    return 0
