<img width="1920" height="1037" alt="image" src="https://github.com/user-attachments/assets/02e69a21-3169-480f-818e-50655d20b500" />

# LCE UI Editor

An editor for the UI files used by Minecraft: Legacy Console Edition. It opens and saves both **FUI** and **SWF** files.

this uses ai but it works very well no slop but ai

Created by [ByteBukkit](https://github.com/bytebukkit).

## Features

- Open `.fui` and `.swf` files directly, or from inside `.arc` archives
- Imported skin libraries are resolved, with nine-slice panels drawn the way the game draws them
- Stage, timeline, library, properties, colour and align panels with dockable workspaces
- Drawing, selection and transform tools, frame and keyframe editing
- Little and big endian FUI files are written back in their original byte order

## Building

You need Windows, Visual Studio 2022 with the C++ desktop workload, and CMake 3.20 or newer.

```powershell
cmake -B build -G "Visual Studio 17 2022" -A x64
```

```powershell
cmake --build build --config Release
```

The output is in `build\Release`:

| File | What it is |
| --- | --- |
| `LCEUIEditor.exe` | The editor |
| `Setup.exe` | Installer with the editor packed inside |
| `fuicheck.exe` | Checks that FUI files load and save back byte for byte |
| `fmtcheck.exe` | Checks conversion between the supported formats |

## Optional extras

**Game fonts.** The game's fonts are not included here. If you have `Mojangles.ttf`, `Mojangles7.ttf` and `Mojangles11.ttf`, put them in `res\fonts` and run the first command again. Without them, text is drawn in Arial.

**ActionScript.** Viewing and compiling ActionScript in SWF files needs [JPEXS Free Flash Decompiler](https://github.com/jindrapetrik/jpexs-decompiler) installed.

No game files are included. You need your own copy of the files you want to edit.

## License

MIT, see [LICENSE](LICENSE). `third_party/stb` keeps its own license, printed at the end of each header.

This project is not affiliated with or endorsed by Mojang, Microsoft, 4J Studios or Adobe. Minecraft and Flash are trademarks of their owners.
