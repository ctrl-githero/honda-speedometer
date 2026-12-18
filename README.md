# Honda Speedometer

![Banner](banner.png)

**Honda fans, this one is for you.** I made a Honda Speedometer watchface for **Pebble Time 2 (emery, 200×228)** — if you have (or just love) Honda, your dashboard now lives on your wrist. Drawn pixel-by-pixel at native resolution using only the 64 Pebble colors.

![Pebble Time 2 — gold stripes](screenshot-emery-gold.png)
![Pebble Time 2 — red stripes](screenshot-emery-red.png)

## Highlights

- **Notification double-blink:** both turn signals flash when a notification arrives — just like hazard lights. Delay, flash count, and pattern (both together / alternate left-right) are configurable.
- **Blinks even in Quiet Time:** in plugin mode (Android, notification permission required), the turn signals still flash when Quiet Time suppresses the popup.
- **Speedometer needle = heart rate** 40–200 bpm (red zone from 160), or **daily steps** 0–15,000 — selectable in settings.
- **Fuel gauge needle = battery** level, red zone below 15%.
- Retro **LCD digital time**, 12/24-hour or follow system.
- **Bluetooth connection icon** in the gauge area (can be turned off).
- **Themes:** indicator / gauge / logo-area backgrounds, frame line, stripe (gold, red, …) and clock colors; **custom logo text** (leave empty for the HONDA logo).
- Settings in **English / 中文 / 日本語** with live preview on the real dial image.
- Supports notification partial display (unobstructed area): the dial compresses and keeps the time readable under the notification popup.

## Build

```sh
pebble build   # Pebble SDK, C + PebbleKit JS
```

## Support

If you like it: [Ko-fi](https://ko-fi.com/caliperman)

Pebble Store: _link after publishing_

> This release is for Pebble Time 2 (emery) only. Round 2 support is in development and not included yet.
