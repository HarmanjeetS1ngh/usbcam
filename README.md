# Timbra (UsbCam)

Use your Android phone as a high-quality webcam for your PC, over a USB cable. Low delay, no Wi-Fi, no account.

- **Phone app** - Android, streams the camera as hardware-encoded H.264 over `adb`.
- **PC app (Timbra.exe)** - live preview and controls, and a **"Timbra Camera"** virtual camera that shows up in Zoom, Meet, Teams, Discord, the Windows Camera app and OBS.

[![Build phone app](https://github.com/HarmanjeetS1ngh/usbcam/actions/workflows/build.yml/badge.svg)](https://github.com/HarmanjeetS1ngh/usbcam/actions/workflows/build.yml)
[![Build PC app](https://github.com/HarmanjeetS1ngh/usbcam/actions/workflows/build-vcam.yml/badge.svg)](https://github.com/HarmanjeetS1ngh/usbcam/actions/workflows/build-vcam.yml)
[![Latest release](https://img.shields.io/github/v/release/HarmanjeetS1ngh/usbcam?label=latest%20phone%20build)](../../releases/latest)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

## Try it in a minute

- **Just look at the phone app:** download `usbcam.apk` from the [latest release](../../releases/latest) and install it (allow "install unknown apps" when Android asks). The phone app works on its own for a camera preview and controls.
- **Full setup (phone + PC, Windows):** open PowerShell and paste the one-line installer from [Install](#install-one-step) below. It installs everything and connects your phone.

<p align="center">
  <img src="docs/screenshots/pc-app.png" alt="Timbra PC app" width="72%">
  <img src="docs/screenshots/phone-app.png" alt="Timbra phone app" width="23%">
</p>

## Highlights

- Hardware H.264 (MediaCodec) from Camera2 over `adb` USB, up to the phone's own limits, with the lowest delay the hardware allows (about 90 ms camera-to-screen measured on a Galaxy S22).
- Windows virtual camera (DirectShow/Media Foundation) plus automatic lip-sync that delays the microphone by the measured video delay.
- Hardware decode on the PC (D3D11VA) with software fallback; automatic reconnect when the cable is unplugged and replugged.
- One design language on both devices: custom-drawn "machined key" switches, sliders and icon buttons, written once in Dear ImGui (PC) and ported to custom Android views.
- Everything is built in the cloud with GitHub Actions; both apps update themselves from GitHub Releases.

**Tech:** Kotlin, Camera2, MediaCodec, Material 3 (phone) / C++17, Dear ImGui, SDL2, FFmpeg, Windows virtual camera APIs (PC) / PowerShell installer, GitHub Actions.

## Requirements

- Windows 11 for the virtual camera (the preview window also works on Windows 10)
- An Android phone with a USB cable, and **USB debugging** turned on
- Internet connection for the install

## Install (one step)

Open **PowerShell** (Start menu > type `powershell`) and paste:

```powershell
irm https://raw.githubusercontent.com/HarmanjeetS1ngh/usbcam/main/install.ps1 | iex
```

It will:

1. download the newest PC build from [Releases](../../releases) and install it to `%LOCALAPPDATA%\Programs\Timbra` (no admin needed)
2. install `adb` if you do not have it
3. register the virtual camera (Windows asks permission **once**; click Yes)
4. install the phone app over USB (it waits up to 2 minutes for the phone)
5. add Start menu and desktop shortcuts, then open Timbra

**Prefer not to paste into PowerShell?** Download this repo as a ZIP (Code > Download ZIP), unpack it and double-click `Install-Timbra.bat`.

Options (add to the `.bat`, or run `install.ps1` directly):

| Option | What it does |
|---|---|
| `-SkipPhone` | PC only; do not touch the phone |
| `-SkipCamera` | do not register the virtual camera (no admin prompt) |
| `-NoLaunch` | do not start Timbra when done |

With the one-liner, pass options like this:

```powershell
& ([scriptblock]::Create((irm https://raw.githubusercontent.com/HarmanjeetS1ngh/usbcam/main/install.ps1))) -SkipPhone
```

### Prepare the phone first (30 seconds)

1. Settings > About phone > tap **Build number** 7 times.
2. Settings > Developer options > turn on **USB debugging**.
3. Plug the phone in and tap **Allow** on the "Allow USB debugging?" prompt (tick "Always allow").

Xiaomi / Realme / Oppo: also turn on **Install via USB** in Developer options.

### Install by hand

1. Download `UsbCam-desktop.zip` and `usbcam.apk` from the newest releases (`desktop-N` and `build-N`).
2. Unzip the desktop zip anywhere and run `Timbra.exe`.
3. Install `adb` ([platform-tools](https://developer.android.com/tools/releases/platform-tools)) and make sure `adb` works in a terminal.
4. `adb install -r usbcam.apk`
5. Virtual camera: from an **admin** PowerShell, run `regsvr32 "<folder>\usbcam_vcam_src.dll"` (copy the DLL to `C:\Program Files\UsbCam\vcam` first - Windows' camera service must be able to read it).

## Use it

1. Plug the phone in and open Timbra on the PC (the phone app starts by itself).
2. Switch **Virtual camera** on in the Timbra window.
3. In your app, choose the camera **Timbra Camera**. In OBS: *Sources > + > Video Capture Device > Timbra Camera*.
4. Pick camera/lens, resolution, frame rate and quality in the Timbra window, or on the phone.

Only one PC program can use the phone's camera at a time. Close the Timbra window when you are done; the camera goes away with it.

## Lip sync (microphone)

The phone picture reaches your apps roughly 90-300 ms after it happened (depends on the phone). A normal PC microphone is heard at once, so your voice would run **ahead** of your lips. Timbra fixes this automatically:

1. Install the free **VB-Cable** once ([vb-audio.com/Cable](https://vb-audio.com/Cable/): unzip, run `VBCABLE_Setup_x64.exe` as administrator, restart the PC). Timbra cannot ship it, and the installer only checks for it.
2. In Zoom / Meet / Teams / Discord / OBS choose the microphone **"CABLE Output"** (instead of your real microphone).
3. Leave the **Microphone sync** switch on in the Timbra window. Pick your real microphone there (default: the Windows default).

Timbra measures the video delay continuously and holds your voice back by exactly that much, plus a small hand-off allowance. If the delay changes (other phone, higher resolution, hot phone), the voice delay follows by itself; there is nothing to set. With no live video it drops to the minimum, so plain audio calls are not delayed.

Notes:

- It runs while the **virtual camera is On** and the Timbra window is open (minimised is fine). Your microphone is in use during that time.
- The window shows the delay it is applying. The smallest possible voice delay is about 40-50 ms.
- One thing no program can measure is how long each video app takes to show a frame. Do a clap test once (clap in front of the camera, record a short clip, compare the sound spike with the frame). If the voice is early press **+ 10 ms** a few times, if late press **- 10 ms**. The value is saved.
- Headset or USB microphones keep their full quality; the cable passes the sound through unchanged.

## Updates

Both apps check GitHub Releases for new builds and update themselves (phone: Advanced > Updates; PC: the refresh button in the title bar). You can also just run the install command again.

## Uninstall

Settings > Apps > Installed apps > **Timbra** > Uninstall. Or:

```powershell
powershell -ExecutionPolicy Bypass -File "$env:LOCALAPPDATA\Programs\Timbra\uninstall.ps1"
```

Add `-RemovePhoneApp` to remove the Android app too, `-KeepSettings` to keep your settings.

## Troubleshooting

| Problem | Fix |
|---|---|
| "No phone found" | Cable must carry data (not charge-only). USB debugging on, tap **Allow** on the phone, then run the installer again. |
| Timbra says *waiting for phone (adb)* | Open a new PowerShell and run `adb devices`. If `adb` is not recognised, sign out and back in (PATH refresh) or restart the PC. |
| `unauthorized` in `adb devices` | Unplug, replug, tap **Allow** on the phone. |
| "Timbra Camera" not in the camera list | Needs Windows 11. Run the installer again and click **Yes**. Then switch **Virtual camera** on in Timbra and restart the video app. |
| Black / "Waiting for phone" picture | Phone app must be open or allowed to start; camera switch on the phone must be on. |
| Voice runs ahead of the lips | Choose **CABLE Output** as the microphone in the app (not the real microphone), keep Microphone sync on, then fine tune with + / - 10 ms. |
| Microphone sync says "Needs the free VB-Cable" | Install VB-Cable (see Lip sync above), restart the PC, open Timbra again. |
| "Camera in use" | Another PC program (OBS plugin, viewer) already holds the phone camera. Close it. |
| Installer says no release found | Releases must exist: push to `main` and let the GitHub Actions builds finish. |
| Windows SmartScreen warning | Timbra is not code-signed. The installer downloads it directly so it normally does not trigger; if it does, *More info > Run anyway*. |

Logs: `%TEMP%\usbcam-vcam.log` (PC app), `%TEMP%\usbcam-update.log` (updates), `adb logcat -s UsbCam` (phone).

## Build from source

Builds run on GitHub Actions (no Visual Studio needed). Push to `main`:

- the phone app builds and publishes release `build-N` with `usbcam.apk`
- the PC app builds and publishes release `desktop-N` with `UsbCam-desktop.zip`

Edit `RELEASE_NOTES.md` / `RELEASE_NOTES_DESKTOP.md` before each push: they are the "What's new" text shown in the update dialogs. Developer notes and the full history are in [HANDOFF.md](HANDOFF.md).

The icons in the PC app are from [Lucide](https://lucide.dev) (see `pc-vcam/LUCIDE-LICENSE.txt`).

## License

Timbra's own code is released under the [MIT License](LICENSE). Third-party components keep their own licenses: Dear ImGui (MIT), SDL2 (zlib), FFmpeg (LGPL, shared build), Lucide icons (ISC, see `pc-vcam/LUCIDE-LICENSE.txt`), and the Inter and Sora fonts (SIL Open Font License).
