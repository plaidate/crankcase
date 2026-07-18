# Crankcase

> Part of **[plAIdate](https://plaidate.github.io)** — AI-built 1-bit games, ports, and engines for the Playdate.

A cross-platform IDE shell for Playdate development, built with raylib + raygui
in a Playdate LCD theme (paper `#B0AEA7`, ink `#322F28`, accent `#FFC500`).

See **[DEVGUIDE.md](DEVGUIDE.md)** for the architecture, the module map, the
build setup (including the macOS 26 GLFW/raylib patch caveat), how to add a new
editor, and the current status + roadmap.

**M0**: project tree, image viewer, build (`make` if the project has a
Makefile, else `pdc source <name>.pdx`), simulator launch
(`open <Simulator.app> --args <pdx>` — the SDK 3.0.6-safe form), threaded
build console.

**M1** (current): code editor — tabs, editing with undo/redo (cmd+Z /
cmd+shift+Z), clipboard (cmd+C/X/V), select-all, word/line/doc movement,
mouse selection, auto-indent, save (cmd+S, and auto-save on Build), Lua/C
syntax highlighting, and offline Playdate API autocomplete (1,480 symbols
generated from the SDK docs by `tools/gen_apidb.sh`; Tab/Enter accepts,
arrows navigate, Esc closes). Unicode input and multi-cursor: see M10.

**M2** (current): 1-bit paint editor — opening any `.png` gives pencil / line /
rect / filled rect / ellipse / flood fill with black/white/transparent
"colors", 1/2/4/8 px brushes, and an 8×8 pattern palette (checker, 25%/75%,
dots, lines, hatches, weave, bricks) applied `gfx.setPattern`-style. Wheel
zooms around the cursor (50%–3200%), right-drag pans, grid appears at ≥8×,
transparency renders as a checkerboard, cmd+Z/shift+Z undo/redo (64 snapshot
levels), cmd+S saves RGBA PNG the way pdc expects (alpha 0 = transparent).
Files named `*-table-w-h.png` get the imagetable treatment: yellow cell grid
plus a side panel playing the frames at an adjustable fps, with frame reorder and
onion skin (M7). Not yet: marquee select, copy/paste.

**M3** (current): tile map editor for the Tiles engine's string-grid format.
Any Lua file containing runs of same-width quoted string rows (room
interiors, arenas, 16×16 string art) gets a **Map** toggle in the tab bar.
Cells render with shades from the game's `Tiles.def` patterns (scanned from
sibling .lua files), solid tiles get borders, and the palette collects def
chars plus everything used in the block. Stamp/rect/fill tools (middle-click
eyedropper), wheel zoom, right-drag pan, and prev/next navigation across all
grid blocks in the file. Edits rewrite the string literals in the buffer —
rows written as constants (relic's `E,`) materialize into literals on first
edit — so undo, dirty markers, cmd+S, and auto-save-on-Build all just work,
and round-tripping is byte-exact.

**M4** (current): music editor — opening a `.mid` gives a piano roll
(C1–C7, 16th-note snap, bar/beat ruler) with per-track editing: click adds a
note at the selected length (1/16…1 whole), click removes, the piano-key
column auditions pitches. Tracks map to the midiplayer GM-lite bank
(lead/pluck/pad/organ/bass/drums) — the patch button cycles, +track/-del
manage parts, and play (space) renders the song through a desktop port of
those exact ADSR recipes and drum kit over raylib audio, with a moving
playhead. Files save as format-1 SMF at 480 TPQN with the patch name in the
track-name meta and drums on channel 10 — the exact conventions
`playdate.sound.sequence` + midiplayer expect, so a song auditioned here
plays on device unchanged. cmd+Z undo, cmd+S save, tempo ±5 bpm.
Not yet: multi-note selection, copy/paste.

**M5** (current):
- **Font editor** — `.fnt` files open as a glyph grid rendered from the
  companion `-table-w-h.png`, with per-glyph advance width and tracking
  controls, kerning-pair count, a live sample line, and an "edit glyph PNG"
  button that jumps into the paint editor. Saves the .fnt preserving the
  glyph order (watch-out honored: `-<TAB>7` is the hyphen glyph, not a
  comment).
- **SFX designer** — toolbar SFX button opens a sfxr-style tab: seven
  presets (pickup/laser/explosion/powerup/hit/jump/blip), five waves,
  attack/sustain/decay/freq/slide/vibrato/duty sliders, randomize, instant
  audition, waveform display, and one-click export as 44.1k 16-bit mono WAV
  into the project (with a size readout for the sound budget).
- **Find/replace** — cmd+F in the code editor (prefills from the
  selection): Enter = next (wraps), cmd+Enter = replace + next, plus
  next/replace/all buttons; Tab switches fields, Esc closes.
- **Import dithering** — PNGs now import through a Bayer 4×4 ordered
  dither, so grayscale/color art lands with the Playdate look instead of a
  hard threshold (pure black/white pixels are unaffected).

**M6** (current): creation & polish —
- **New document** (toolbar **New**): create a source **File** (an empty buffer,
  written on cmd+S / Build), a 1-bit **Image** (plain W×H, or an imagetable given
  cell + grid dimensions — saved as a blank transparent PNG named
  `name-table-w-h.png`), or a **Song** (a fresh 120 bpm one-track `.mid`). Each
  lands in the project's `source/` (or root) and opens straight into its editor.
  A modal, dimmed backdrop; Esc/Cancel dismiss, Enter/Create confirms.
- **Horizontal scroll** in the code editor: long lines no longer clip — the view
  follows the cursor, shift+wheel and trackpad-x scroll sideways, and a
  horizontal scrollbar appears when the widest visible line overflows.
- Autocomplete database **regenerated for SDK 3.1.0** (1,480 symbols; now covers
  `exitToLauncher`, `getLocalizedText`, `network.https`, the `bitcrusher`
  depth/downsampling setters, `getPowerStatus`, `markDirtyRect`, …).

**M7** (current): deeper editors —
- **Music** piano roll: click a note to select it, **drag its body to move**
  (snapping tick + pitch) or **its right edge to resize**, Backspace/Delete to
  remove; **Up/Down nudge the selected note's velocity** and notes render as
  bars whose height tracks velocity; a **loop** toggle wraps playback at the
  song's end.
- **Paint** imagetables: step frames with `<`/`>`, **reorder** them by swapping
  with a neighbour (`move <`/`>`), and toggle **onion skin** to ghost the
  previous and next frames behind the one you're viewing.

**M8** (current): shipping —
- **pdxinfo editor**: opening a `pdxinfo` file gives a labelled form (name,
  author, description, bundleID, version, buildNumber, imagePath) instead of raw
  text — with a reminder that **buildNumber must climb** for a sideload to
  update in place.
- **Launcher assets**: that form lists `card.png` (350×155), `icon.png` (32×32),
  and `launchImage.png` (400×240) with present/missing status and stamps
  correctly-sized blank PNGs into `source/launcher/` (setting
  `imagePath=launcher`), so the launcher card is never silently dropped.
- **Device**: the toolbar **Device** button finds a connected Playdate
  (`/dev/cu.usbmodemPDU*`), mounts its data disk, and copies the built `.pdx`
  into `Games/` (eject the disk to launch it). No device → a clear prompt.

**M9** (current): code-editor power —
- **Find in project** (cmd+shift+F): scan every text file in the project and
  scroll the `file:line` results; Enter or a click jumps straight to the match.
- **Go to definition** (cmd+G): jump to where the identifier under the cursor is
  defined (a `function` / `local` / assignment, searched across the project).
- **Undo coalescing**: a burst of typing now undoes as a single step — a cursor
  move, delete, or newline starts a new group — instead of one char at a time.

**M10** (current): power features —
- **Full Unicode input** — the code editor stores, moves, and deletes by
  codepoint and bakes an extended glyph atlas (Latin accents, Greek, dashes,
  common symbols) so typed Unicode renders (glyphs the font lacks fall back).
- **Multi-cursor** — cmd+click adds/removes a caret; cmd+D selects the word then
  adds the next occurrence; typing, Tab, Backspace, and Delete apply at every
  caret as a single undo; Esc collapses.
- **Multi-select + copy/paste** — shift-drag a marquee over piano-roll notes
  (cmd+C/X/V, group move + velocity, Backspace deletes the set) and copy/paste
  frames in imagetables.
- **Resizable tabs** — the open-document list grows on demand (no 16-tab cap).
- **Lua LSP** — on opening a `.lua` file, lua-language-server is launched and its
  live diagnostics show as gutter markers + underlines (needs
  `brew install lua-language-server`). Completion stays on the offline apidb.

Run `make test` for the headless buffer + canvas + grid + SMF unit tests.

## Build

Requires raylib (`brew install raylib`) and the Playdate SDK
(`PLAYDATE_SDK_PATH` or `~/.Playdate/config`).

```sh
make
./crankcase --project ../template
```

## Autopilot (smoke testing)

```sh
./crankcase --project ../template --build --run --shot smoke/out.png
./crankcase --project ../template --openfile ../template/source/main.lua \
            --type "playdate.gra" --shot smoke/out.png
```

`--openfile` opens a tab at frame 15, `--type` types text at frame 45 (and
triggers completion), `--build` builds at frame 30, `--run` launches the
simulator after a good build; `--shot` screenshots after the last step and
exits.

## Roadmap (backlog)

interactive device serial console · LSP completion/definition routing (diagnostics
done) · pixel-marquee select in the paint canvas.

![Crankcase — code editor open on a Playdate Lua project](screenshot.png)
