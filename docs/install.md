---
description: 下载、安装、更新和卸载 Glimpse，以及设置文件的位置。
---

# 下载与安装

## 下载

各版本的安装包可从以下位置下载，内容相同：

- 本站的[版本页面](https://pages.yanlei.org/kaguya/glimpse/releases.html)
- [GitHub](https://github.com/ChickenSeller/glimpse/releases)

每个系统都有两种安装包：

- **完整版**带有全部引擎插件（PaddleOCR、Tesseract、Firefox 翻译、本地模型），和以前的版本一样，装好就能用；
- **精简版**只有 Glimpse 本身，体积小得多。第一次用到某个引擎时，Glimpse 会提示下载它的插件。

| 文件 | 适用于 |
| --- | --- |
| `Glimpse-<版本>-windows-x64.zip` | Windows 10、11（x64），完整版 |
| `Glimpse-<版本>-windows-x64-minimal.zip` | Windows 10、11（x64），精简版 |
| `glimpse_<版本>_amd64.deb` | Debian、Ubuntu 等，完整版 |
| `glimpse-minimal_<版本>_amd64.deb` | Debian、Ubuntu 等，精简版 |
| `glimpse-<版本>-1.x86_64.rpm` | Fedora、RHEL 等，完整版 |
| `glimpse-minimal-<版本>-1.x86_64.rpm` | Fedora、RHEL 等，精简版 |

两种版本可以互相替换。引擎的模型（识别语言、翻译模型等）不在安装包中，第一次使用时下载。不能联网的电脑可以从本站的[插件页面](https://pages.yanlei.org/kaguya/glimpse/plugins.html)手动下载插件，再按[插件](./plugins)中的说明安装。

## Windows

Glimpse 是绿色软件，无需安装：

1. 将压缩包解压到任意文件夹，例如 `C:\Tools\Glimpse`。
2. 运行其中的 `glimpse.exe`。

如需登录 Windows 时自动启动，请在 **设置 > 常规** 中勾选 **登录时启动 Glimpse**。此时 Glimpse 启动后只在通知区域中待命，不显示工具栏。

::: tip 放在可写入的文件夹中
Glimpse 把设置保存在程序文件夹中的 `config.ini`，截图和录像默认也保存在程序文件夹的 `output` 子文件夹中。请不要解压到 `C:\Program Files` 等需要管理员权限才能写入的位置。
:::

## Linux

安装对应的软件包，例如：

```sh
sudo apt install ./glimpse_<版本>_amd64.deb     # Debian、Ubuntu
sudo dnf install ./glimpse-<版本>-1.x86_64.rpm    # Fedora、RHEL
```

Glimpse 安装在 `/opt/glimpse`，并添加菜单项和 `glimpse` 命令。Linux 上的功能差异参见 [Linux](./linux)。

## 更新

Windows 版在启动时检查新版本。检查方式在 **设置 > 常规 > 更新** 中选择：

| 选项 | 说明 |
| --- | --- |
| 每次更新前确认 | 有新版本时询问是否更新（默认） |
| 自动更新 | 自动下载、校验并安装新版本，完成后重新启动 Glimpse |
| 自动进行必须的更新 | 仅自动安装作者标为“必须”的版本，其他版本照常询问 |
| 永不更新 | 启动时不检查 |

也可以随时单击 **立即检查并更新**。Linux 版有新版本时会提示，请从版本页面下载新的安装包。

自动更新只下载精简版，替换程序本身的文件，已有的插件和模型都会保留；插件的新版本在更新时一并提示。

## 设置文件

| 环境 | 位置 |
| --- | --- |
| 程序文件夹可写入（Windows 的解压版） | 程序文件夹中的 `config.ini` |
| 程序文件夹不可写入（Linux 安装包等） | Windows：注册表；Linux：`~/.config/Glimpse/Glimpse.conf` |

`config.ini` 随程序文件夹一起移动，复制整个文件夹即可把设置（包括编辑器的工具颜色、线宽和字体）带到另一台电脑。

识别和翻译的[插件](./plugins)（引擎和模型）与 `config.ini` 放在一起：程序文件夹可写入时，保存在程序文件夹的 `plugins` 子文件夹中，随文件夹一起移动，自动更新不会删除它们，删除程序文件夹时也一并删除；不可写入时保存在 `~/.local/share/Glimpse/Glimpse/plugins`（Windows 为 `%LOCALAPPDATA%\Glimpse\Glimpse\plugins`）。1.7 及更早版本下载的模型，新版本首次启动时会移入对应的插件；如果它们和程序文件夹不在同一个磁盘上，则继续使用原位置，不会重新下载。

## 卸载

- Windows：退出 Glimpse（托盘菜单 > **退出**），删除程序文件夹即可。如已勾选登录时启动，请先在设置中取消。
- Linux：使用包管理器卸载，例如 `sudo apt remove glimpse`。
