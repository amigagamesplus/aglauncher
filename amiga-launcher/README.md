# AG+ Amiga Launcher

The launcher reads the JSON catalog produced by `database-builder` and displays its game titles
and WHDLoad packages. It does not launch the packages yet.

## Catalog file

Pass the path to `games.idx` as the first argument. If omitted, the launcher looks for
`games.idx` in the current directory.

From the repository root, for example:

```text
aglauncher database-builder/workspace/export/games.idx
```

The catalog must be a JSON array. Each entry must have a string `title` and may have a `packages`
array of strings. Optional `publisher`, `developer`, `year`, `players`, and `languages` strings are
shown as rounded tags in the details panel, with labels and language names following the F1
interface language. The launcher shows the first package and indicates how many additional
packages are available.

Builds must compile and link both `src/main.c` and `src/catalog.c`.

The bundled catalog is a limited 39-game sample with metadata from accepted OpenRetro matches.
Generate an updated catalog with `database-builder --openretro` before replacing `data/games.idx`.

## GitHub Actions artifact

Run `Build Amiga launcher` manually from the repository's **Actions** tab using **Run workflow**.
It uploads `aglauncher-amigaos-m68k`, containing the executable, `games.idx`, and this README. The
included catalog is a 39-game sample. Download the artifact from the completed workflow run, copy
its files into one Amiga drawer, and run `aglauncher games.idx` from AmigaDOS.
If AmigaDOS reports that the program is not executable after copying it, run `Protect aglauncher +e`.
