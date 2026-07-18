# Crankcase — Developer Guide

Crankcase is a cross-platform desktop **IDE shell for Playdate development**,
written in C11 on top of [raylib](https://www.raylib.com/) (windowing, input,
GPU draw, audio) and [raygui](https://github.com/raysan5/raygui) (immediate-mode
widgets), themed as a Playdate LCD (paper `#B0AEA7`, ink `#322F28`, accent
`#FFC500`). It opens a Playdate project directory, shows a file tree, builds it
(`make` or `pdc`), launches the Simulator, and hosts a set of specialised
editors for the asset types a Playdate game is made of: code, 1-bit images and
imagetables, tile maps, `.fnt` fonts, MIDI songs, and sound effects.

This is a **tool**, not a Playdate app — it produces no `.pdx` and has no
`pdxinfo`. It runs on your Mac/Linux desktop and shells out to the Playdate SDK.

## Status (honest state of the tree)

The top-level `README.md` tracks milestones M0–M10, and — despite the "M0"
markers still scattered in a few source comments and the startup log — **M0
through M10 are all implemented and working today**:

- **M0** — project tree, image viewer, threaded build (`make` if there's a
  Makefile, else `pdc source <name>.pdx`), Simulator launch, build console.
- **M1** — code editor: tabs, undo/redo, clipboard, word/line/doc movement,
  mouse selection, auto-indent, save (and auto-save on build), Lua/C syntax
  highlighting, horizontal scroll, offline Playdate API autocomplete (1,480
  symbols).
- **M2** — 1-bit paint editor for `.png`: pencil/line/rect/ellipse/fill,
  black/white/transparent, brush sizes, an 8×8 pattern palette, zoom/pan,
  snapshot undo, imagetable (`*-table-w-h.png`) cell grid + frame player.
- **M3** — tile-map editor over the Tiles engine's quoted-string-grid format,
  editing the string literals in place so undo/save/round-trip stay byte-exact.
- **M4** — MIDI piano-roll editor that auditions through a desktop port of the
  midiplayer GM-lite bank and saves format-1 SMF the Playdate expects.
- **M5** — `.fnt` metrics editor, an sfxr-style SFX designer (WAV export),
  code-editor find/replace (cmd+F), and Bayer-4×4 dithered PNG import.
- **M6** — a **New-document** modal (create a source file, a 1-bit image or
  imagetable, or a `.mid` song, then open it), **horizontal scroll** in the code
  editor, and the autocomplete database regenerated for **SDK 3.1.0** (1,480
  symbols).
- **M7** — deeper editors: piano-roll note **select / drag-move / edge-resize**,
  per-note **velocity** (Up/Down, drawn as bar height), and **loop** playback;
  imagetable **frame reorder** + **onion skin**.
- **M8** — shipping: a **pdxinfo** form editor + **launcher-asset** helper
  (stamps card/icon/launchImage), and a **Device** button that mounts a
  connected Playdate's data disk and copies the `.pdx` into `Games/`.
- **M9** — code-editor power: **find in project** (cmd+shift+F), **go to
  definition** (cmd+G), and **undo coalescing** (a typing run undoes as one
  step).
- **M10** — power features: **full Unicode** input (codepoint-aware buffer +
  extended glyph atlas), **multi-cursor** (cmd+click / cmd+D), **multi-select +
  copy/paste** in the roll and imagetables, a **resizable tab cap** (grown
  doc array), and a **Lua LSP** client (`src/lsp.c`) surfacing live diagnostics
  from lua-language-server.

The unit tests (`make test`) cover the raylib-free cores (buffer, canvas, grid,
SMF) and pass. A full `-Wall -Wextra` build is warning-clean.

Known "not yet" items live at the bottom of `README.md` and in **Roadmap**
below. This guide documents what exists.

## Build

### Prerequisites

1. **The Playdate SDK.** Crankcase locates it from `$PLAYDATE_SDK_PATH`, else
   the `SDKRoot` line of `~/.Playdate/config`, else `~/Developer/PlaydateSDK`.
   The SDK supplies `bin/pdc`, the Simulator app, and the docs/headers that
   `tools/gen_apidb.sh` scrapes for autocomplete.

