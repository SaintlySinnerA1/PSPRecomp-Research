# Ghidra scripts

Headless Ghidra is used as a second, independent view of the game code: to
check that the function names in `profiles/<game>/re/` describe what each
function does (see `profiles/codedarms/re/README.md`).

## Setup (tested 2026-12-09)

- Ghidra 12.2 (https://github.com/NationalSecurityAgency/ghidra), Apache 2.0.
- The Allegrex (PSP CPU) processor extension: `ghidra-allegrex`
  (https://github.com/kotcrab/ghidra-allegrex), Apache 2.0, installed under
  `Ghidra/Extensions/`.
- **Java 25 or newer.** Ghidra 12.2 rejects Java 21; with no supported JDK its
  launcher waits for keyboard input, so a background run hangs. We use
  Eclipse Temurin 25.
- If script runs fail with Felix "The data file must be inside the data dir",
  move Ghidra's settings folder out of AppData by adding this line to
  `support/launch.properties`:
  `VMARGS=-Dapplication.settingsdir=C:/dev/tools/ghidra_settings`
  (forward slashes: a `\t` in the path becomes a tab).

Nothing Ghidra produces from a game (project folders, exports containing game
code) may be committed. Keep the project outside the repository.

## Running

```
JAVA_HOME=<jdk25> support/analyzeHeadless.bat <project dir> <name> \
  -import <BOOT.BIN> -overwrite -scriptPath <repo>/tools/ghidra \
  -postScript CountFunctions.java -max-cpu 5 < /dev/null
```

`CountFunctions.java` is a smoke test: it prints the processor and the number
of functions found. Coded Arms: `Allegrex:LE:32:default`, 5,689 functions.
Ghidra loads the relocatable BOOT.BIN at address 0; our tools use the PSP
load address 0x08804000, so add that offset when comparing addresses.
