# swfx

a nexgen redux cook release. ur old flash games, in a lil off white crt, with a team resurgent sticker on it

## get it goin (windows)

- run `swfx.exe`
- pick a swf in the file explorer, or `swfx.exe -- mygame.swf`
- no games come with it. bring ur own

## keys

- just start typin to search, backspace erases, left n right jump by letter
- enter open, backspace up a folder
- ctrl+T changes the look (amiga / c64 / green screen), ctrl+C turns the monitor off n on
- tab leaves a game
- esc is the engine menu
- gamepad: left stick / dpad are arrows, right stick moves the pointer, A or right trigger clicks, B is space, X is enter, back leaves a game

## original xbox

there is a xbox zip too (`swfx-0.3.0-xbox.zip`). copy the folder to the console, like `F:\Homebrew\SwfX`, n launch `default.xbe`. put ur swfs anywhere on a drive, the file explorer lists the drives. it plays on the pad, and Y n black n white open the same menus as the keys do

- left stick / dpad are arrows, right stick moves the pointer, A clicks, B is space, X is enter, back leaves a game
- black opens the controls menu, pick twin stick or point n click or arrows etc, its remembered per game
- the library works there too, put `swfx.ini` next to `default.xbe` with `library=http://ur.server/folder/`
- there is a swfx.log next to the xbe with how long each frame took

its a 733mhz pentium 3, so be nice. light games run fine. big vector games like the last stand run at about 2 thirds speed, tiny speckle triangles get left out to help that. no windows fonts on it, so swfs that dont carry their own text show no text

## network library

it ships blank. make a `swfx.ini` next to `swfx.exe` with

`library=http://ur.server/folder/`

n it shows up top of the file explorer. any web folder with nginx autoindex on will do. picked swfs get saved in `library/`, ctrl+G (or X on a pad) grabs the whole folder, backspace stops it

## what works

- AS1 / AS2 flash, with sound
- windows fonts for swfs that dont carry their own
- old site locked games from web archives think theyre still on their site
- network library, see below

## what dont

- AS3 (newer flash). scripts just dont run
- no video, no filters, saved games aint tested
- really heavy vector art runs slow
- 159 of 160 swfs from my test pile run without crashin, the other ones just crawlin. that dont mean they all play right, i aint played em all

## build it

vs 2022, cmake, git n python 3, then `python build.py`. it lands in `dist/SwfX`. for the xbox its rxdk, cmake n ninja, then `python xbox.py http://ur.server/folder/` and it lands in `dist/SwfX-xbox`

## credits and licences

gpl v3, see [LICENSE](LICENSE). who made what is in [NOTICE.md](NOTICE.md)
