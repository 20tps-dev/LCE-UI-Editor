# LCE UI Editor

<img width="1920" height="1031" alt="image" src="https://github.com/user-attachments/assets/6d38c2a9-c599-4b06-9c60-cfd61709ade0" />

> Disclaimer: The LCE UI Editor has used artificial intelligence to help read, save and edit these file formats.
An editor for the UI files used by Minecraft: Legacy Console Edition. It opens and saves both **FUI** and **SWF** files.

### **Instantly test it online in WebAssembly here: [LCE Network - LCE UI Editor](https://158.178.145.216/editor)**


**Created by [20tps](https://github.com/20tps-dev).**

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

## Web version

The same source also builds to WebAssembly. `web/shim` implements the parts of Win32, GDI and GDI+ the editor uses, and draws them to a canvas, so there is no second code base to keep in step.

You need Python 3 and [Emscripten](https://emscripten.org/docs/getting_started/downloads.html) with `em++` on the path.

```powershell
python web/build.py
```

```powershell
python web/serve.py
```

Then open `http://localhost:8123/`. The output in `web/dist` is a set of static files that any web server can host. Everything runs in the page: files are never uploaded.

- **Browser.** It needs WebAssembly JavaScript Promise Integration, so a current Chrome, Edge or other Chromium browser. The page says so if the feature is missing.
- **Opening.** Pick the skin libraries together with the movie, or drop the whole folder on the page, so that imports are found. A page cannot look in the folder of a single file, so when a library is missing the editor asks once for the folder that holds your libraries and searches it from then on. Chrome and Edge remember the folder between visits (they may ask permission again); Firefox keeps it until the page is closed.
- **Saving.** Files opened through the picker or by dropping are saved in place, after the browser asks once. Over plain HTTP on another computer, or where the browser has no file access, saving downloads the file instead.
- **ActionScript.** Editing it needs JPEXS, which a page cannot start. Use the Windows version for that.
- **Shortcuts.** Browsers keep Ctrl+N, Ctrl+T and Ctrl+W for themselves in a normal tab. Install the page as an app, or use the menus.
- **Fonts.** Text uses Segoe UI and Consolas from the visitor's computer. Game fonts in `res/fonts` are built in, as in the Windows version.

## Optional extras

**Game fonts.** The game's fonts are not included here. If you have `Mojangles.ttf`, `Mojangles7.ttf` and `Mojangles11.ttf`, put them in `res\fonts` and run the first command again. Without them, text is drawn in Arial.

**ActionScript.** Viewing and compiling ActionScript in SWF files needs [JPEXS Free Flash Decompiler](https://github.com/jindrapetrik/jpexs-decompiler) installed.

No game files are included. You need your own copy of the files you want to edit.

## License

MIT, see [LICENSE](LICENSE). `third_party/stb` keeps its own license, printed at the end of each header.

This project is not affiliated with or endorsed by Mojang, Microsoft, 4J Studios or Adobe. Minecraft and Flash are trademarks of their owners.
