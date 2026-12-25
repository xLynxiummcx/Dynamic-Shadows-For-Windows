# Dynamic Shadows Setup

Close Minecraft and run `DynamicShadows-2.12.0-preview-Setup.exe`. Select the GDK installation or browse to `Minecraft.Windows.exe`. Review the proposed changes and confirm. The installer needs write access to the selected folder.

Setup places the supplied `WINHTTP.dll` beside the game executable and Dynamic Shadows in `mods`. Setup leaves other mods untouched. Only use trusted mods because the loader runs DLLs in that folder when the game starts.

Identical files are skipped. Replaced files are backed up under `%LOCALAPPDATA%\DynamicShadows\Backups`. To roll back an update, close Minecraft and restore the backed-up files to their original paths.

## Remove Dynamic Shadows

To remove Dynamic Shadows, close Minecraft, open setup and select the game folder. Click **Remove mod** and confirm the file path. Setup backs up `mods\DynamicShadows.dll` under `%LOCALAPPDATA%\DynamicShadows\Backups` before deleting it. It keeps `WINHTTP.dll`, your settings and other mods. The button is disabled when the mod is absent.

## Verify startup

**Files verified** means setup compared both final files with its embedded copies. Keep setup open and start Minecraft. Select **Check load** at the main menu to check the running game folder and look for the current process's F8 startup message in `%LOCALAPPDATA%\DynamicShadows.log`. Enter a world and press **F8** to check terrain detection.

## Building locally

After a Release build, run from the repository root in Windows PowerShell with the .NET Framework 4.x compiler installed.

~~~powershell
.\installer\build.ps1 -Loader "$env:USERPROFILE\Downloads\WINHTTP.dll"
~~~

Use `-Bin` to specify a different Release directory. The script checks the pinned loader hash, embeds only the loader and DynamicShadows.dll, tests the compiled file operations in an isolated folder, and writes the EXE and SHA-256 checksum to `release`.

The external loader is unsigned and excluded from source control. Verify its provenance and redistribution terms before publishing an installer. Ship the project LICENSE with releases.

For GitHub Actions, set the repository variable `WINHTTP_LOADER_URL` to a trusted HTTPS download of the pinned loader if redistribution is permitted. Push and manual runs then include the EXE and checksum. Without that variable, CI builds the manual ZIP only. Pull requests skip the installer. You can also build the EXE locally and attach it to the release.
