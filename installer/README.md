# Dynamic Shadows Setup

Close Minecraft and run `DynamicShadows-2.11.0-Setup.exe`. Select the GDK installation or browse to `Minecraft.Windows.exe`. Review the proposed changes and confirm. The installer needs write access to the selected folder.

Setup places the supplied `WINHTTP.dll` beside the game executable and Dynamic Shadows in `mods`. Setup leaves other mods untouched. Only use trusted mods because the loader runs DLLs in that folder when the game starts.

Identical files are skipped. Replaced files are backed up under `%LOCALAPPDATA%\DynamicShadows\Backups`. To undo an installation, close Minecraft, restore backed-up files to their original relative paths and remove any newly added files you no longer need. Keep the loader if other mods depend on it.

## Building locally

After a Release build, run from the repository root in Windows PowerShell with the .NET Framework 4.x compiler installed.

~~~powershell
.\installer\build.ps1 -Loader "$env:USERPROFILE\Downloads\WINHTTP.dll"
~~~

Use `-Bin` to specify a different Release directory. The script checks the pinned loader hash, embeds only the loader and DynamicShadows.dll, tests the compiled file operations in an isolated folder, and writes the EXE and SHA-256 checksum to `release`.

The external loader is unsigned and excluded from source control. Verify its provenance and redistribution terms before publishing an installer. Ship the project LICENSE with releases.

For GitHub Actions, set the repository variable `WINHTTP_LOADER_URL` to a trusted HTTPS download of the pinned loader if redistribution is permitted. Push and manual runs then include the EXE and checksum. Without that variable, CI builds the manual ZIP only. Pull requests skip the installer. You can also build the EXE locally and attach it to the release.