2. **raylib — a *patched sibling checkout*, not Homebrew.** The `Makefile`
   links `../raylib/src/libraylib.a` (override with `RAYLIB_DIR=`). This is
   deliberate:

   > **macOS 26 GLFW caveat.** Homebrew's `raylib` 5.5 crashes inside
   > `InitWindow` on macOS 26 because GLFW 3.4 fails monitor enumeration
   > (returns zero monitors). The sibling raylib checkout carries a local patch
   > to that GLFW path. **Do not link Homebrew raylib on macOS 26** — it will
   > segfault on launch. On Linux (or older macOS) a stock raylib is fine; just
   > point `RAYLIB_DIR` at it.

   The first `make` will build `libraylib.a` in that checkout if it's missing
   (`make -C ../raylib/src PLATFORM=PLATFORM_DESKTOP`).

### Building & running

```sh
make                       # → ./crankcase
./crankcase --project ../template
make test                  # headless buffer/canvas/grid/SMF unit tests
make clean                 # removes build/ and the binary
```

`compile_flags.txt` (for clangd/your editor's language server) points `-I` at
Homebrew's raylib **headers** for indexing only — that's fine, the headers are
API-compatible; it does not affect what the `Makefile` links.

### Layout

```
src/            all IDE source (one .c per concern + shared headers)
  crankcase.h   app-wide types (CcApp, CcProject, palette) + shell interfaces
  editor.h      the document/editor types (CcDoc, CcEditor, CcPaint, …)
  apidb.h       GENERATED autocomplete symbol table (do not hand-edit)
tools/gen_apidb.sh   regenerates src/apidb.h from the installed SDK
vendor/raygui.h      vendored single-header GUI library (tracked source)
tests/          headless unit tests for the raylib-free cores
smoke/          scratch: autopilot screenshots + throwaway experiments (ignored)
../raylib/      sibling raylib checkout (NOT part of this repo; see caveat)
```

## Architecture

### The shell (`main.c`)

`main.c` owns the window, the fixed layout, and a single 60 fps immediate-mode
loop. There is **one global `CcApp app`** (declared in `crankcase.h`) holding
the SDK paths, the loaded font, the current `CcProject`, the build state, and
the autopilot flags. Each frame the loop:

1. polls the async folder-picker (`cc_open_dialog_poll`),
2. runs any due autopilot steps (see **Autopilot**),
3. pumps the audition synth (`cc_synth_pump`),
4. computes the layout rectangles and draws, in order, the tab view
   (`cc_tabs_draw`), file tree (`cc_tree_draw`), console (`cc_console_draw`),
   toolbar (`toolbar_draw`), and status bar.

The layout is static: a top toolbar, a left project tree, a central document
view (tab bar + content), a bottom console, and a status bar. Widgets are
raygui immediate-mode calls plus hand-drawn raylib primitives in the Playdate
palette (`CC_PAPER`, `CC_INK`, `CC_YELLOW`, …). The theme is installed once by
`cc_style_apply` (`style_playdate.c`).

### Module map

**Shell / project / build**

- **`project.c`** — `cc_project_open` reads a project dir: parses `pdxinfo`
  (`name=`, `bundleID=`; falls back to the dir basename), detects
  `Makefile`/`source/`, and recursively scans the tree into a flat
  `CcNode[]` (dirs-first, hidden/`.pdx`/`__pycache__` skipped, depth ≤ 8).
  `cc_project_rescan` re-runs that scan in place after a file is created,
  without `cc_project_open`'s tab-closing reset.
- **`tree.c`** — draws that flat node array as a fold/unfold tree with a
  scrollbar; clicking a file calls `cc_tabs_open`, clicking a dir toggles
  `expanded`. Collapsed subtrees are skipped via `subtree_end`.
- **`build.c`** — `cc_build_start` saves all dirty docs, then spawns a detached
  pthread that `popen`s `make` (or `pdc`) and streams every line to the
  console; the worker sets `app.buildState` (IDLE/RUNNING/OK/FAIL) which the
  toolbar polls. The console is the only cross-thread channel and is mutexed.
- **`run.c`** — `cc_run_simulator` finds the newest `.pdx` in the project root
  and launches it with the SDK-3.0.6-safe form
  `open "<Simulator.app>" --args "<pdx>"`. `cc_stop_simulator` quits via
  AppleScript with a `pkill -f` fallback (the 16-char proc-name truncation
  means `pkill -x` never matches "Playdate Simulator"). Also hosts the native
  folder picker: `osascript` on a worker thread, result handed back through a
  mutex + `cc_open_dialog_poll`. `cc_device_deploy` finds a connected Playdate
  serial port (`/dev/cu.usbmodemPDU*`), mounts its data disk via `pdutil`, and
  copies the newest `.pdx` into `Games/` on a worker thread (eject to launch).
- **`console.c`** — thread-safe ring-buffer log pane (ink background, paper
  text, error/FAILED lines in yellow), follow-tail with wheel-to-scroll-back.
- **`style_playdate.c`** — the raygui theme (paper/ink/yellow).

**Documents & tabs**

- **`tabs.c`** — the open-document model. A fixed `CcDoc docs[16]` array with an
  `active` index; `cc_tabs_open` dispatches on file extension to the right
  editor (`.fnt`→font, `.mid`→music, `.png`→paint, other images→viewer, else
  code) and `cc_tabs_open_sfx` opens the virtual SFX tab. `CcDoc` is a tagged
  union-by-inclusion: it embeds every editor's state struct (and heap-allocates
  the large `CcMusic`), with a `CcDocType` tag selecting which is live. Closing
  a dirty doc auto-saves. The tab bar also hosts the **Code/Map toggle** shown
  only when the active Lua file contains editable string-grid blocks.
