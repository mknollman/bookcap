# bookcap

Turn the pages of a web book reader into one searchable PDF.

bookcap drives Kindle Cloud Reader in a browser: it captures the page, runs
Tesseract over it, presses <kbd>→</kbd> to turn the page, and repeats until the
book ends. The result is a single PDF where every page is the original image
with an invisible text layer, so it can be searched, copied and selected.

![bookcap](docs/screenshot.png)

## How it works

1. Open the book in Kindle Cloud Reader in page view.
2. Press <kbd>A</kbd> and drag a box around the book page. bookcap remembers the
   area and shows a preview of what it will capture.
3. Choose where the PDF goes and press <kbd>Space</kbd>.

bookcap then hides itself, focuses the reader window, and works through the
book. Each page is captured from the reader window's own buffer, so the app
window, notifications and other windows never end up in the PDF. Kindle's dark
theme is inverted automatically to give a paper-like page; covers and
illustrations keep their colours. A page that turns out identical to the
previous one, or OCR text that looks like Kindle's "You've reached the end of
this book" card, ends the scan.

Progress and timing are shown in the window; the window comes back when the scan
finishes, with **Open PDF** and **Show captures** buttons.

## Keys

| Key          | Action                                   |
| ------------ | ---------------------------------------- |
| <kbd>Space</kbd> | Start scanning / stop the running scan |
| <kbd>S</kbd>     | Stop the running scan                  |
| <kbd>A</kbd>     | Select the page area again             |
| <kbd>?</kbd>     | Show the help overlay                  |
| <kbd>Q</kbd>     | Quit                                   |

## Requirements

- Hyprland (Wayland). Window focus, floating and capture use `hyprctl` and
  `grim`; legacy and Hyprland 0.56+ Lua dispatchers are both supported.
- `grim`, `slurp`, `wtype`, `tesseract` (with your language data), `pdfunite`
  from `poppler`, and `imagemagick`.
- Qt 6 (base + declarative) to build.

`bookcap check` lists anything that is missing.

## Build and install

```sh
bin/build      # qmake6 + make into build/
bin/test       # Qt tests (no display needed)
bin/install    # makepkg -fsi, installs the app with its launcher entry
```

Installing adds `/usr/share/applications/bookcap.desktop`, so bookcap shows up
in the app launcher next to the other Omarchy apps. Running `bin/build` and
`./build/bookcap` is enough to try it without installing.

## Command line

```sh
bookcap check [--json]                  # tool availability, for scripts
bookcap stop                            # stop a scan from a terminal
bookcap assemble <session> <out.pdf>    # rebuild the PDF from a session
bookcap help
bookcap version
```

Sessions are kept in `~/.local/state/bookcap/<timestamp>/` as
`capture-####.png`, `page-####.pdf`, `page-####.txt` and a combined
`book.txt`. That makes it possible to fix an OCR mistake, re-assemble, or
re-run OCR with another language later.

Settings live in `~/.config/bookcap/config.json` (page area, output path,
language). A second copy of bookcap will not start while one is already running;
it just brings the open window forward, since two scans would fight over the
same keyboard.

## Limitations

- Capturing a book is a screen capture: the reading area has to stay visible and
  still while the scan runs. Don't move the reader window, change the page zoom
  or the theme mid-scan, and leave the page area inside the reader window.
- The reader must be on the current workspace (or on any workspace Hyprland can
  focus by itself). bookcap re-focuses the reader before every page turn and
  stops rather than typing into the wrong window.
- Only page view works. Continuous scroll, two-page spreads and comic layouts
  are not handled.
- The browser's own UI is only excluded if it is outside the selected area;
  keep the box around the page text.
- Kindle end cards are detected, but a book that ends without one needs
  <kbd>S</kbd> to stop.
- No DRM is bypassed and nothing is decrypted: bookcap only records pages that
  the reader already displays, so use it for books you are allowed to copy.

Not affiliated with Amazon.
