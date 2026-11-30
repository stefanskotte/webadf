# Boot menu look: colours, fields and an icon layout (wifirom#8, #7, #13) — design

**Owner's request (2026-11-30):** "#8 boot menu look; #7; #13". The owner went to bed with "keep building and push,
commit and merge as you see fit", so every call below is mine, stated so it can be corrected.

## What exists
- The boot menu (banner/menu.S + adapter menu_model/menu_render/menu_run) is a 640x200 hires, 2-bitplane screen in the
  Kickstart 2.0 Early Startup look. The adapter renders the planes into the ROM table; the 68000 copies them into the
  32 KB of chip RAM it backed up. Colours are fixed in menu.S: COLOR00 $AAA grey, 01 $000 black, 02 $FFF white, 03 $68B
  blue (menu_render.h MENU_COL_*).
- The menu config blob (menu_config.h) is 'WMN2', or 'WMN3' when the long reset's hold isn't the default.

## #13 (hires): already met
The menu is hires 2 planes (4 colours, the Workbench 2/3 look), which is #13's proposal; the quick-switch banner went
hires in #23. No lores variant is built (call: hires reads better on every display tried, and a lores copy of every
layout doubles the renderer for no gain). #13 closes with this note.

## #8: the look, set from the web app
Board settings → Boot menu gains a **Look** part:
- **Layout:** List (today's) or Icons (#7, below).
- **Colours:** four, the Amiga's 12-bit palette (4 bits a channel), named for their role: Background (COLOR00),
  Text (01), Light (02: bevel highlights, highlighted text), Accent (03: the highlight bar, the title bar). Presets:
  "Kickstart 2.0" (default: $AAA $000 $FFF $68B), "Workbench 1.3" ($05A $FFF $002 $F80), "Dark" ($222 $CCC $FFF $47C),
  and Custom (four colour pickers, rounded to 12-bit).
- **Show:** the notes column (list layout), the key hints line. Both on by default.
- A **live preview** at the Amiga's resolution (640x200, shown with the Amiga's pixel aspect), drawn by a TypeScript
  port of the adapter's renderer, with the board's real ROM list and names.

Not in this round (calls): per-image icons or custom-drawn icons (#8 mentions them; every icon is the ROM chip with its
version printed on it, as the card's art), the quick-switch banner's colours (it keeps its blue), input remapping, and a
free-form layout editor (#8's "text lines, order, alignment"): two layouts and four colours cover the asks without a
layout language on the adapter.

## #7: the icon layout (option B, in hires)
Same screen, planes and chip RAM as the list (no new RAM: call). Top to bottom:
- the title bar (as the list);
- a row of up to **4 icon cells** of 152 px (a 64x40 px DIP chip drawn in the four colours, the Kickstart version on
  the chip's label, e.g. "3.1", or "ROM" for a non-Kickstart image; its name below in up to two centred lines of 18
  characters; ★ for the default and ▸ for the running image as in the list's marker column);
- the highlighted cell framed (a 2 px box in Accent, the name in Light on Accent);
- scroll arrows left and right of the row when images are off screen that way (a click scrolls one cell);
- the buttons Boot, Set default, Cancel in a row under the icons;
- the status line (countdown, or "ROM n of m") and the key hints, as the list.
- Keys: Left/Right step (Up/Down too, so the PiKVM's habits carry over), 1-9 pick, Return/Enter boot, Esc cancel, D set
  default, K and the folder as the list. A click on an icon highlights it, a second click within MENU_DOUBLE_MS boots;
  the buttons and arrows do what they say.
- The ROM: folder row becomes a folder icon at the end of the row; entering the folder shows the folder in the **list**
  layout (call: a library of dozens of ROMs pages better as a list), and Back returns to the icons.

## Formats
- **Config 'WMN4':** 'WMN3' plus, after the hold byte: u8 layout (0 list, 1 icons), u8 show (bit 0 notes, bit 1 key
  hints; others 0), 4 x u16 colours little-endian (each <= 0x0FFF). build writes the lowest version that holds the
  config: 'WMN2' when hold and look are default, 'WMN3' when only the hold differs, 'WMN4' when the look differs (the
  hold byte is then always present). Older adapters refuse 'WMN4', so a board on older firmware keeps its old config.
  In-place readers for the run (menu_config_blob_look or similar) as the hold's.
- **menu.S:** the four colours become parameters the adapter writes (menu_layout.h MP_*), loaded where the fixed values
  are today; the boot menu's golden render and behaviour are unchanged for the default look.
- **Main board job `menu`:** optional `L` (0/1), `S` (show bits), `P` ([4 numbers 0-4095]); absent = default. Console
  `rom menu-get` prints the look.
- **Web:** `devices.rom_menu` gains optional `look: { layout, show, colours }`, stored only when not the default; the job
  sends L/S/P only when not the default.

## Proof
- Host tests: config round trips and refusals for 'WMN4' and the version choice; the model's icon navigation, clicks
  and scrolling; a golden render CRC for the icon layout (several cases: 1, 4, 7 images, the folder icon, a highlight
  past the screen); the list's golden unchanged; colours reaching the program's parameters.
- The TS renderer is checked against C: the C host test writes fixtures (inputs and the planes' CRC-32 per case) that a
  vitest reads; the TS port must produce identical planes. The built-in 8x8 font is generated into TS from
  menu_font8.h by a script, and a test checks it is current.
- WinUAE model builds and shows the icon layout; bench on the A500+ via the PiKVM.
</content>
</invoke>