- **`newdoc.c`** — the **New-document** modal (toolbar *New*). Creates a source
  file (an empty buffer), a 1-bit image / imagetable (blank transparent PNG via
  `GenImageColor`+`ExportImage`, named `name-table-w-h.png`), or a `.mid` song
  (`cc_song_init`+`cc_smf_write`), then `cc_project_rescan`s and opens it. While
  it is up, `cc_newdoc_active()` gates the editors' input so a stray click can't
  leak into the document behind the modal.
- **`pdxedit.c`** — the pdxinfo form editor (opened for any file named
  `pdxinfo`): a labelled form over the key=value metadata, plus a launcher
  section that reports which of card/icon/launchImage exist and stamps
  correctly-sized blank PNGs into `source/launcher/` (setting `imagePath`).

The editors below are each a self-contained `cc_<kind>_open/draw/save/free`
quartet, drawn into the tab content rectangle.

**Editors — code**

- **`buffer.c` / `buffer.h`** — the raylib-free text model. Grown array of
  `CcLine` (each a capacity-doubling `char` buffer), a cursor + selection
  anchor, a monotonic `version` (invalidates the lexer/tilemap caches), and a
  linear undo log of `CcEdit` records with a `chain` flag so grouped edits
  (e.g. replace-selection = delete+insert) undo as one; a run of single-char
  typing coalesces into one step the same way. **This buffer is the shared
  document core** — code edits, and tile-map cell writes, both funnel through
  its undoable insert/delete path.
- **`lexer.c` / `lexer.h`** — per-line Lua/C tokenizer that threads a small
  integer `state` across lines so block comments / long strings highlight
  correctly. Stateless per call; the editor caches per-line entry states.
- **`editor.c` / `editor.h`** — the interactive code view: keyboard, cmd
  shortcuts, mouse click+drag selection, tab-expanded visual columns
  (monospace assumption, char width measured once), the find/replace bar, and
  gutter/selection/cursor rendering. Delegates edits to `buffer.c`, colours to
  `lexer.c`, completion to `complete.c`.
- **`complete.c`** — offline Playdate API autocomplete: matches the word under
  the cursor against the generated `ccApiSymbols` (`apidb.h`), keeps the 8
  shortest matches (a heuristic that surfaces `graphics.clear` over deep
  symbols), and draws the popup with flip-above logic.
- **`search.c`** — project-wide **find** (cmd+shift+F: a results overlay that
  greps every text file in `app.project.nodes` line by line) and **go to
  definition** (cmd+G: `cc_search_definition` scans for a `function`/`local`/
  assignment cue on a whole-word match). Both jump via `cc_goto`, which opens
  the file and calls `cc_editor_goto`. `cc_search_active()` gates the editors'
  input while the overlay is up.
