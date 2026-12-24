# Specification — steady 30/60 fps

Status: approved 2026-12-24 (owner, in chat; finish all the way = auto-proceed)

## Goal

`720p30` and `720p60` deliver a steady 30 or 60 frames a second. Today the Linux host sends a
frame each time PipeWire delivers a buffer (`on_stream_process()` in
`linux/src/capture/tr_capture_pipewire.c`). The compositor does that only when the screen or the
cursor changes, so a still screen drops below 10 fps. Nothing limits the rate either: the format
offer allows up to 60 fps and cursor-only buffers send the last frame again.

## Requirements

1. With `720p30` or `720p60`, the host sends 30 or 60 frames a second, evenly spaced, whether or
   not the screen changes. When nothing changed it encodes the last frame again.
2. With `Data Saver` and `Native`, the rate stays variable, but never exceeds the chosen maximum.
   Changes arriving sooner are merged, and the last one is always sent.
3. Switching quality during a session changes the pacing without reconnecting. The live update
   (`POST /api/sessions/<id>/stream`) carries no quality today, so it gains an optional `preset`
   field with the same values as `POST /api/offer`.
4. The wlroots/Hyprland capture path follows the same two rules as the PipeWire path.

## Edge cases

- An older viewer sends no `preset` in a live update: pacing keeps its current mode.
- An older host ignores the new field: behaviour is as today.
- An encoder slower than the frame interval: late ticks are skipped, never queued, so delay does
  not grow.
- Screen off, locked session, capture stopped or format change: no repeats of a released buffer.
- No viewer connected: no encoding.

## Out of scope

- The Windows host.
- Frames lost on the network or dropped by the phone's decoder.

## Cost

A still screen is encoded at the full rate, so the host GPU and the phone use more power than
today in the two 720p modes. Repeated frames are small, so network use rises little.

## Acceptance

- Unit test of the pacer with a fake clock: 30 and 60 fps from no input, from 144 Hz input and
  from bursts; variable mode never above its maximum.
- Live check on this machine: `framesEncoded` over 10 s stays within 1 fps of 30 and of 60, on a
  still screen and while a video plays.
- Existing Linux and web tests pass.
