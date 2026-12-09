# AG+ Database Builder POC

Proof-of-concept importer for the WHDLoad Logiqx DAT used by AG+ Launcher.

## Run

```bash
python3 -m pip install -e .
agdb-poc "path/to/whdload.dat" --limit 50
```

To add public OpenRetro metadata and WHDLoad variant details:

```bash
agdb-poc "path/to/whdload.dat" --limit 50 --openretro
```

Only normalized exact title matches are enriched automatically. Fuzzy matches are suggestions
only; their metadata is not copied into `games.idx`. Review them in
`workspace/master-database/openretro-match-review.json`. Similarity values are string comparison
ratios, not probabilities.

Manual decisions are stored separately in `workspace/master-database/openretro-decisions.json`.
Use `"action": "accept"` with an OpenRetro `"slug"` to apply a reviewed match, or `"action":
"reject"` to keep that Builder game separate from OpenRetro. The decision file is preserved when
catalog outputs are regenerated. A reviewed slug must exist in the current Amiga OpenRetro index
before an acceptance is applied.

Example:

```json
{
  "game-123456789abc": {
    "action": "accept",
    "slug": "openretro-game-slug",
    "note": "Reviewed against the OpenRetro entry"
  },
  "game-abcdef012345": {
    "action": "reject",
    "slug": "incorrect-suggestion",
    "note": "These are different games"
  }
}
```

The POC produces:

- `workspace/master-database/master-database.json`: candidate games and package hashes.
- `workspace/master-database/validation-report.json`: POC integrity and normalization summary.
- `workspace/master-database/openretro-match-review.json`: per-game OpenRetro candidates and match status.
- `workspace/export/games.idx`: temporary JSON distribution catalog.

The distribution is a JSON array of game records. The Amiga launcher reads each record's `title`
and `packages` fields; it displays the first package and the number of additional packages. Other
fields are optional and currently ignored by the launcher.

With `--openretro`, `games.idx` contains exportable OpenRetro fields (`publisher`, `developer`,
`year`, `players`, `languages`, `description`). WHDLoad variant details remain in the
master-database and are not exported to `games.idx`.