- **`lsp.c`** — a minimal LSP client for lua-language-server: `cc_lsp_start`
  forks the server and does the initialize/initialized handshake over
  Content-Length-framed JSON-RPC on pipes; `cc_lsp_sync` sends didOpen/didChange
  (the editor serializes its buffer); a reader thread parses publishDiagnostics
  (walking the array by brace depth) into a mutex-guarded per-file table that
  `cc_lsp_diag_lines`/`cc_lsp_diag_msg` expose for the editor's gutter markers.
  Structural JSON is emitted raw; only string *values* go through the escaper.

**Editors — graphics**

- **`canvas.c` / `canvas.h`** — raylib-free 1-bit+transparency pixel surface
  (`CcCanvas`, one byte/pixel BLACK/WHITE/CLEAR). All writes go through `put`
  with an optional 8×8 dither pattern; provides brush stamp, Bresenham line,
  rect, integer ellipse, and mask flood-fill. Pure model behind paint.
- **`paint.c`** — the paint UI over `canvas.c`: PNG load (Bayer-4×4 dithered),
  `-table-w-h` filename → imagetable cell size, zoom/pan with checkerboard
  transparency, tool/colour/brush/pattern pickers, snapshot undo ring, a cached
  GPU texture keyed on `version`, and grayscale+alpha PNG save. Imagetables add
  frame stepping, reorder via `swap_frames` (swaps cell blocks, undoable), and
  an onion-skin preview that ghosts the neighbouring frames.
- **`tmapcore.c` / `tmapcore.h`** — raylib-free scanner that finds tile-map
  blocks (≥4 same-width quoted-string rows, also resolving `local NAME = "…"`
  constant rows) in a `CcBuffer`, and greps sibling `.lua` files for
  `Tiles.def(...)` glyph metadata. `cc_grid_set` writes one cell back through
  the buffer's undoable edit path (materialising a constant-reference row into
  an inline literal on first edit).
- **`tilemap.c`** — the grid-editor UI over `tmapcore`: lazily rescans on
  buffer `version` change, builds a palette from defs + present glyphs, and
  offers stamp/rect/fill tools, eyedropper, block navigation, and def-coloured
  cells. All edits ride the shared buffer's undo.

**Editors — font**

- **`fnt.c`** — Playdate `.fnt` metrics editor: parses tracking, per-glyph
  advance widths, and kerning pairs (carefully distinguishing `--` comments
  from the literal `-` hyphen glyph), loads the companion `-table-w-h.png`
  glyph sheet, and offers a glyph grid, per-glyph/global width controls, and a
  live sample line. "Edit glyph PNG" hands the sheet to `paint.c` via
  `cc_tabs_open`.

**Editors — audio**

- **`smf.c` / `smf.h`** — raylib-free song model (`CcSong` → ≤8 `CcMTrack`,
  ≤1024 `CcNote`, 480 TPQN, six GM-lite patches) plus Standard MIDI File
  read/write. Write emits format-1 SMF (drums on channel 10, note-offs before
  note-ons) exactly as `playdate.sound.sequence` + midiplayer expect.
- **`synth.c` / `synth.h`** — a manually-pumped raylib `AudioStream` software
  synth (32-voice pool, ADSR, 5 waveforms + drum kit) mirroring the midiplayer
  bank so desktop auditions match the device. `cc_synth_pump` is called once
  per frame from the main loop — **no audio callback thread**.
- **`music.c`** — the piano-roll UI over `smf.c` + `synth.c`: multi-track roll
  (active solid, others ghosted), key-column preview, patch cycling, transport
  and a live playhead from `cc_synth_tick`, with a whole-song snapshot undo
  ring. Load/save via `smf.c`. Notes are selectable; drag the body to move
  (snap tick + pitch) or the right edge to resize; Up/Down set the selected
  note's velocity (rendered as bar height); a loop toggle drives
  `cc_synth_set_loop`.
- **`sfx.c`** — a standalone sfxr-style designer (uses raylib audio directly,
  not `synth.c`): 7 presets, wave + ADSR/slide/vibrato/duty sliders, a
  randomiser, live waveform preview, and 44.1 kHz 16-bit mono WAV export into
  the project.

### Threading model

The UI is single-threaded (the main loop). Three things run off it, and each
communicates back through exactly one mutex-guarded channel:

- the **build** worker → `cc_console_log` + the `volatile app.buildState`;
- the **folder-picker** worker → `dlgResult` behind `dlgMx`, drained by
  `cc_open_dialog_poll`;
