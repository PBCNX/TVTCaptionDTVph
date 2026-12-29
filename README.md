# ISDB-Tph Captions

ISDB-Tph Captions shows the plain Philippine captions carried in ISDB-T television broadcasts inside TVTest-PHL. Captions appear as white outlined text over the video and follow their broadcast timing. The picture and TVTest controls stay usable.

ISDB-Tph Captions comes with the Philippine Suite.

**Tested with:** TVTest-PHL, 64-bit. Use the 64-bit plug-in with the 64-bit host.

## Install

1. Close TVTest-PHL.
2. Copy `TVTCaptionDTVph.tvtp` into the `Plugins` folder of your TVTest-PHL installation, beside `TVTest-PHL.exe`.
3. Start TVTest-PHL. Open its settings dialog, select **Plugins**, and turn on **ISDB-Tph Captions** in the list.
4. Tune to a channel that carries captions.

No installer or extra runtime is needed. Settings are saved in `TVTCaptionDTVph.ini` beside the plug-in.

Use only one caption plug-in at a time. If TVCaptionMod2 or another ordinary caption renderer is also enabled, captions can be drawn twice.

## Settings

Select **ISDB-Tph Captions** on TVTest's **Plugins** page and choose **Settings...**:

- **Show captions** — turn the captions on or off.
- **Text size** — 50% to 200% of the default size.
- **Background opacity** — 0% (text outline only) to 100%; the default is 60%.
- **Position** — top, middle or bottom; left, center or right. The default is bottom center.
- **Delay (seconds)** — 0.0 to 10.0 seconds in 0.1-second steps; the default is 0.0.

Changes apply when you click **OK**. The plug-in also provides **Show captions**, **Hide captions** and **Show or hide captions** commands in TVTest's plugin menu. The version appears at the bottom of the settings dialog.

The bottom, middle and top rows use the video area as their reference. Bottom captions normally sit just above the station's lower graphics. When **EWBS Alert** is installed and enabled too, captions that would touch an emergency warning band move above it, and move back down when the warning ends. A long caption is made smaller only as needed to fit above the band, so the warning and the caption stay readable.

## Build

Requires Visual Studio 2022 with the MSVC v143 build tools and the Windows 10 SDK. The project uses the TVTest plug-in SDK header from a TVTest-PHL source checkout. It expects that checkout in a folder named `TVtest` beside the `plugins` folder.

From the folder that will hold the two repositories:

    git clone https://github.com/PBCNX/TVTest-PHL.git TVtest
    git clone https://github.com/PBCNX/TVTCaptionDTVph.git plugins/TVTCaptionDTVph
    cd plugins/TVTCaptionDTVph
    msbuild TVTCaptionDTVph.vcxproj /p:Configuration=Release /p:Platform=x64

The plug-in is written to `x64\Release\TVTCaptionDTVph.tvtp`. Add `/t:Rebuild` to rebuild from scratch. The `msbuild` command runs from a Developer Command Prompt for Visual Studio 2022, or use the full path to MSBuild.

## License and credits

Copyright (c) 2026 PBCNX. Licensed under **GPL-2.0-or-later**; see [LICENSE](LICENSE) and [NOTICE](NOTICE).

The caption decoder is adapted in part from OpenDTV's `AribCaption.java`, Copyright (c) 2026 jpdcs, MIT License. The Latin extension character table follows ABNT NBR 15606-1. The Latin special character table and reference behavior come from TVCaptionMod2 by xtne6f. Built with the TVTest plug-in SDK header by DBCTRADO.
