# bookcap

Turn books on screen, and audiobooks, into searchable PDFs.

bookcap is a Qt 6 / QML desktop app for Hyprland on Wayland. In **Book on
screen** mode it captures any single-page book or reader shown on screen —
Kindle Cloud Reader, Google Play Books, a PDF or a scanned-book viewer — turns
the pages for you, OCRs each page with Tesseract and merges everything into one
searchable PDF. In **Audiobook** mode it records the audio playing on your
computer, transcribes it locally with `voxtype` and typesets the transcript into
an A4 PDF with a real text layer. No network is used.

![bookcap](docs/screenshot.png)

## How it works

On launch bookcap asks **"What are you capturing?"** with two choices:

- **Book on screen** (<kbd>1</kbd>)
  1. Show the book in single-page view in any reader.
  2. Press <kbd>A</kbd> and drag a box around the page text. The screen freezes
     and dims while you select; <kbd>Esc</kbd> or right-click cancels.
  3. Choose how to turn pages: **Next button on screen** (<kbd>N</kbd>, then
     click the reader's Next arrow once — bookcap saves that point and
     left-clicks it after every page) or **Keyboard key** (Right arrow by
     default, or Page Down, Page Up, Space, Down arrow, J, P).
  4. Pick the output PDF path and OCR language (default `eng`), then press
     <kbd>Space</kbd>.

  bookcap hides itself, captures each page from the reader window's own buffer
  (with a screen-region fallback), waits for the page to settle, inverts
  dark-theme pages so the PDF looks like paper while leaving colour pages alone,
  runs Tesseract for a per-page PDF and text file, turns the page and repeats.
  It stops when a page does not change after a turn (the last page), when OCR
  recognises a Kindle-style end card ("you've reached the end", "before you
  go", "back to top", …), when stopped with <kbd>S</kbd> / <kbd>Space</kbd> or
  `bookcap stop`, or after 1500 pages. The pages are merged with `pdfunite`.

- **Audiobook** (<kbd>2</kbd>)
  1. Start playing the audiobook on this computer and pick the monitor audio
     source if you do not want the default one.
  2. Press <kbd>Space</kbd> to start recording the computer's audio output (not
     the microphone), then <kbd>Space</kbd> again or <kbd>S</kbd> to stop.
  3. The recording is split into 2-minute WAV chunks and each chunk is
     transcribed locally with `voxtype transcribe`. Pressing Stop during
     transcription finishes the current chunk and saves what was transcribed.
     The transcript is written to an A4 PDF (default
     `~/Documents/Audiobook transcript.pdf`).

## Shortcuts

Single-key shortcuts are disabled while a text field has focus. The in-app
help overlay (<kbd>?</kbd>) lists the same keys.

| Key              | Action                                                    |
| ---------------- | --------------------------------------------------------- |
| <kbd>1</kbd> / <kbd>2</kbd> | Choose Book on screen or Audiobook on the start screen |
| <kbd>A</kbd>         | Select the page area (Book on screen)                 |
| <kbd>N</kbd>         | Pick the on-screen Next button (Book on screen)       |
| <kbd>Space</kbd>     | Start scanning · start/stop audiobook recording       |
| <kbd>S</kbd>         | Stop the running scan or recording                    |
| <kbd>Esc</kbd>       | Back to the source choice                             |
| <kbd>?</kbd>         | Show the help overlay                                 |
| <kbd>Q</kbd>         | Quit                                                  |

## Requirements

bookcap runs on **Hyprland on Wayland** (built and tested on Hyprland 0.57 /
Omarchy). It uses `hyprctl`, `grim`, layer-shell and Hyprland's wlr
virtual-pointer protocol.

**Book on screen tools**

- `grim`, `wtype`, `tesseract` with language data (e.g. `tesseract-data-eng`),
  `pdfunite` from `poppler`, `imagemagick` (`magick`), `hyprctl` (Hyprland).
- `libnotify` for `notify-send` progress notifications.

**Audiobook tools**

- `parec` from `libpulse` (PulseAudio/PipeWire client tools), `ffmpeg`.
- `voxtype` (the `voxtype-bin` package) with at least one Whisper model in
  `~/.local/share/voxtype/models/*.bin` (for example `ggml-base.en.bin`).

**Build dependencies**

- Qt 6 base + declarative/quick, `layer-shell-qt` and `wayland`
  (`-lwayland-client -lLayerShellQtInterface`), built with `qmake6` + `make`.

The page-area selector is built in (a layer-shell overlay on every monitor).
`bookcap check` lists anything missing;
`bookcap check --json` reports `ok`, `hyprland`, `missing` and `audioMissing`.

## Build and install

```sh
bin/build      # qmake6 + make into build/ (binary and resources in one executable)
bin/test       # QtTest offscreen tests
bin/install    # makepkg -fsi in pkgbuild/ (needs sudo)
```

`bin/install` installs `/usr/bin/bookcap`, the launcher entry
`/usr/share/applications/bookcap.desktop` and the icon, so bookcap shows up in
the app launcher next to the other Omarchy apps. Running `bin/build` and
`./build/bookcap` is enough to try it without installing.

## Command line

```sh
bookcap                                         # open the GUI
bookcap check [--json]                          # verify tools (ok, hyprland, missing, audioMissing)
bookcap stop                                    # stop a scan or recording
bookcap assemble <session-dir> <output.pdf> [--json]  # rebuild a PDF from a session
bookcap click <x> <y>                           # left-click at a screen position
bookcap drag <x1> <y1> <x2> <y2>                # drag the pointer between two positions
bookcap help
bookcap version
```

`click` and `drag` drive Hyprland's wlr virtual pointer, so they need no root.

Book-on-screen sessions are kept in `~/.local/state/bookcap/<timestamp>/` as
`capture-####.png`, `page-####.pdf`, `page-####.txt` and a combined
`book.txt`. Audiobook sessions live in
`~/.local/state/bookcap/<timestamp>-audio/` with `transcript.txt`. That makes
it possible to fix an OCR mistake, re-assemble, or re-run OCR with another
language later.

Settings live in `~/.config/bookcap/config.json`: `area`, `turnMode`,
`turnKey`, `clickPoint`, `output`, `language`, `audioOutput` and
`audioSource`. A second launch does not start another copy; it focuses the open
window.

## Limitations

- The selected page area must lie inside one window.
- Only single-page view is supported: no two-page spreads, continuous scrolling
  or comic layouts.
- The reader window must stay put and visible while scanning. Do not move it,
  change the zoom or change the layout during a scan.
- In click-driven scans the pointer is moved after every page (and restored
  afterward), and the Next button is assumed to stay at the same screen
  position.
- OCR end-card detection is heuristic, so some books need <kbd>S</kbd> to stop.
- Audiobook mode transcribes only after you stop recording, and accuracy is
  limited by the installed voxtype model and language (`base.en` is English).
- No DRM is bypassed. Use bookcap only for books you are allowed to copy.
- Not affiliated with Amazon or Google.
