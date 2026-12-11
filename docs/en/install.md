---
description: Downloading, installing, updating and removing Glimpse, and where its settings are kept.
---

# Download and Installation

## Download

Every release can be downloaded from either place; the files are the same:

- The [releases page](https://pages.yanlei.org/kaguya/glimpse/releases.html) of this site
- [GitHub](https://github.com/ChickenSeller/glimpse/releases)

Each system has two packages:

- the **full** one comes with every engine plugin (PaddleOCR, Tesseract, Firefox translation, local models), as earlier versions did, ready to use;
- the **minimal** one is Glimpse alone, and much smaller. When an engine is first used, Glimpse offers to download its plugin.

| File | For |
| --- | --- |
| `Glimpse-<version>-windows-x64.zip` | Windows 10 and 11 (x64), full |
| `Glimpse-<version>-windows-x64-minimal.zip` | Windows 10 and 11 (x64), minimal |
| `glimpse_<version>_amd64.deb` | Debian, Ubuntu and others, full |
| `glimpse-minimal_<version>_amd64.deb` | Debian, Ubuntu and others, minimal |
| `glimpse-<version>-1.x86_64.rpm` | Fedora, RHEL and others, full |
| `glimpse-minimal-<version>-1.x86_64.rpm` | Fedora, RHEL and others, minimal |

Either replaces the other. The engines' models (languages to recognize, translation models...) are in neither: they are downloaded when first used. For a computer without the internet, the plugins can be downloaded by hand from the [plugin page](https://pages.yanlei.org/kaguya/glimpse/plugins.html) of this site and installed as [Plugins](./plugins) describes.

## Windows

Glimpse is portable and needs no installation:

1. Unpack the archive into any folder, for example `C:\Tools\Glimpse`.
2. Run `glimpse.exe` in it.

To start Glimpse when you sign in to Windows, check **Start Glimpse when I sign in** in **Settings > General**. Started that way, Glimpse waits in the notification area without showing the toolbar.

::: tip Use a folder you can write to
Glimpse keeps its settings in `config.ini` in its own folder, and by default saves captures and recordings in the `output` subfolder there. Do not unpack it into `C:\Program Files` or another folder that needs administrator rights to write to.
:::

## Linux

Install the package, for example:

```sh
sudo apt install ./glimpse_<version>_amd64.deb     # Debian, Ubuntu
sudo dnf install ./glimpse-<version>-1.x86_64.rpm  # Fedora, RHEL
```

Glimpse is installed in `/opt/glimpse`, with a menu entry and the `glimpse` command. For the differences on Linux, see [Linux](./linux).

## Updates

On Windows, Glimpse checks for a new version at start. **Settings > General > Updates** chooses what it does then:

| Option | Description |
| --- | --- |
| Ask before updating | Asks whether to update when there is a new version (default) |
| Update automatically | Downloads, verifies and installs new versions, then restarts Glimpse |
| Install required updates automatically | Installs only versions marked as required; asks for the others |
| Never update | Does not check at start |

**Check and Update Now** checks at any time. On Linux, Glimpse tells you about a new version; download the new package from the releases page.

An automatic update downloads the minimal package and replaces the program's own files: the plugins and models there are stay, and newer versions of the plugins are offered along with it.

## Settings file

| Situation | Location |
| --- | --- |
| The program folder can be written to (the Windows archive) | `config.ini` in the program folder |
| It cannot (Linux packages and the like) | Windows: the registry; Linux: `~/.config/Glimpse/Glimpse.conf` |

`config.ini` moves with the program folder: copy the whole folder to take the settings, the editor's tool colors, widths and fonts included, to another computer.

The recognition and translation [plugins](./plugins) (engines and models) are kept with `config.ini`: where the program folder can be written to, in its `plugins` subfolder, so they move with the folder, stay through automatic updates and go when the folder is deleted; where it cannot, in `~/.local/share/Glimpse/Glimpse/plugins` (`%LOCALAPPDATA%\Glimpse\Glimpse\plugins` on Windows). Models downloaded by Glimpse 1.7 and earlier move into their plugins the first time a newer version starts, or, when they are on another drive than the program folder, stay where they are rather than be downloaded again.

## Removing Glimpse

- Windows: quit Glimpse (tray menu > **Exit**) and delete its folder. If it starts at sign-in, uncheck that in the settings first.
- Linux: remove the package, for example `sudo apt remove glimpse`.
