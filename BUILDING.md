# Building ISDB-Tph Captions

You need Visual Studio 2022 with the MSVC v143 build tools and the Windows 10 SDK. The build uses
the header `sdk\TVTestPlugin.h` from TVTest-PHL, so the two folders must lie like this:

```text
<work>\TVtest\                     TVTest-PHL
<work>\plugins\TVTCaptionDTVph\    this repository
```

In a Developer Command Prompt for Visual Studio 2022, from the folder `<work>`:

```text
git clone https://github.com/PBCNX/TVTest-PHL.git TVtest
git clone https://github.com/PBCNX/TVTCaptionDTVph.git plugins/TVTCaptionDTVph
cd plugins\TVTCaptionDTVph
msbuild TVTCaptionDTVph.vcxproj /p:Configuration=Release /p:Platform=x64
```

The plugin is `x64\Release\TVTCaptionDTVph.tvtp`. Copy it into the `Plugins` folder beside
`TVTest-PHL.exe`.
