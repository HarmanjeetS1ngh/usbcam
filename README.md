# Timbra

**Turn your Android phone into a high-quality webcam for your Windows PC, over a USB cable.**
No Wi-Fi. No account. Free and open source.

[![Build phone app](https://github.com/HarmanjeetS1ngh/usbcam/actions/workflows/build.yml/badge.svg)](https://github.com/HarmanjeetS1ngh/usbcam/actions/workflows/build.yml)
[![Build PC app](https://github.com/HarmanjeetS1ngh/usbcam/actions/workflows/build-vcam.yml/badge.svg)](https://github.com/HarmanjeetS1ngh/usbcam/actions/workflows/build-vcam.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

<p align="center">
  <img src="docs/screenshots/pc-app.png" alt="Timbra PC app" width="72%">
  <img src="docs/screenshots/phone-app.png" alt="Timbra phone app" width="23%">
</p>

Works with Zoom, Google Meet, Teams, Discord, OBS and the Windows Camera app.

## Get started

**You need:** a Windows 11 PC, an Android phone, a USB **data** cable and an internet connection.

### Step 1: Turn on USB debugging (on the phone)

1. Open **Settings > About phone** and tap **Build number** 7 times.
2. Open **Settings > Developer options** and turn on **USB debugging**.
3. Xiaomi, Realme and Oppo only: also turn on **Install via USB**.

### Step 2: Plug in the phone

Connect it to the PC with the cable. When the phone asks **Allow USB debugging?**, tap **Allow**.

### Step 3: Install (on the PC)

Open **PowerShell** (Start menu, type `powershell`), paste this line and press Enter:

```powershell
irm https://raw.githubusercontent.com/HarmanjeetS1ngh/usbcam/main/install.ps1 | iex
```

Click **Yes** when Windows asks for permission. This installs the PC app and the phone app, sets up the virtual camera and opens Timbra.

### Step 4: Use it

1. In Timbra, make sure **Virtual camera** is on.
2. In your video app, choose the camera **Timbra Camera**.
   (OBS: *Sources > + > Video Capture Device > Timbra Camera*)

Keep Timbra open or minimised. Closing it turns the camera off.

> **Only want to look at the phone app?** Download `usbcam.apk` from the [latest release](../../releases/latest) and install it. No PC needed for the preview and controls.

## Features

- **Low delay:** about 90 ms camera-to-screen, measured on a Galaxy S22
- **High quality:** hardware H.264 video, up to what your phone supports
- **Lip sync:** delays your PC microphone to match the video
- **Reconnects by itself** when the cable is unplugged and plugged back in
- **Self-updating** phone and PC apps

## Lip sync (optional)

The video arrives slightly after your voice. To fix this:

1. Install the free [VB-Cable](https://vb-audio.com/Cable/) (run `VBCABLE_Setup_x64.exe` as administrator, then restart).
2. In your video app, choose the microphone **CABLE Output**.
3. In Timbra, keep **Microphone sync** on and pick your real microphone.

If the sound is still early, press **+10 ms**. If it is late, press **-10 ms**.

## Troubleshooting

| Problem | Fix |
|---|---|
| "No phone found" | Use a data cable (not charge-only), check USB debugging, tap **Allow**, run the installer again. |
| "Waiting for phone" or black picture | Open the Timbra app on the phone and turn its **Camera** switch on. |
| "Timbra Camera" is not listed | Needs Windows 11. Run the installer again, click **Yes**, then restart your video app. |
| "Camera in use" | Close other programs using the phone camera. |
| Windows SmartScreen warning | The app is not code-signed. Click **More info > Run anyway**. |

## Uninstall

Go to **Settings > Apps > Installed apps > Timbra > Uninstall**.

<details>
<summary><b>Other ways to install</b></summary>

**Without pasting a command:** click **Code > Download ZIP**, unzip it and double-click `Install-Timbra.bat`.

**Installer options:** `-SkipPhone` (PC only), `-SkipCamera` (no admin prompt), `-NoLaunch`.

```powershell
& ([scriptblock]::Create((irm https://raw.githubusercontent.com/HarmanjeetS1ngh/usbcam/main/install.ps1))) -SkipPhone
```

</details>

## How it works

```mermaid
flowchart LR
  A[Phone camera] --> B[H.264 encoder] -->|USB / adb| C[Timbra on PC] --> D[Virtual camera] --> E[Zoom, Meet, OBS...]
```

| Part | Built with |
|---|---|
| Phone app | Kotlin, Camera2, MediaCodec, Material 3 |
| PC app | C++17, Dear ImGui, SDL2, FFmpeg, Windows virtual camera APIs |
| Delivery | PowerShell installer, GitHub Actions, GitHub Releases |

## Build from source

Pushing to `main` builds both apps with GitHub Actions and publishes them to [Releases](../../releases). The update dialogs show the text in `RELEASE_NOTES.md` (phone) and `RELEASE_NOTES_DESKTOP.md` (PC). Developer notes are in [HANDOFF.md](HANDOFF.md).

## License

Timbra's code is under the [MIT License](LICENSE). Third-party parts keep their own licenses: Dear ImGui (MIT), SDL2 (zlib), FFmpeg (LGPL), [Lucide icons](pc-vcam/LUCIDE-LICENSE.txt) (ISC), and the Inter and Sora fonts (SIL OFL).
