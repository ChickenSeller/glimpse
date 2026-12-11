---
description: The engines and models for text recognition and offline translation come as plugins - downloading, installing from zips, updating, removing and exporting them.
---

# Plugins

Apart from Windows OCR, the engines and models that text recognition and offline translation need come as plugins: they are not shipped with Glimpse but installed when needed. Each plugin has a version of its own and is updated on its own.

| Plugin | What it is |
| --- | --- |
| PaddleOCR engine | ONNX Runtime, which runs PaddleOCR |
| PaddleOCR model | One model for all supported languages, about 31 MB |
| Tesseract engine | The Tesseract recognition engine |
| Tesseract languages | A plugin per language, 2–4 MB |
| Firefox translation engine | Firefox's offline translation engine (Bergamot) |
| Firefox translation directions | A plugin per direction (such as Japanese → English), about 50 MB |
| Local translation engine | llama.cpp, which runs local language models |
| Local translation models | A plugin per model, 1–6 GB |

Windows and Linux both use plugins, each with engine plugins for its system. The Firefox translation engine is for Windows only so far.

## Installing

When a feature needs a plugin that is missing, Glimpse lists the plugins it needs, to:

- **Download** them, or
- **Install from Files**: choose plugin zips you have prepared.

They can also be installed beforehand in **Settings > Plugins**, which lists every plugin with its installed and newest version. Check plugins and click **Download**, or click **Install from Files** and choose:

- **Plugin Zips**: one or more zip files;
- **A Folder of Plugin Zips**: Glimpse finds every plugin zip in the folder and its subfolders.

The plugins found are listed, each marked as new, newer than the installed one, installed already, or older. Check the ones to install and click **Install**. Every file in a plugin zip comes with its checksum; a damaged one is not installed.

::: tip Installing offline
On a computer with Internet access, install the plugins, check them in the Plugins page and click **Export...**. Copy the zips to the other computer and install them there with **Install from Files**. No connection is needed afterwards.
:::

## Updating

Click **Check for Updates** in the Plugins page: plugins with a newer version are checked; click **Download / Update**.

When Glimpse checks for its own updates (at start, or **Settings > General > Check and Update Now**), it also checks the installed plugins and lists those that can be updated, to choose from. In the automatic update modes it only says so, without downloading (models can be several gigabytes).

Plugins in use (an engine already loaded) are replaced the next time Glimpse starts.

## Removing

Check plugins in the Plugins page and click **Remove**. They can be downloaded or installed again at any time.

## Where they are kept

Plugins are kept in the `plugins` subfolder of the program folder, a folder per plugin (when the program folder cannot be written to, in `%LOCALAPPDATA%\Glimpse\Glimpse\plugins`, on Linux `~/.local/share/Glimpse/Glimpse/plugins`). The Plugins page shows the actual place at its bottom.

Models downloaded by Glimpse 1.7 and earlier move into their plugins the first time the new version starts; they are not downloaded again.

## The plugin interface

For writing plugins, see [Plugin Development](./plugin-dev).

An engine plugin is a shared library implementing one C interface, defined and specified in [`plugin-api/glimpse_plugin.h`](https://github.com/ChickenSeller/glimpse/blob/master/plugin-api/glimpse_plugin.h):

- `plugin.json` holds only what is needed without loading the plugin: its id, version, kind, entry library (engines) or engine (models), and its files with their checksums.
- Everything else the plugin says itself through `gp_get_info()`: the interface version, its categories (text recognition, translation), its name, and the system and Qt version it was built for. A plugin of another interface version or system, or built with a newer Qt than Glimpse's, is not used; the Plugins page says why.
- An installed engine plugin appears by itself in the list of text recognition or translation engines its category puts it in. An engine with settings of its own has an **Advanced...** button; its settings window is described by the plugin in JSON (and drawn by Glimpse) or made by the plugin itself with Qt Widgets.
- Everything about an engine is the plugin's own: its texts and their translations (Glimpse tells it the interface language with `gp_set_language()`), its models (`gp_list_models()`: names, versions, files, where they are downloaded from, checksums), and which of them a recognition or translation needs (`gp_ocr_needs()`, `gp_translate_needs()`). Glimpse knows an engine by its id only.
- A plugin may use Glimpse's own Qt (Core, Gui, Widgets) and C++ runtime, built with the same compiler; anything else it needs lies in its own folder.
