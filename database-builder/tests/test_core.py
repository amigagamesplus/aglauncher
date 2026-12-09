from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from agdb_builder.core import (
    build_distribution,
    build_match_review_report,
    import_dat,
    normalize_title,
    validate_catalog,
)
from agdb_builder.openretro import (
    enrich_catalog,
    match_openretro_title,
    normalize_name,
    parse_edit_page,
)


class CoreTests(unittest.TestCase):
    def test_distribution_includes_openretro_metadata(self):
        catalog = {
            "games": [
                {
                    "id": "game-agony",
                    "title": "Agony",
                    "packages": ["Agony_v2.1_0960.lha"],
                    "openretro": {
                        "status": "matched",
                        "metadata": {
                            "publisher": {"value": "Psygnosis"},
                            "developer": {"value": "Art and Magic"},
                            "year": {"value": "1992"},
                            "players": {"value": "1"},
                            "languages": {"value": "en"},
                        },
                        "variants": [
                            {
                                "variant_name": "WHDLoad, v2.1, 0960",
                                "whdload_archive": "Agony_v2.1_0960",
                                "kickstart": "2.0+",
                                "fast_memory": "8192",
                            }
                        ],
                    },
                }
            ]
        }
        distribution = build_distribution(catalog)
        self.assertEqual(distribution[0]["publisher"], "Psygnosis")
        self.assertEqual(distribution[0]["year"], "1992")
        self.assertNotIn("variants", distribution[0])

    def test_distribution_excludes_pending_openretro_suggestions(self):
        catalog = {
            "games": [
                {
                    "id": "game-pending",
                    "title": "Alcatrazz",
                    "packages": ["Alcatrazz_v1.0.lha"],
                    "openretro": {
                        "status": "pending_review",
                        "candidates": [
                            {"title": "Alcatraz", "slug": "alcatraz", "similarity": 0.94}
                        ],
                        "metadata": {"publisher": {"value": "Do not export"}},
                    },
                }
            ]
        }
        distribution = build_distribution(catalog)
        self.assertNotIn("publisher", distribution[0])

    def test_match_review_report_lists_pending_candidates(self):
        catalog = {
            "games": [
                {
                    "id": "game-pending",
                    "title": "Alcatrazz",
                    "openretro": {
                        "status": "pending_review",
                        "candidates": [
                            {
                                "title": "Alcatraz",
                                "slug": "alcatraz",
                                "similarity": 0.94,
                                "url": "https://openretro.org/amiga/alcatraz",
                            }
                        ],
                    },
                }
            ]
        }
        report = build_match_review_report(catalog)
        self.assertEqual(report["summary"]["pending_review"], 1)
        self.assertEqual(report["games"][0]["candidates"][0]["title"], "Alcatraz")
        self.assertIn("not probabilities", report["similarity_note"])

    def test_openretro_name_normalization_ignores_the_and_punctuation(self):
        self.assertEqual(
            normalize_name("The Addams Family"),
            normalize_name("Addams Family"),
        )

    def test_openretro_title_match_is_conservative(self):
        index = [{"slug": "agony", "title": "Agony"}]
        match = match_openretro_title("Agony", index)
        self.assertEqual(match["status"], "exact")
        self.assertEqual(match["candidates"][0]["slug"], "agony")

    def test_openretro_fuzzy_title_is_only_a_suggestion(self):
        match = match_openretro_title(
            "Alcatrazz",
            [{"slug": "alcatraz", "title": "Alcatraz"}],
        )
        self.assertEqual(match["status"], "pending_review")
        self.assertGreaterEqual(match["candidates"][0]["similarity"], 0.92)

    def test_openretro_duplicate_exact_candidates_are_ambiguous(self):
        match = match_openretro_title(
            "Agony",
            [
                {"slug": "agony", "title": "Agony"},
                {"slug": "agony-alt", "title": "Agony"},
            ],
        )
        self.assertEqual(match["status"], "ambiguous")

    def test_openretro_below_threshold_has_no_match(self):
        match = match_openretro_title(
            "Alcatraz",
            [{"slug": "agony", "title": "Agony"}],
        )
        self.assertEqual(match["status"], "no_match")

    @patch("agdb_builder.openretro.fetch_edit_page")
    @patch("agdb_builder.openretro.fetch_game_index")
    def test_enrichment_fetches_exact_only(self, fetch_index, fetch_edit):
        fetch_index.return_value = [
            {"slug": "agony", "title": "Agony"},
            {"slug": "alcatraz", "title": "Alcatraz"},
        ]
        fetch_edit.return_value = """
<div id='game-main'>
<tr><td>game_name</td><td>Agony</td></tr>
<tr><td>publisher</td><td>Psygnosis</td></tr>
</div>
"""
        catalog = {
            "games": [
                {"id": "1", "title": "Agony"},
                {"id": "2", "title": "Alcatrazz"},
            ]
        }
        enriched = enrich_catalog(catalog)
        self.assertEqual(enriched["games"][0]["openretro"]["status"], "matched")
        self.assertEqual(enriched["games"][1]["openretro"]["status"], "pending_review")
        self.assertNotIn("metadata", enriched["games"][1]["openretro"])
        fetch_edit.assert_called_once_with("agony")

    @patch("agdb_builder.openretro.fetch_edit_page")
    @patch("agdb_builder.openretro.fetch_game_index")
    def test_manual_accept_applies_fuzzy_match(self, fetch_index, fetch_edit):
        fetch_index.return_value = [{"slug": "alcatraz", "title": "Alcatraz"}]
        fetch_edit.return_value = """
<div id='game-main'>
<tr><td>publisher</td><td>Psygnosis</td></tr>
</div>
"""
        catalog = {"games": [{"id": "game-alcatrazz", "title": "Alcatrazz"}]}
        decisions = {
            "game-alcatrazz": {
                "action": "accept",
                "slug": "alcatraz",
                "note": "Reviewed by user",
            }
        }

        enriched = enrich_catalog(catalog, decisions)
        game = enriched["games"][0]["openretro"]
        self.assertEqual(game["status"], "matched")
        self.assertEqual(game["match_type"], "manual_accepted")
        self.assertEqual(game["metadata"]["publisher"]["value"], "Psygnosis")
        self.assertEqual(
            game["metadata"]["publisher"]["provenance"]["match_review"],
            "manually accepted",
        )
        fetch_edit.assert_called_once_with("alcatraz")

    @patch("agdb_builder.openretro.fetch_edit_page")
    @patch("agdb_builder.openretro.fetch_game_index")
    def test_manual_rejection_prevents_known_false_match(self, fetch_index, fetch_edit):
        fetch_index.return_value = [
            {"slug": "abandoned-places-2", "title": "Abandoned Places 2"}
        ]
        catalog = {
            "games": [
                {"id": "game-46196ae349b6", "title": "Abandoned Places"}
            ]
        }
        decisions = {
            "game-46196ae349b6": {
                "action": "reject",
                "slug": "abandoned-places-2",
                "note": "Different game",
            }
        }

        enriched = enrich_catalog(catalog, decisions)
        game = enriched["games"][0]["openretro"]
        self.assertEqual(game["status"], "rejected")
        self.assertEqual(game["decision"]["slug"], "abandoned-places-2")
        self.assertNotIn("metadata", game)
        fetch_edit.assert_not_called()

    @patch("agdb_builder.openretro.fetch_game_index")
    def test_manual_accept_requires_existing_openretro_slug(self, fetch_index):
        fetch_index.return_value = [{"slug": "agony", "title": "Agony"}]
        catalog = {"games": [{"id": "game-other", "title": "Other"}]}
        decisions = {
            "game-other": {"action": "accept", "slug": "missing-slug"}
        }
        with self.assertRaisesRegex(ValueError, "was not found"):
            enrich_catalog(catalog, decisions)

    def test_openretro_edit_parser_extracts_metadata_and_variant(self):
        html_text = """
<div id='game-main'>
<table>
<tr><td>game_name</td><td><div>Agony</div></td></tr>
<tr><td>publisher</td><td><div>Psygnosis</div></td></tr>
<tr><td>players</td><td><div>1</div></td></tr>
</table>
</div>
<div id='game-variant'>
<h2>WHDLoad, v2.1, 0960</h2>
<table>
<tr><td>kickstart</td><td><div>2.0+</div></td></tr>
<tr><td>fast_memory</td><td><div>8192</div></td></tr>
<tr><td>whdload_archive</td><td><div>Agony_v2.1_0960</div></td></tr>
</table>
</div>
"""
        parsed = parse_edit_page(html_text)
        self.assertEqual(parsed["main"]["publisher"], "Psygnosis")
        self.assertEqual(parsed["variants"][0]["kickstart"], "2.0+")
        self.assertEqual(parsed["variants"][0]["whdload_archive"], "Agony_v2.1_0960")
        self.assertEqual(parsed["variants"][0]["variant_name"], "WHDLoad, v2.1, 0960")

    def test_normalize_title_extracts_version_and_variant(self):
        result = normalize_title("1869_v1.2_De_AGA_0417.lha")
        self.assertEqual(result["candidate_title"], "1869")
        self.assertEqual(result["version"], "1.2")
        self.assertIn("De", result["variants"] or "")
        self.assertIn("AGA", result["variants"] or "")

    def test_normalize_title_splits_camel_case(self):
        result = normalize_title("ShadowOfTheBeast_v2.6_1357.lha")
        self.assertEqual(result["candidate_title"], "Shadow Of The Beast")
        self.assertEqual(result["version"], "2.6")

    def test_import_dat(self):
        with tempfile.TemporaryDirectory() as directory:
            dat = Path(directory) / "sample.dat"
            dat.write_text(
                """<?xml version="1.0"?>
<datafile>
  <header><name>Test</name><version>1</version><date>2026-12-07</date></header>
  <machine name="A">
    <rom name="One_v1.0.lha" size="12" crc="12345678"
         md5="aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
         sha1="bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"/>
  </machine>
</datafile>
""",
                encoding="utf-8",
            )
            catalog = import_dat(dat)
            self.assertEqual(len(catalog["packages"]), 1)
            self.assertEqual(catalog["games"][0]["title"], "One")
            report = validate_catalog(catalog)
            self.assertEqual(report["packages_imported"], 1)


if __name__ == "__main__":
    unittest.main()
