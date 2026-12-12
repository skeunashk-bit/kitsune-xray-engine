# Kitsune X-Ray Engine

64-bit engine for S.T.A.L.K.E.R.: Shadow of Chernobyl 1.0006, based on [OGSR Engine](https://github.com/OGSR/OGSR-Engine),
with modding tools and a live bridge to Kitsune X-Ray Studio.

## Kitsune additions
* **In-game editor (Shift+F10)** - OGSR editor plus Kitsune windows:
  * **Lua Console** - run Lua in the game, helpers `pos() tp() spawn() give() near() obj() reload()`.
  * **Inspector** - online objects and A-Life objects: search, details, teleport, delete.
  * **Level Editor** - spawn any section at the crosshair, move/delete objects, save a layout,
    patrol paths and A-Life objects drawn over the game.
  * **Lua Debugger** - breakpoints, step into/over/out, locals, eval (controlled from Studio while the game is stopped).
  * **Hot Reload** - changed `*.script` and `*.ltx` files are reloaded automatically.
* Live bridge with Kitsune X-Ray Studio (`<app data>\kxr\`), also in the main menu.
* Console commands `kxr_lua`, `kxr_reload`, `kxr_status`.
* `bin\XR_3DA.exe` launcher: Steam starts this engine; hold Shift to start the original one.
* Early boot log `bin_kxr\kxr_boot.log` with crash address.

Every push to `main` is built by GitHub Actions (Visual Studio 2022) and published as a release.

License: see LICENSE.md (GSC Game World / OGSR, non-commercial).
