# Immersive Animated Helmets

Walk into town and your character takes off their helmet and carries it under their left arm. Head back into the wilds and the helmet goes back on. You keep your armor bonuses either way.

Tap **H** in third person with your hands free to switch manually. [SkyUI](https://www.nexusmods.com/skyrimspecialedition/mods/12604) adds an optional settings menu where you can change the key and choose when the helmet comes off or goes back on.

**Skyrim Special Edition · 1.0.0 RC1**

[Plugin source](src/Plugin.cpp) · [Supported game versions](src/Versions.h) · [Tests](tests/)

This repository contains the source for `AnimatedHelmets.dll`. The full mod includes a separate ESP and menu script. To play, install [SKSE64](https://www.nexusmods.com/skyrimspecialedition/mods/30379) and [Address Library](https://www.nexusmods.com/skyrimspecialedition/mods/32444) for your version of Skyrim.

## Build the DLL

Use Windows x64, Visual Studio 2022 with C++ tools, and the Windows SDK with C++/WinRT. The script looks for Community by default. For another edition, set `VSROOT` to your Visual Studio installation folder.

1. Copy the `include` and `src` folders from [CommonLibSSE-NG](https://github.com/Zzyxz/CommonLibSSE-NG/tree/d4ee41104c391ac4e19093c97c3a76138bf6b55a/extern/CommonLibSSE) into `vendor\CommonLibSSE`.
2. Copy the same two folders from [spdlog 1.15.3](https://github.com/gabime/spdlog/tree/v1.15.3) into `vendor\spdlog`.
3. Run `build.cmd` from the repository root. The script creates `build\AnimatedHelmets.dll`.

To use existing dependency folders, set `COMMONLIB_SOURCE` and `SPDLOG_SOURCE`. Start with a clean `build` folder when changing dependencies. The repository includes [animation data for both skeletons](src/ElbowData.h).

## Test without launching Skyrim

Run `build.cmd test` to check animations, helmet visibility, location changes, and settings. This step only needs the Visual Studio tools.

For the two additional tests, set `AH_LIBRARY` to the folder containing the Address Library databases for all eight supported game versions.

- `build.cmd runtimes` checks the address tables.
- `build.cmd loadtest` loads the compiled DLL with simulated SKSE services. Build the DLL first and have Python 3 on your PATH.

These tests run outside the game. In-game testing of RC1 is still pending.

[Third-party notices](THIRD_PARTY_NOTICES.txt)
