# ClearTTY portable Windows package

Extract the entire ZIP and keep the files in `bin` together. ClearTTY uses
gCanvas for the window and rendering and Windows' system ConPTY for the local
child process. The ConPTY API requires Windows 10 version 1809 or later.
The package includes a UTF-8 `cleartty.ini` beside the `bin` directory.
Open PowerShell in the extracted directory and run:

```powershell
& .\bin\cleartty.exe
```

The default configuration opens Command Prompt with Consolas. Edit the INI to
choose another font or shell. Use `--config FILE` to load a different INI.

```powershell
& .\bin\cleartty.exe --config .\my-profile.ini
```

## File Explorer menu

From PowerShell in the extracted directory, register **Open with ClearTTY** for
your Windows account:

```powershell
.\ExplorerMenu.ps1
```

Right-click a folder or the empty space inside a folder. On Windows 11 the
command appears under **Show more options**. ClearTTY loads the package's INI
and opens the configured shell in the selected folder. New tabs and split
panes opened in that window start in the same folder.

Run `.\ExplorerMenu.ps1 -Remove` to remove the menu. If you move the package
or use a different INI, register again from the new location. Pass
`-Config PATH` to register a different INI.

## Command-line launch

To launch with a font file and shell command, use the positional form.
Add `--shaped` to enable HarfBuzz shaping for this form.

```powershell
& .\bin\cleartty.exe --shaped C:/Windows/Fonts/consola.ttf 'cmd.exe /d'
```

To display a PNG or JPEG, run this inside ClearTTY from the extracted
directory.

```powershell
.\bin\cleartty-icat.exe ".\image.png"
```

ClearTTY advertises its output-only OSC carrier to commands with
`CLEARTTY_KITTY_OSC=1`. The bundled sender uses that carrier when writing to
the session's console. Redirected `--no-reserve` output uses standard Kitty APC.
On Windows builds that discard APC, third-party commands that emit raw Kitty
sequences still require a sender that uses the OSC carrier.

Project and third-party notices are under `share/cleartty`. See the
[build guide](BUILD.md) for creating the ZIP and for Linux and macOS setup.
