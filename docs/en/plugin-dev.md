---
description: Writing engine plugins for Glimpse - their layout, plugin.json, the C interface, models, translations, libraries, building, packing and publishing.
---

# Plugin Development

This page is for developers who want to write an engine plugin for Glimpse. For using plugins, see [Plugins](./plugins).

The interface is defined by [`plugin-api/glimpse_plugin.h`](https://github.com/ChickenSeller/glimpse/blob/master/plugin-api/glimpse_plugin.h) in the source code; this page explains it. Where the two differ, the header is right.

## Concepts

There are two kinds of plugin:

| Kind | What it is | Example |
| --- | --- | --- |
| Engine plugin | A shared library (its entry) implementing one C interface, with the other libraries it needs | `ocr-paddle` (PaddleOCR + ONNX Runtime) |
| Model plugin | Data files only, read by their engine | `ocr-paddle-ppocrv6-small`, `translate-firefox-ja-en` |

Everything about an engine comes from its engine plugin:

- its name, description and messages, and their translations;
- the models it can use: names, versions, files, download addresses and checksums;
- which models a recognition or translation needs;
- the recognition or translation itself.

Glimpse knows an engine by its id only. It downloads, checks, installs and updates plugins, and provides the interface.

An engine plugin declares its category in `gp_info.capabilities`: text recognition (`GP_OCR`), translation (`GP_TRANSLATE`), or both. Installed, it appears by itself, under its own name, in Glimpse's list of engines of that kind, with nothing changed in Glimpse. An engine with settings of its own gets an **Advanced...** button beside the list, whose window the plugin designs (see [Settings](#settings)).

Each plugin lives in a folder of its own in the plugin folder:

```
plugins/
  ocr-paddle/                    engine plugin
    plugin.json
    glimpse-paddle.dll           entry
    onnxruntime.dll              other libraries it needs
  ocr-paddle-ppocrv6-small/      model plugin
    plugin.json
    PP-OCRv6_small_det.onnx
    ...
```

The plugin folder is shown at the bottom of **Settings > Plugins**, usually `plugins` in the program folder.

## plugin.json

`plugin.json` holds only what is needed without loading the plugin:

```json
{
  "id": "ocr-paddle",
  "version": "2.0.0",
  "kind": "engine",
  "library": "glimpse-paddle.dll",
  "files": [
    {"path": "glimpse-paddle.dll", "sha256": "…", "size": 1505661},
    {"path": "onnxruntime.dll", "sha256": "…", "size": 16462648}
  ]
}
```

| Field | Meaning |
| --- | --- |
| `id` | Lower-case letters, digits, `.`, `_`, `-`. An engine's starts with its feature: `ocr-` for text recognition, `translate-` for translation. A model's is its engine's id, `-` and a name, e.g. `translate-llama-qwen3-4b` |
| `version` | The plugin's own version, e.g. `2.0.0`. Raise it whenever anything in the plugin changes |
| `kind` | `engine` or `model` |
| `library` | Engines: the file name of the entry, which must be among `files` |
| `engine` | Models: the id of their engine plugin |
| `files` | Every file of the plugin but `plugin.json`: its relative path (`/`-separated), SHA-256 (lower-case hex) and size. Each is checked on installation |

The name, description, system, interface version and so on are not in `plugin.json`: the entry says them through `gp_get_info()`. A model plugin's `plugin.json` is written by Glimpse once the model is downloaded, from what its engine says; model authors need not write it.

## The entry

The entry exports the functions of `glimpse_plugin.h` with C linkage. Every engine exports:

| Function | What it does |
| --- | --- |
| `gp_get_info(gp_info *)` | Says what the plugin is: interface version, capabilities, name, description, details, system, the Qt it was built with |
| `gp_set_language(const char *)` | The texts it returns from now on are in this language (`en`, `zh_CN`, `ja`...), or English without a translation |
| `gp_list_models(gp_model_fn, void *)` | Lists the models it can use, one call each; an engine without models makes no call |

Then the functions of each capability it has. A capability set in `gp_info.capabilities` without its functions makes Glimpse leave the plugin unused. An engine with settings of its own exports the [settings](#settings) functions too.

### gp_info

```c
info->api = GP_API_VERSION;       // the header's version
info->capabilities = GP_OCR;      // GP_OCR, GP_TRANSLATE, or both
info->ocr_output = GP_OCR_LINES;  // what text recognition gives, see below
info->name = "Tesseract";         // shown in Glimpse
info->description = "…";          // a sentence or two for the settings; may be empty
info->details = "Tesseract 5.5.3";// what runs it; may be empty
info->platform = "windows-x64";   // or "linux-x64"
info->qt = QT_VERSION_STR;        // the Qt it was built with, or "" without Qt
```

The strings are the plugin's own, valid while it is loaded and until the next `gp_set_language()`.

Glimpse does not use a plugin, and says why in the Plugins page, when:

- `api` is not its `GP_API_VERSION`;
- `platform` is another system;
- `qt` is newer than the Qt Glimpse ships.

### Text recognition (GP_OCR)

```c
int    gp_ocr_needs(const char *languages, gp_id_fn need, void *context, char *err, int err_size);
gp_ocr *gp_ocr_open(const char *plugin_dir, const char *models_dir, const char *languages,
                    const char *options, int *code, char *err, int err_size);
int    gp_ocr_recognize(gp_ocr *ocr, const gp_image *image, gp_region_fn region, void *context,
                        char *err, int err_size);
void   gp_ocr_close(gp_ocr *ocr);
```

- `languages` are Glimpse's language codes, comma-separated, such as `"zh_CN,en"`. Today they are `zh_CN`, `zh_TW`, `en`, `ja` and `fr`; more may come, and unknown codes should be ignored.
- `gp_ocr_needs()` calls `need(context, model id)` for each model reading those languages takes. Glimpse downloads the missing ones before it calls `gp_ocr_open()`.
- `plugin_dir` is the plugin's own folder, `models_dir` the plugin folder. The files of model `x` are in `models_dir/x/`.
- The image has 32 bits per pixel, each a native-endian `0xAARRGGBB`, as `QImage::Format_RGB32`. `scale` is the capture's device pixel ratio: 2 on a 200% display.
- What is found comes back through `region`, one call each: the text, its box in image pixels, and flags.

`ocr_output` tells Glimpse what to do with it:

| Value | The plugin gives | Glimpse |
| --- | --- | --- |
| `GP_OCR_LINES` | Whole lines in reading order, a paragraph's first flagged `GP_BLOCK_START` | Takes them as they are, a blank line between paragraphs |
| `GP_OCR_SEGMENTS` | Pieces in any order (detection boxes, say) | Groups them into rows, joins each left to right, and starts another line at a gap as wide as a column's |

### Translation (GP_TRANSLATE)

```c
typedef struct gp_translation {
    const char *const *texts; int count;  // the paragraphs
    const char *target;       // the target language: "zh-Hans", "zh-Hant", "en", "ja", "ko", ...
    const char *target_name;  // its name in itself: "简体中文"
    const char *model;        // a model id of the plugin, or empty: the plugin's choice
    const char *prompt;       // instructions for models that take them; may be empty
} gp_translation;

int  gp_translate_needs(const gp_translation *t, gp_id_fn need, void *context, char *err, int err_size);
gp_translator *gp_translator_open(const char *plugin_dir, const char *models_dir, const char *options,
                                  int *code, char *err, int err_size);
int  gp_translate(gp_translator *tr, const gp_translation *t, gp_text_fn result, void *context,
                  char *err, int err_size);
void gp_translator_close(gp_translator *tr);
```

- `gp_translate_needs()` reports the models a translation takes. When no model can do it (a language pair it lacks), it returns `GP_ERROR_UNSUPPORTED` with an explanation.
- `gp_translate()` calls `result(context, index, translation)` once for each text.
- A translator may keep what it loaded from one call to the next. Glimpse closes it with `gp_translator_close()` after a while unused.
- `options` are the engine's settings (see [Settings](#settings)), such as `gpu_layers=999` and `context=4096` for local models. When they change, Glimpse closes the translator and opens it anew with them.

### Models

`gp_list_models()` calls its callback once for each model, with a `gp_model`:

| Field | Meaning |
| --- | --- |
| `id` | The model plugin's id, starting with its engine's id and `-` |
| `version` | The model's version. Newer than the one installed, Glimpse offers an update |
| `name`, `description` | Shown in Glimpse, in the current language |
| `flags` | `GP_MODEL_DEFAULT`: the one to offer first; `GP_MODEL_OWN_PROMPT`: a translation model that takes no `prompt`; `GP_MODEL_CHOICE`: a translation model the user chooses (see below) |
| `files` | Each file's path, download address, SHA-256 (may be empty) and size (-1 when unknown) |

Glimpse downloads the files from their address or its mirror, checks those with a checksum, puts them in `models_dir/<model id>/` and writes the model plugin's `plugin.json`. Model plugins can be installed from zips too.

A translation engine's models flagged `GP_MODEL_CHOICE` are the user's to choose: Glimpse shows a **Model** list in the translation settings and an entry for each in the text recognition and translation window, and puts the id chosen in `gp_translation.model`. A choice without files needs no download, such as the local model's "Other GGUF model file", whose file is chosen in its settings.

### Settings

An engine with settings of its own (a prompt, the GPU's share...) exports these, and Glimpse shows an **Advanced...** button beside it:

| Function | What it does |
| --- | --- |
| `gp_settings_form()` | Describes the settings window's content in JSON; Glimpse draws it |
| `gp_settings_widget(parent, values)` and `gp_settings_values(widget, fn, context)` | The plugin makes the content itself, with Qt Widgets |

A plugin may offer either or both; with both, Glimpse uses the plugin's own.

Glimpse keeps the values, per engine, and passes them as the `options` of `gp_ocr_open()` and `gp_translator_open()`: lines of `key=value`, a value's backslashes and line breaks written as `\\` and `\n`. `plugin-api/glimpse_plugin_settings.h` has `gp::Settings` to read and write them, with the C++ standard library only.

**Described in JSON**: the JSON `gp_settings_form()` returns is in the current interface language, valid until the next `gp_set_language()`. Glimpse draws the window with a **Restore Defaults** button, and keeps only the values that differ from the defaults, so that a default the plugin changes later reaches those who never changed it.

| `type` | Control | Other fields |
| --- | --- | --- |
| `label` | A paragraph of text | `text` |
| `group` | A titled group | `title`, `items` |
| `text` | A line of text | `placeholder`, `password` |
| `multiline` | Lines of text | `rows` |
| `number` | A number | `min`, `max`, `step`, `decimals`, `suffix` |
| `check` | A check box (`true`/`false`) | |
| `choice` | A drop-down list | `choices`: `[{"value": ..., "text": ...}]` |
| `file`, `folder` | A path with a Browse button | `filter` (file types, such as `GGUF (*.gguf)`) |

Every control but `label` and `group` has a `key`, `label` and `default`, and may have `help`, a line shown under it. A `label` is shown as it is, its punctuation the plugin's (`"Model:"`). A translation engine's setting `prompt` is its prompt: the text recognition and translation window shows it and can change it for its own translations, which then come with it in `gp_translation.prompt`.

```cpp
extern "C" GP_EXPORT const char *gp_settings_form(void)
{
    // Rebuilt in the current language; valid until the next gp_set_language().
    static std::string form;
    form = std::string(R"({"items": [
        {"type": "multiline", "key": "prompt", "label": ")") + gp::tr(kTexts, "Prompt:") + R"(",
         "default": "Translate the text into {language}.", "rows": 5},
        {"type": "group", "title": ")" + gp::tr(kTexts, "Running") + R"(", "items": [
            {"type": "number", "key": "threads", "label": ")" + gp::tr(kTexts, "Threads:") + R"(",
             "default": 4, "min": 1, "max": 64}]}]})";
    return form.c_str();
}

// gp_translator_open(): the values the user set, over the form's defaults.
const gp::Settings settings = gp::Settings::parse(options);
const int threads = int(settings.number("threads", 4));
```

**The plugin's own window**: a plugin built with Qt Widgets (and Glimpse's compiler) may export `gp_settings_widget()`, which creates a widget under `parent` (a `QWidget *`) showing the settings `values`. Glimpse puts it in a window with OK and Cancel, calls `gp_settings_values()` for its values when OK is clicked, and deletes it.

```cpp
extern "C" GP_EXPORT void *gp_settings_widget(void *parent, const char *values)
{
    const gp::Settings settings = gp::Settings::parse(values);
    auto *widget = new QWidget(static_cast<QWidget *>(parent));
    auto *form = new QFormLayout(widget);
    auto *fast = new QCheckBox(QString::fromUtf8(gp::tr(kTexts, "Fast mode")), widget);
    fast->setObjectName(QStringLiteral("fast"));
    fast->setChecked(settings.check("fast", false));
    form->addRow(fast);
    return widget;
}

extern "C" GP_EXPORT void gp_settings_values(void *widget, gp_string_fn values, void *context)
{
    gp::Settings settings;
    settings.set("fast", static_cast<QWidget *>(widget)->findChild<QCheckBox *>(QStringLiteral("fast"))->isChecked());
    values(context, settings.format().c_str());
}
```

### Results and errors

- Functions returning `int` return `GP_OK` or an error code. Functions returning a handle return `NULL` on error and put the code in `*code`.
- On error, write an explanation into `err`, in the interface's language, as UTF-8: `err_size` bytes including the final NUL.

| Code | Meaning |
| --- | --- |
| `GP_ERROR` | Anything else; see the message |
| `GP_ERROR_MEMORY` | Not enough memory |
| `GP_ERROR_MODEL` | A model is missing, damaged or not supported |
| `GP_ERROR_TOO_LONG` | An input is too long for the model |
| `GP_ERROR_UNSUPPORTED` | No model can do this (such as that language pair) |

### Threads and memory

- A handle (`gp_ocr`, `gp_translator`) is used by one thread at a time.
- The plugin's other functions may be called from any thread, but not at the same time.
- Strings and structures passed to callbacks are valid during the call only; Glimpse copies what it keeps.
- All paths and texts are UTF-8.

### Loading cost

To show a plugin in the Plugins page and read its models, Glimpse loads its entry briefly, calls `gp_set_language()`, `gp_get_info()` and `gp_list_models()`, and unloads it again. Loading the entry should therefore be cheap. Large dependencies such as ONNX Runtime or llama.cpp belong in `gp_ocr_open()` or `gp_translator_open()`.

## Translating a plugin's texts

Glimpse tells a plugin its interface language through `gp_set_language()`. The names, descriptions, model names and messages the plugin returns should be in that language, or in English without a translation. The translations are the plugin's own; Glimpse provides none.

A plugin that wants no translation tools can use the small helper in `plugin-api/glimpse_plugin_text.h`. It needs the C++ standard library only:

```cpp
#include "glimpse_plugin_text.h"

static const gp::Text kTexts[] = {
    {"Tesseract language: %1", "Tesseract 语言：%1", "Tesseract 言語：%1"},
    {"Tesseract failed to recognize the image.", "Tesseract 识别图像失败。",
     "Tesseract は画像を認識できませんでした。"},
    {nullptr, nullptr, nullptr},
};

extern "C" GP_EXPORT void gp_set_language(const char *language)
{
    gp::setLanguage(language);
}

// In use:
std::string name = gp::arg(gp::tr(kTexts, "Tesseract language: %1"), "日本語");
```

Each row is the English text, its Simplified Chinese and its Japanese; the English is what is looked up. A plugin using Qt may translate its own way, but must not install a global translator (`QCoreApplication::installTranslator`), which would affect Glimpse itself.

## Libraries

- **Glimpse's own libraries can be used directly**: Qt 6 (Core, Gui and Widgets) and the C and C++ runtime of its compiler (MinGW on Windows, GCC on Linux). They are loaded already when the plugin is, and its references to them resolve to those copies; a plugin does not, and should not, bring them.
  - A plugin using Qt must be built with Glimpse's compiler and set `gp_info.qt` to the Qt it was built with.
  - It must not create a `QCoreApplication` or install translators.
  - It may only use the Qt modules Glimpse ships (Core and Gui, and Widgets for a settings window).
- **Everything else lies in the plugin's own folder**:
  - Windows: the entry is loaded from the plugin's folder. An entry loading further libraries of its folder loads them by their full paths, the ones others depend on first: Windows does not look for a library's dependencies in its folder.
  - Linux: the libraries find each other through `RUNPATH=$ORIGIN`.
- A plugin without Qt can be built with any compiler: Firefox's is built with MSVC, and talks to Glimpse through the C interface only.

## Building

### In Glimpse's source tree

The existing plugins are built in the source tree and make good examples:

| Folder | Plugin | Notes |
| --- | --- | --- |
| `plugin-src/paddle/` | `ocr-paddle` | Qt; loads ONNX Runtime from its folder at run time; gives `GP_OCR_SEGMENTS` |
| `plugin-src/tesseract/` | `ocr-tesseract` | Qt; Tesseract linked statically; a model per language; makes its settings window with Qt Widgets |
| `plugin-src/llama/` | `translate-llama` | Qt; loads llama.cpp at run time; models the user chooses, which take prompts; settings described in JSON |
| `bergamot/` | `translate-firefox` | No Qt, built with MSVC; uses `glimpse_plugin_text.h` |

`cmake/Plugins.cmake` has two functions:

```cmake
# The entry: hidden symbols, no "lib" prefix on Windows, RUNPATH=$ORIGIN on Linux
glimpse_plugin_library(glimpse-example plugin-src/example/glimpse_example.cpp)
target_link_libraries(glimpse-example PRIVATE Qt6::Core)

# Lays the plugin out in build/plugins/<id>/ with its plugin.json; the target plugin-zips packs it
glimpse_engine_plugin(translate-example LIBRARY glimpse-example FILES ${EXTRA_LIBRARIES})
```

Each plugin's version is at the top of `cmake/Plugins.cmake` (`GLIMPSE_PLUGIN_VERSION_<id>`). Built, the plugins are in `build/plugins/`, where the Glimpse of the build uses them.

### On its own

A plugin can also be built entirely apart from Glimpse, with the two headers in `plugin-api/`:

```cmake
cmake_minimum_required(VERSION 3.21)
project(glimpse-example CXX)
add_library(glimpse-example SHARED example.cpp)
target_include_directories(glimpse-example PRIVATE path/to/glimpse/plugin-api)
target_compile_definitions(glimpse-example PRIVATE GLIMPSE_PLUGIN_PLATFORM="windows-x64")
set_target_properties(glimpse-example PROPERTIES CXX_VISIBILITY_PRESET hidden PREFIX "")
# Linux:
# set_target_properties(glimpse-example PROPERTIES BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "$ORIGIN")
```

## A minimal plugin

A translation plugin that builds and runs. It has no models and only marks each text with its target language, to show the interface's shape:

```cpp
#include "glimpse_plugin.h"
#include "glimpse_plugin_text.h"

#include <string>

namespace {
const gp::Text kTexts[] = {
    {"Marks each text with its target language.", "给每段文字标上目标语言。",
     "各テキストに翻訳先の言語を付けます。"},
    {nullptr, nullptr, nullptr},
};
}

struct gp_translator {}; // nothing to keep between calls

extern "C" {

GP_EXPORT void gp_get_info(gp_info *info)
{
    info->api = GP_API_VERSION;
    info->capabilities = GP_TRANSLATE;
    info->ocr_output = GP_OCR_LINES;
    info->name = "Example";
    info->description = gp::tr(kTexts, "Marks each text with its target language.");
    info->details = "";
    info->platform = GLIMPSE_PLUGIN_PLATFORM;
    info->qt = "";
}

GP_EXPORT void gp_set_language(const char *language) { gp::setLanguage(language); }

GP_EXPORT void gp_list_models(gp_model_fn, void *) {} // no models

GP_EXPORT int gp_translate_needs(const gp_translation *, gp_id_fn, void *, char *, int) { return GP_OK; }

GP_EXPORT gp_translator *gp_translator_open(const char *, const char *, const char *, int *code, char *, int)
{
    *code = GP_OK;
    return new gp_translator;
}

GP_EXPORT int gp_translate(gp_translator *, const gp_translation *t, gp_text_fn result, void *context, char *, int)
{
    for (int i = 0; i < t->count; ++i) {
        const std::string text = std::string("[") + t->target_name + "] " + t->texts[i];
        result(context, i, text.c_str());
    }
    return GP_OK;
}

GP_EXPORT void gp_translator_close(gp_translator *translator) { delete translator; }

} // extern "C"
```

An engine with models lists them in `gp_list_models()`, reports the ids it needs in `gp_translate_needs()`, and reads their files from `models_dir/<model id>/` in `gp_translate()`. See `bergamot/glimpse_bergamot.cpp` for a complete one.

## Packing and installing

A plugin zip holds `plugin.json` and the plugin's files, at its top or in one folder.

1. Put the entry and what it needs in a folder, and write its `plugin.json`:

   ```
   cmake -DDIR=<folder> -DID=translate-example -DVERSION=1.0.0 -DLIBRARY=glimpse-example.dll ^
         -P tools/plugin-manifest.cmake
   ```

2. Pack it:

   ```
   cmake -DDIR=<folder> -DZIP=glimpse-plugin-translate-example-1.0.0-api2-windows-x64.zip ^
         -P tools/pack-plugin.cmake
   ```

3. Install it in Glimpse with **Settings > Plugins > Install from Files**.

While developing, the folder can also go straight into the plugin folder (or `plugins/` of a build), and Glimpse restarted. The Plugins page shows the plugin's state; hovering an engine shows what it said through `gp_get_info()`, and an unusable one says why.

## Versions and publishing

- **The plugin's version** (`version` in `plugin.json`): raised whenever anything in the plugin changes. Glimpse offers updates by it.
- **The interface version** (`GP_API_VERSION`): Glimpse raises it when the interface changes incompatibly; plugins of an older one are marked as needing an update.
- Published zips are named `glimpse-plugin-<id>-<version>-api<interface version>-<platform>.zip`. Glimpse's own engine plugins are built along with Glimpse's releases and uploaded to the package registry; the homepage's `plugins.json` lists the newest of each.

## Where an engine appears in Glimpse

Glimpse lists every engine plugin in the plugin folder (and in a build's `plugins/`), in the list of text recognition or translation engines its category puts it in, with the name and description it gives; nothing in Glimpse changes for it.

Glimpse's own four engines (`ocr-paddle`, `ocr-tesseract`, `translate-firefox`, `translate-llama`) are listed before they are installed too, and offered for download when first used. That list is in `src/plugins/Engine.cpp`.
