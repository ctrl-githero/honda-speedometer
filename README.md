# Honda Speedometer

![Banner](banner.png)

**Honda fans, this one is for you.** A Honda Speedometer watchface for **Pebble Time 2 (emery, 200×228)** and **Pebble Round 2 (gabbro, 260×260)** — if you have (or just love) Honda, your dashboard now lives on your wrist. Drawn pixel-by-pixel at native resolution using only the 64 Pebble colors. The Round 2 layout is a native circular redesign, not a scaled square.

| Pebble Time 2 | Pebble Round 2 |
|---|---|
| ![Pebble Time 2](screenshot-emery.png) | ![Pebble Round 2](screenshot-gabbro.png) |

## Highlights

- **Notification double-blink:** both turn signals flash when a notification arrives — just like hazard lights. Delay, flash count, and pattern (both together / alternate left-right) are configurable.
- **Blinks even in Quiet Time:** in plugin mode (Android, notification permission required), the turn signals still flash when Quiet Time suppresses the popup.
- **Pointer jitter:** when the backlight comes on (raise wrist or press a button), the speedometer needle trembles 1–2° for 10 seconds, like a real gauge. On by default, can be turned off in settings.
- **Speedometer needle:** heart rate 40–200 bpm (red zone from 160) on Time 2, daily steps 0–15,000 on Round 2 — selectable in settings on both.
- **Fuel gauge needle = battery** level, red zone below 15%.
- Retro **LCD digital time**, 12/24-hour or follow system. Round 2 also shows the date up top.
- **Bluetooth connection icon** in the gauge area (can be turned off).
- **Themes:** indicator / gauge / logo-area backgrounds, frame line, stripe (gold, red, …) and clock colors; **custom logo text** (leave empty for the HONDA logo).
- Settings in **English / 中文 / 日本語** with live preview on the real dial image (round preview for Round 2).
- Supports notification partial display (unobstructed area): the dial compresses and keeps the time readable under the notification popup.

## What's new in v0.12.3

See [CHANGELOG.md](CHANGELOG.md). In short: native Round 2 support, pointer jitter on backlight, date on Round 2, steps value above the STEPS label, hidden pivots.

## Build

```sh
pebble build   # Pebble SDK, C + PebbleKit JS, emery + gabbro
```

## Support

If you like it: [Ko-fi](https://ko-fi.com/caliperman)

Pebble Store: https://apps.repebble.com/ea948f335bb1467aa652bdcd
