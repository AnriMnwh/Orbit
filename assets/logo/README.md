# The Orbit logo and Metro design language

Everything in this folder except this note is written by
`python3 tools/gen_logo.py --brand`. Change the constants at the top of that
script and run it again rather than editing the generated files.

## The mark

A flat, square-capped 270° geometric ring in monochrome ink with a sharp
diamond satellite sitting in its top-left gap in the active Metro accent. No
gradients, no soft shadows.

| File | Use |
| --- | --- |
| `orbit-mark.svg` | The mark on pure black (`#000000`) |
| `orbit-mark-on-light.svg` | The mark on pure white (`#FFFFFF`) |
| `orbit-mark-mono.svg` | Single colour, for stamping or tinting |
| `orbit-icon.svg` | Flat Metro square app icon |
| `orbit-lockup.svg`, `orbit-lockup-on-light.svg` | Mark beside lowercase `orbit` in Selawik Light |
| `png/orbit-icon-512.png` | App store icon |
| `png/orbit-mark-1024.png`, `png/orbit-mark-on-light-1024.png` | Transparent marks |
| `png/orbit-lockup.png` | Dark lockup |
| `android/ic_launcher.xml` | Adaptive icon (`res/mipmap-anydpi-v26/`) |
| `android/ic_launcher_foreground.xml`, `_background.xml`, `_monochrome.xml` | Adaptive icon layers (`res/drawable/`) |
| `android/ic_stat_orbit.xml` | White 24 dp status/notification icon |

On the watch the same mark powers the boot screen via two compact A8 alpha
masks (`main/assets/gen/logo.c`) tinted live to the active theme and accent.

## Colours

| Name | Dark | Light | Where |
| --- | --- | --- | --- |
| Ground | `#000000` | `#FFFFFF` | Watch (AMOLED), Android, Web |
| Surface | `#141414` | `#F2F2F2` | Neutral Live Tiles, groups |
| Surface, raised | `#222222` | `#E2E2E2` | Tracks, pressed states |
| Line | `#333333` | `#CCCCCC` | 1 px hairline dividers |
| Text | `#FFFFFF` | `#000000` | Primary typography |
| Text, dim | `#9A9A9A` | `#555555` | Secondary copy |
| Good / warn / bad | `#00A300` / `#F0A30A` / `#E51400` | same | Status only |

Orbit uses a **strict single user Metro accent** synced across Watch, Android,
and Web (`Settings > Display`, or `cfg` `accent` over BLE):

| 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Magenta `#E6007E` | Orange `#FA6800` | Cyan `#1BA1E2` | Lime `#A4C400` | Cobalt `#0050EF` | Crimson `#E51400` | Teal `#00ABA9` | Amber `#F0A30A` |

Always-on Display (AoD) remains pure `#000000` in both Dark and Light themes.

## Typography

**Selawik** (`assets/fonts/`, SIL Open Font License — Microsoft's open-source
metric twin of Segoe UI) across Watch, Android, and Web:

- **Lowercase page & pivot headers**: Selawik Light (`start`, `apps`, `music`, `settings`).
- **Tracked uppercase kickers**: Selawik Semibold (`ORBIT`, `NOW PLAYING`, `SETTINGS`).
- **Sentence case body & rows**: Selawik Regular / Semibold.

## Geometry

- Strict `0 px` / `0 dp` corners on tiles, cards, buttons, rectangular WP8/10
  toggle switches, inputs, and linear progress bars.
- Classic 2 px ringed circular icon buttons are reserved strictly for compact
  Windows Phone App Bar transport/action buttons.
- Icons sit on a 24-unit grid with flat square-capped geometric strokes.