- the **console** itself is mutexed because build/dialog workers log into it.

Audio is *not* threaded — the synth is pumped from the frame loop.

## Adding a new document type / editor

The pattern is uniform; follow an existing editor (paint is a good template):

1. Add a state struct and a `cc_<kind>_open/draw/save/free` quartet in a new
   `src/<kind>.c`, declared in `editor.h`. Keep any pure model (no raylib) in a
   separate `<kind>core.c` so it can be unit-tested headlessly.
2. Add a `CC_DOC_<KIND>` value to `CcDocType` and a field to `CcDoc` in
   `editor.h` (heap-allocate if the struct is large, as `CcMusic` is).
3. In `tabs.c`: dispatch to it by extension in `cc_tabs_open`, draw it in
   `cc_tabs_draw`, and handle its dirty flag + save/free in `doc_close`,
   `cc_tabs_save_all`, and the tab-bar dirty check.
4. Give the tree an icon for the extension in `tree.c` (`node_icon`).
5. If it has a testable pure core, add a `tests/<kind>_test.c` and a rule to the
   `test:` target in the `Makefile`.

The `Makefile` globs `src/*.c`, so a new source file is picked up automatically.

## Autopilot (headless smoke testing)

Because the tool is normally interactive, it has a scripted autopilot driven by
CLI flags (parsed in `main`, executed at fixed frame numbers in the loop):

```sh
./crankcase --project ../template --build --run --shot smoke/out.png
./crankcase --project ../template --openfile ../template/source/main.lua \
            --type "playdate.gra" --shot smoke/out.png
```

`--openfile` opens a tab (frame 15), `--type` types text and triggers
completion (frame 45), `--build` builds (frame 30), `--run` launches the
Simulator ~30 frames after a good build, and `--shot` screenshots (via
`LoadImageFromScreen`, which avoids the macOS HighDPI double-scale bug in
`TakeScreenshot`) after the last step and exits. There are also
`--paint-demo`, `--map-demo`, `--music-demo`, `--sfx-demo`, and `--new-demo`
(opens the New-document modal, then creates + opens the file) exercisers.
Screenshots land in `smoke/` (scratch, git-ignored).

## Regenerating the autocomplete database

`tools/gen_apidb.sh` scrapes the installed SDK — Lua symbols from the doc
anchors in `Inside Playdate.html`, C API function-pointer names from the
`C_API` headers — and writes `src/apidb.h`. Re-run it after an SDK update:

```sh
PLAYDATE_SDK_PATH=~/Developer/PlaydateSDK tools/gen_apidb.sh
```

## Roadmap (backlog)

From `README.md`: interactive device serial console, routing LSP
completion/definition (diagnostics done), and a pixel-marquee select in the
paint canvas.

### Notes for a future maintainer (from a code review pass)

A conservative review surfaced items left **unfixed** on purpose (they change
behaviour or harden edge cases — out of scope for a polish pass):

- **`editor.c` — Up/Down closes the completion popup the same frame it
  navigates it.** In `handle_input`, `KEY_UP`/`KEY_DOWN` advance `matchSel`
  while `completing`, but also set `moved = true`, and the later
  `else if (moved) cc_complete_close(e)` then closes the popup — so popup
  navigation is effectively dead. Suppress the close (or don't set `moved`)
  when the key was consumed by completion.
- **`smf.c` — unbounded reads in the MIDI parser.** `rd_u8/u16/u32` advance
  `r->p` with no per-read `p < end` guard; a truncated/malformed track can read
  a few bytes past the exact-size `malloc`. Add bounds checks before shipping to
  untrusted files.
- **Unchecked `malloc`/`realloc` throughout** (`canvas.c` flood stack,
  `tilemap.c` grid_fill, `buffer.c` reserves/`push_edit`, `smf.c`, `paint.c`,
  `music.c` undo, `synth.c`, `sfx.c`). All are bounded by input-size caps so are
  hard to hit in practice, but the pattern is uniform and worth hardening.
- **`canvas.c cc_canvas_copy`** ignores a failed re-`init` on size mismatch,
  then `memcpy`s into a possibly-NULL `dst->px`.

A single safe cleanup **was** applied in this pass: the never-read `known`
out-parameter was dropped from `tilemap.c`'s static `pat_color` helper.
