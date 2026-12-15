# Notices

SwfX is free software under the GNU General Public License, version 3. See [LICENSE](LICENSE).
The source for every release is at https://github.com/JizzyRivers/swfx.

## Nexgen Redux
SwfX is built on the Nexgen Redux engine by Team Resurgent: EqUiNoX, HoRnEyDvL and RetroMura
(https://github.com/Team-Resurgent/NexgenRedux, the `nexgen/` submodule, at commit 94f7398). It is **modified** by
`native/nexgen.patch`: a hook for native script functions and no per-frame vertex limit on Direct3D 11. The engine and the
libraries it brings keep their own terms (in `nexgen/engine/third_party/`, and in `licenses/` in the release zip).
Team Resurgent agreed to SwfX shipping the engine in a GPL v3 release.

## Third-party code
| Part | Where | Terms |
|---|---|---|
| gameswf / tu-testbed, by Thatcher Ulrich and others; fork by killerdevildog at commit 6385d75. **Modified.** | `gameswf/` | Public domain, see `gameswf/COPYRIGHT` |
| zlib 1.4, by Jean-loup Gailly and Mark Adler. Unmodified, library files only. | `third_party/zlib/` | zlib licence, `third_party/zlib/LICENSE` |
| libjpeg 9f, by the Independent JPEG Group. Unmodified, library files only; `jconfig.h` is their `jconfig.vc`. | `third_party/jpeg/` | IJG licence, `third_party/jpeg/README` |
| minimp3, by lieff | `third_party/minimp3/` | CC0 |

This software is based in part on the work of the Independent JPEG Group.
