# SPDX-License-Identifier: GPL-3.0-only
/c/ProgramData/RXDK/tools/Rxdk.Cli.exe build --project-root "$(cygpath -w "$(pwd)")" --configuration Release > xbox/build.log 2>&1; echo $?; grep -E "error:|undefined|duplicate" xbox/build.log | sed 's/.*SwfX.//' | head -15; grep -E "^build" xbox/build.log | tail -2
