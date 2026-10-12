# Bundled components

`dependencies.json` records the managed package versions, package digests and notices. ME3, Python and .NET carry their own license and third-party notices. No game DLL is distributed.

The asset converters use the included Smithbox/Andre fork of SoulsFormats. SoulsFormats is GPL version 3; the converter programs are distributed under that license with corresponding source in `tools/` and `vendor/`. Independently reusable original mod code also retains its MIT grant. The root license describes this distinction.

Changes to bundled library source for this release (2026-10-11): the Oodle 2.9 compression wrapper copies the full native options structure and supplies the required default-options arguments; unused console texture conversion is disabled so DrSwizzler is not a dependency; the unused SecretHeaderizer helper is excluded; the developer-only parameter-definition export helper is disabled; the optional native archive decryptor build/copy target is omitted. The installer uses managed archive reading. Other existing fork changes remain visible in the included source.

Build the managed programs using `tools/build-release-managed.ps1` with the .NET 10 SDK. NuGet restores the versions specified by the project files. Each included package retains its own license. Build the native mod components using `tools/build-release-native.ps1` and Visual Studio C++ x64 tools. Neither build requires a developer save, preset, diagnostic capture or private notes.
