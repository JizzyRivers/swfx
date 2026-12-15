# swfx

a nexgen redux cook release. ur old flash games, in a lil off white crt, with a team resurgent sticker on it

## get it goin (windows)

- grab the zip off releases, unzip it anywhere u can write to
- run `swfx.exe`
- pick a swf in the file explorer, or drag the path in: `swfx.exe mygame.swf`
- no games come with it. bring ur own

## keys

- F1 crt overlay on/off
- F2 file explorer (amiga / c64 / green screen looks)
- F5 restart the game (in the explorer: download the whole folder)
- F9 screenshot
- F10 mute
- F11 or alt+enter fullscreen

## what works

- AS1 / AS2 flash, with sound
- windows fonts for swfs that dont carry their own
- network library support in the explorer. it ships blank, add `library=http://ur.server/folder/` to swfx.ini. xbhs one comes later
- old site locked games from web archives think theyre still on their site

## what dont

- AS3 (newer flash). scripts just dont run
- no video, no filters, saved games aint tested
- 160 swfs from my test pile load without crashin. that dont mean all 160 play right, i aint played em all
- xbox build is in `xbox/` but its behind windows and has no sound yet. not in this release

## build it

vs 2022 with the x86 c++ tools, python 3, then `python pc/build.py`

## credits and licences

gpl v3, see [LICENSE](LICENSE). who made what is in [NOTICE.md](NOTICE.md)
