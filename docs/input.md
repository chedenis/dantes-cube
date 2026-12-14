# Input and camera (WS4)

## Layers

| Piece | Where | Notes |
| --- | --- | --- |
| `Window` (SDL3) | `engine/platform/src/platform_sdl.cpp` | Window, event pump, Vulkan surface. Falls back to the null window when SDL has no display (CI). |
| `InputRouter` | `engine/platform/src/input_router.*` (private) | Raw device events -> one `InputSnapshot` per player. No SDL, fully unit-tested. |
| `FirstPersonCamera` | `engine/client` | Yaw/pitch camera, Vulkan projection, `crosshairRay()` (the pick ray). |
| `DebugFlyCamera` | `tools/camera_sandbox` | Noclip camera for debugging. Real walking is `world::stepMovement` (WS8). |
| Camera sandbox | `tools/camera_sandbox` | `dc_camera_sandbox`: split-screen fly cameras over a debug line grid, drawn with SDL's 2D renderer until the Vulkan renderer lands. |

## Default bindings

| Action | Keyboard / mouse | Gamepad (positional; Xbox names) |
| --- | --- | --- |
| Move | W A S D | Left stick |
| Look | Mouse (while captured) | Right stick (squared response) |
| Jump | Space | South (A) |
| Crouch | Left Shift | East (B) |
| Sprint | Left Ctrl | Left stick click |
| Break | Left mouse | Left trigger |
| Place | Right mouse | Right trigger |
| PickBlock | Middle mouse | West (X) |
| Next / previous item | Wheel up / down | RB / LB |
| Inventory | E | North (Y) |
| Hotbar slot 1-9 | 1 - 9 | (RB / LB) |
| Drop held item | Q | (from the inventory screen) |
| Pause | Esc | Start |
| Debug overlay | F3 | Back / View |

While the mouse is free (not captured) and over the window, player 1's
snapshot carries `cursor` (framebuffer pixels) and `hasCursor`; menus such as
the inventory screen use it with Break/Place as left/right click.

Break and Place follow the frozen `Action` comments in `input.hpp`. Triggers
press at 50% and release at 35%. Keys are matched by scancode (physical
position), so WASD stays put on AZERTY and other layouts. When player 0 has
both a keyboard and a pad, the keys win for movement and both add to look.

## Which player gets which device

* Keyboard and mouse always drive player 1.
* Until the keyboard or mouse is used, the first gamepad also joins player 1
  (Steam Deck, couch play with pads only). Pads already plugged in at start-up
  are announced before any key press, so they take part in this.
* Otherwise each new pad takes the lowest free slot of players 2-4, then
  shares player 1 as a last resort. A fifth pad waits and joins the first slot
  that frees up. Unplugging a pad releases everything it held.
* Losing window focus releases every key and button, so nothing sticks after alt-tab.

## Steam Deck

Steam Input presents the Deck's controls as a standard gamepad, which joins
player 1. Touchscreen-generated mouse events never turn the camera. Wayland
desktops and the Deck's gamescope session run the SDL X11 backend; the vcpkg
`platform` feature builds SDL3 with X11, udev (gamepad hotplug) and Vulkan
only. Audio and native Wayland are not enabled yet.

## Camera sandbox

```
dc_camera_sandbox [--players N] [--frames N] [--autopilot] [--screenshot-dir DIR --screenshot-every N]
```

Click to capture the mouse, Esc to release it. Space and Shift (A and B on a
pad) rise and sink, Ctrl or the left stick click flies faster. Each view shows
its crosshair target: where the centre-screen pick ray meets the ground plane,
as a stand-in for `world::raycastVoxels` (WS2). `--autopilot` flies every
player on a script, for recordings and headless smoke runs under Xvfb.
