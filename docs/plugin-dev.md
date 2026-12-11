---
description: 为 Glimpse 开发引擎插件：插件的结构、plugin.json、C 接口、模型、翻译、依赖、构建、打包和发布。
---

# 插件开发

本文面向想为 Glimpse 编写引擎插件的开发者。使用插件请参见[插件](./plugins)。

接口的权威定义是源代码中的 [`plugin-api/glimpse_plugin.h`](https://github.com/ChickenSeller/glimpse/blob/master/plugin-api/glimpse_plugin.h)，本文是它的说明。两者不一致时，以头文件为准。

## 概念

插件分两种：

| 种类 | 是什么 | 例子 |
| --- | --- | --- |
| 引擎插件 | 一个动态库（入口库），实现统一的 C 接口，另带它需要的其他库 | `ocr-paddle`（PaddleOCR + ONNX Runtime） |
| 模型插件 | 只有数据文件，由所属引擎读取 | `ocr-paddle-ppocrv6-small`、`translate-firefox-ja-en` |

与引擎有关的一切都由引擎插件自己提供：

- 名称、说明和错误信息，以及它们各语言的翻译；
- 它能用的模型：名称、版本、文件、下载地址和校验和；
- 一次识别或翻译需要哪些模型；
- 识别或翻译本身。

Glimpse 只知道引擎的 id，负责下载、校验、安装、更新和界面。

引擎插件通过 `gp_info.capabilities` 声明自己的分类：文字识别（`GP_OCR`）或翻译（`GP_TRANSLATE`），也可以两者都是。安装后，它会以自己的名称自动出现在 Glimpse 对应的引擎列表里，Glimpse 不需要做任何修改。引擎有自己的设置时，列表旁边会显示 **高级...** 按钮，窗口的内容由插件决定（见[设置](#设置)）。

每个插件装在插件目录下自己的文件夹里：

```
plugins/
  ocr-paddle/                    引擎插件
    plugin.json
    glimpse-paddle.dll           入口库
    onnxruntime.dll              它需要的其他库
  ocr-paddle-ppocrv6-small/      模型插件
    plugin.json
    PP-OCRv6_small_det.onnx
    ...
```

插件目录的位置见 **设置 > 插件** 底部，通常是程序文件夹下的 `plugins`。

## plugin.json

`plugin.json` 只写不加载插件也需要知道的信息：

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

| 字段 | 说明 |
| --- | --- |
| `id` | 小写字母、数字、`.`、`_`、`-`。引擎插件以功能开头：文字识别 `ocr-`，翻译 `translate-`。模型插件的 id 是「引擎 id + `-` + 名称」，例如 `translate-llama-qwen3-4b` |
| `version` | 插件自己的版本号，如 `2.0.0`。内容有任何变化都要升高 |
| `kind` | `engine` 或 `model` |
| `library` | 引擎插件：入口库的文件名，必须在 `files` 里 |
| `engine` | 模型插件：所属引擎插件的 id |
| `files` | 插件的所有文件（不含 `plugin.json`）：相对路径（用 `/` 分隔）、SHA-256（小写十六进制）、大小。安装时逐个校验 |

名称、说明、适用系统、接口版本等不写在 `plugin.json` 里，而是由入口库通过 `gp_get_info()` 提供。模型插件的 `plugin.json` 由 Glimpse 在模型下载完成后按引擎提供的信息写入，模型插件的开发者不需要手写。

## 入口库

入口库用 C 链接导出 `glimpse_plugin.h` 中的函数。所有引擎都要导出：

| 函数 | 作用 |
| --- | --- |
| `gp_get_info(gp_info *)` | 说明自己：接口版本、能力、名称、说明、详情、适用系统、构建时的 Qt 版本 |
| `gp_set_language(const char *)` | 此后返回的文字使用这种语言（`en`、`zh_CN`、`ja`……），没有翻译时用英文 |
| `gp_list_models(gp_model_fn, void *)` | 逐个列出可用的模型；没有模型的引擎什么也不调用 |

然后按能力导出对应的函数组。`gp_info.capabilities` 声明了哪项能力，就必须导出哪一组，否则 Glimpse 不会使用这个插件。有自己设置的引擎再导出[设置](#设置)函数。

### gp_info

```c
info->api = GP_API_VERSION;       // 必须是头文件中的版本
info->capabilities = GP_OCR;      // GP_OCR、GP_TRANSLATE，可以组合
info->ocr_output = GP_OCR_LINES;  // 文字识别的结果形式，见下文
info->name = "Tesseract";         // 显示名称
info->description = "…";          // 设置页显示的一两句说明，可为空
info->details = "Tesseract 5.5.3";// 内部用了什么，可为空
info->platform = "windows-x64";   // 或 "linux-x64"
info->qt = QT_VERSION_STR;        // 用了 Qt 时为构建时的版本，否则为 ""
```

字符串由插件持有，在插件加载期间、下一次 `gp_set_language()` 之前有效。

Glimpse 在以下情况不使用插件，并在插件页说明原因：

- `api` 不等于 Glimpse 的 `GP_API_VERSION`；
- `platform` 与当前系统不符；
- `qt` 比 Glimpse 自带的 Qt 新。

### 文字识别（GP_OCR）

```c
int    gp_ocr_needs(const char *languages, gp_id_fn need, void *context, char *err, int err_size);
gp_ocr *gp_ocr_open(const char *plugin_dir, const char *models_dir, const char *languages,
                    const char *options, int *code, char *err, int err_size);
int    gp_ocr_recognize(gp_ocr *ocr, const gp_image *image, gp_region_fn region, void *context,
                        char *err, int err_size);
void   gp_ocr_close(gp_ocr *ocr);
```

- `languages` 是逗号分隔的 Glimpse 语言代码，如 `"zh_CN,en"`。目前有 `zh_CN`、`zh_TW`、`en`、`ja`、`fr`，以后可能增加，不认识的代码应当忽略。
- `gp_ocr_needs()` 对识别这些语言需要的每个模型调用一次 `need(context, 模型 id)`。Glimpse 据此下载缺少的模型，然后才调用 `gp_ocr_open()`。
- `plugin_dir` 是插件自己的文件夹，`models_dir` 是插件目录。模型 `x` 的文件在 `models_dir/x/` 下。
- 图像是每像素 32 位、本机字节序的 `0xAARRGGBB`，与 `QImage::Format_RGB32` 相同。`scale` 是截图的设备像素比，200% 缩放的屏幕为 2。
- 识别结果通过 `region` 回调逐个返回：文字、在图像像素中的位置和大小、标志。

`ocr_output` 决定 Glimpse 如何整理结果：

| 值 | 插件返回 | Glimpse 的处理 |
| --- | --- | --- |
| `GP_OCR_LINES` | 按阅读顺序排好的整行；新段落的第一行带 `GP_BLOCK_START` | 原样使用，段落之间加空行 |
| `GP_OCR_SEGMENTS` | 任意顺序的文字片段（例如检测框） | 按行分组，从左到右拼接，跨栏的大间隔会另起一行 |

### 翻译（GP_TRANSLATE）

```c
typedef struct gp_translation {
    const char *const *texts; int count;  // 要翻译的段落
    const char *target;       // 目标语言代码："zh-Hans"、"zh-Hant"、"en"、"ja"、"ko"……
    const char *target_name;  // 目标语言的自称："简体中文"
    const char *model;        // 插件的模型 id，或空（由插件选择）
    const char *prompt;       // 给接受提示词的模型的指示；为空时用插件自己的
} gp_translation;

int  gp_translate_needs(const gp_translation *t, gp_id_fn need, void *context, char *err, int err_size);
gp_translator *gp_translator_open(const char *plugin_dir, const char *models_dir, const char *options,
                                  int *code, char *err, int err_size);
int  gp_translate(gp_translator *tr, const gp_translation *t, gp_text_fn result, void *context,
                  char *err, int err_size);
void gp_translator_close(gp_translator *tr);
```

- `gp_translate_needs()` 报告这次翻译需要的模型。没有任何模型能翻译时（例如不支持的语言对），返回 `GP_ERROR_UNSUPPORTED` 并写入说明。
- `gp_translate()` 对每段文字调用一次 `result(context, 序号, 译文)`。
- 一个翻译器可以在多次调用之间保留已加载的模型。Glimpse 在空闲一段时间后调用 `gp_translator_close()` 释放它。
- `options` 是引擎的设置（见[设置](#设置)），例如本地模型的 `gpu_layers=999`、`context=4096`。设置改变后，Glimpse 会关闭翻译器，下次用新的设置重新打开。

### 模型

`gp_list_models()` 对每个模型调用一次回调，传入 `gp_model`：

| 字段 | 说明 |
| --- | --- |
| `id` | 模型插件的 id，必须以「引擎 id + `-`」开头 |
| `version` | 模型的版本。比已安装的新时，Glimpse 会提供更新 |
| `name`、`description` | 显示用，使用当前语言 |
| `flags` | `GP_MODEL_DEFAULT`：默认先提供的模型；`GP_MODEL_OWN_PROMPT`：不接受 `prompt` 的翻译模型；`GP_MODEL_CHOICE`：由用户选择的翻译模型（见下文） |
| `files` | 每个文件的路径、下载地址、SHA-256（可为空）和大小（未知为 -1） |

Glimpse 从下载地址或它的镜像下载文件，有校验和的逐个校验，放进 `models_dir/<模型 id>/`，然后写入模型插件的 `plugin.json`。用户也可以从 zip 安装模型插件。

翻译引擎的模型带 `GP_MODEL_CHOICE` 时，由用户选择：Glimpse 在翻译设置中显示 **模型** 列表，在文字识别和翻译窗口中为每个模型列出一项，并把选中的 id 放进 `gp_translation.model`。没有文件的可选模型不需要下载，例如本地模型的「其他 GGUF 模型文件」，文件在它的设置中选择。

### 设置

引擎有自己的设置（提示词、GPU 用量等）时，导出下面的函数，Glimpse 就会在引擎旁边显示 **高级...** 按钮：

| 函数 | 作用 |
| --- | --- |
| `gp_settings_form()` | 用 JSON 描述设置窗口的内容，Glimpse 照着画出窗口 |
| `gp_settings_widget(parent, values)` 和 `gp_settings_values(widget, fn, context)` | 插件自己用 Qt Widgets 做窗口的内容 |

两种方式可以只用一种，也可以都提供；都提供时，Glimpse 使用插件自己的窗口。

Glimpse 按引擎保存设置值，在 `gp_ocr_open()` 或 `gp_translator_open()` 时作为 `options` 传给插件。值的格式是 `key=value` 行，值里的反斜杠和换行写成 `\\` 和 `\n`。`plugin-api/glimpse_plugin_settings.h` 提供读写这种格式的 `gp::Settings`，只依赖 C++ 标准库。

**JSON 描述**：`gp_settings_form()` 返回的 JSON 使用当前界面语言，在下一次 `gp_set_language()` 之前有效。Glimpse 画出窗口，并提供 **恢复默认** 按钮；只保存与默认值不同的值，所以插件以后改了默认值，没改过的用户会跟着变。

| `type` | 控件 | 其他字段 |
| --- | --- | --- |
| `label` | 一段说明文字 | `text` |
| `group` | 带标题的分组 | `title`、`items` |
| `text` | 单行文本框 | `placeholder`、`password` |
| `multiline` | 多行文本框 | `rows` |
| `number` | 数字框 | `min`、`max`、`step`、`decimals`、`suffix` |
| `check` | 复选框（值为 `true`/`false`） | |
| `choice` | 下拉列表 | `choices`：`[{"value": …, "text": …}]` |
| `file`、`folder` | 路径框和「浏览...」按钮 | `filter`（文件类型，如 `GGUF (*.gguf)`） |

除 `label` 和 `group` 外，每个控件都有 `key`、`label`、`default`，可以有 `help`（显示在控件下方的说明）。`label` 原样显示，标点由插件自己带（`"模型："`）。翻译引擎的 `prompt` 设置就是它的提示词：文字识别和翻译窗口会显示它，并可以为窗口自己的翻译修改它，改过的提示词放在 `gp_translation.prompt` 里。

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

**插件自己的窗口**：用 Qt Widgets 的插件（需与 Glimpse 用相同的编译器构建）可以导出 `gp_settings_widget()`，在 `parent`（一个 `QWidget *`）下创建一个子控件，按 `values` 显示当前设置。Glimpse 把它放进带「确定」和「取消」的窗口；用户单击「确定」时调用 `gp_settings_values()` 取回设置值，然后删除它。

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

### 结果和错误

- 返回 `int` 的函数返回 `GP_OK` 或错误码；返回句柄的函数出错时返回 `NULL`，并把错误码写入 `*code`。
- 出错时，把说明（使用当前界面语言，UTF-8）写入 `err`。缓冲区共 `err_size` 字节，包含结尾的 NUL。

| 错误码 | 含义 |
| --- | --- |
| `GP_ERROR` | 其他错误，见说明 |
| `GP_ERROR_MEMORY` | 内存不足 |
| `GP_ERROR_MODEL` | 模型缺失、损坏或不支持 |
| `GP_ERROR_TOO_LONG` | 输入对模型来说太长 |
| `GP_ERROR_UNSUPPORTED` | 没有模型能做这件事（例如这个语言对） |

### 线程和内存

- 一个句柄（`gp_ocr`、`gp_translator`）同一时间只会在一个线程上使用。
- 插件的其他函数可能在任何线程上被调用，但不会被同时调用。
- 传给回调的字符串和结构只在回调期间有效，Glimpse 会自行复制。
- 所有路径和文字都是 UTF-8。

### 加载开销

Glimpse 为了在插件页显示信息、读取模型清单，会短暂加载入口库，调用 `gp_set_language()`、`gp_get_info()`、`gp_list_models()` 后再卸载。因此入口库加载时不要做耗时的工作。ONNX Runtime、llama.cpp 这类大型依赖应当在 `gp_ocr_open()` 或 `gp_translator_open()` 时才加载。

## 翻译插件自己的文字

Glimpse 通过 `gp_set_language()` 告诉插件当前界面语言。插件返回的名称、说明、模型名称和错误信息都应使用这种语言，没有翻译时使用英文。翻译放在插件自己里面，Glimpse 不提供。

不想引入翻译工具的插件，可以用 `plugin-api/glimpse_plugin_text.h` 中的小工具。它只依赖 C++ 标准库：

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

// 使用：
std::string name = gp::arg(gp::tr(kTexts, "Tesseract language: %1"), "日本語");
```

表的每一行依次是英文原文、简体中文和日文，以表中第一列的英文作为查找键。用 Qt 的插件也可以用自己的方式，但不能安装全局翻译器（`QCoreApplication::installTranslator`），以免影响 Glimpse 本身。

## 依赖库

- **可以直接使用 Glimpse 自带的库**：Qt 6（Core、Gui、Widgets）和编译器的 C/C++ 运行库（Windows 上是 MinGW，Linux 上是 GCC）。插件加载时它们已经在进程里，插件对它们的引用会直接用这些已加载的库，插件不必、也不应携带它们。
  - 用 Qt 的插件必须用与 Glimpse 相同的编译器构建，`gp_info.qt` 填写构建时的 Qt 版本。
  - 不能创建 `QCoreApplication`，也不能安装翻译器。
  - 只能用 Glimpse 带的 Qt 模块（Core、Gui，以及做设置窗口用的 Widgets）。
- **其他依赖都放在插件自己的文件夹里**：
  - Windows：入口库从插件文件夹加载。入口库要加载文件夹里的其他库时，请用完整路径加载，并先加载被依赖的库，因为 Windows 不会在入口库所在的文件夹里查找依赖。
  - Linux：库之间通过 `RUNPATH=$ORIGIN` 互相找到。
- 不用 Qt 的插件可以用任何编译器构建，例如 Firefox 翻译插件就是用 MSVC 构建的，它只通过 C 接口与 Glimpse 交互。

## 构建

### 在 Glimpse 源码树中

现有插件都在源码树中构建，可以作为参考：

| 目录 | 插件 | 要点 |
| --- | --- | --- |
| `plugin-src/paddle/` | `ocr-paddle` | 用 Qt；运行时从插件文件夹加载 ONNX Runtime；返回 `GP_OCR_SEGMENTS` |
| `plugin-src/tesseract/` | `ocr-tesseract` | 用 Qt；静态链接 Tesseract；每种语言一个模型；设置窗口由插件自己用 Qt Widgets 做 |
| `plugin-src/llama/` | `translate-llama` | 用 Qt；运行时加载 llama.cpp；模型由用户选择、接受提示词；设置窗口用 JSON 描述 |
| `bergamot/` | `translate-firefox` | 不用 Qt，MSVC 构建；用 `glimpse_plugin_text.h` |

`cmake/Plugins.cmake` 提供两个函数：

```cmake
# 入口库：隐藏符号，Windows 上不加 lib 前缀，Linux 上 RUNPATH=$ORIGIN
glimpse_plugin_library(glimpse-example plugin-src/example/glimpse_example.cpp)
target_link_libraries(glimpse-example PRIVATE Qt6::Core)

# 在 build/plugins/<id>/ 中放好插件并写入 plugin.json，plugin-zips 目标会打包它
glimpse_engine_plugin(translate-example LIBRARY glimpse-example FILES ${EXTRA_LIBRARIES})
```

插件的版本号写在 `cmake/Plugins.cmake` 开头（`GLIMPSE_PLUGIN_VERSION_<id>`）。构建后插件就在 `build/plugins/` 里，构建出来的 Glimpse 直接使用它们。

### 独立构建

插件也可以完全独立于 Glimpse 构建，只需要 `plugin-api/` 下的两个头文件：

```cmake
cmake_minimum_required(VERSION 3.21)
project(glimpse-example CXX)
add_library(glimpse-example SHARED example.cpp)
target_include_directories(glimpse-example PRIVATE path/to/glimpse/plugin-api)
target_compile_definitions(glimpse-example PRIVATE GLIMPSE_PLUGIN_PLATFORM="windows-x64")
set_target_properties(glimpse-example PROPERTIES CXX_VISIBILITY_PRESET hidden PREFIX "")
# Linux：
# set_target_properties(glimpse-example PROPERTIES BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "$ORIGIN")
```

## 一个最小的插件

下面是一个可以编译运行的翻译插件。它没有模型，只是给每段文字加上目标语言的标记，用来演示接口的结构：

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

struct gp_translator {}; // 这个引擎没有要保留的状态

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

GP_EXPORT void gp_list_models(gp_model_fn, void *) {} // 没有模型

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

需要模型的引擎，在 `gp_list_models()` 中列出模型，在 `gp_translate_needs()` 中报告需要的模型 id，在 `gp_translate()` 中从 `models_dir/<模型 id>/` 读取文件。完整做法见 `bergamot/glimpse_bergamot.cpp`。

## 打包和安装

插件 zip 中是 `plugin.json` 和插件的文件，可以放在 zip 的顶层，也可以放在一个文件夹里。

1. 把入口库和依赖放进一个文件夹，生成 `plugin.json`：

   ```
   cmake -DDIR=<文件夹> -DID=translate-example -DVERSION=1.0.0 -DLIBRARY=glimpse-example.dll ^
         -P tools/plugin-manifest.cmake
   ```

2. 打包：

   ```
   cmake -DDIR=<文件夹> -DZIP=glimpse-plugin-translate-example-1.0.0-api2-windows-x64.zip ^
         -P tools/pack-plugin.cmake
   ```

3. 在 Glimpse 中用 **设置 > 插件 > 从文件安装** 安装。

开发时也可以直接把文件夹放进插件目录（或构建目录的 `plugins/`）再重启 Glimpse。插件页会显示插件的状态；鼠标停在引擎上，可以看到它通过 `gp_get_info()` 报告的信息。如果插件不可用，插件页会写出原因。

## 版本和发布

- **插件版本**（`plugin.json` 的 `version`）：插件内容有任何变化都升高。Glimpse 据此提供更新。
- **接口版本**（`GP_API_VERSION`）：接口有不兼容的变化时，Glimpse 会升高它。旧接口的插件会被标为需要更新。
- 发布用的 zip 命名为 `glimpse-plugin-<id>-<版本>-api<接口版本>-<平台>.zip`。Glimpse 官方的引擎插件随 Glimpse 的发布流程构建，上传到软件包仓库，主页的 `plugins.json` 列出每个插件的最新版本。

## 引擎在 Glimpse 中出现的位置

Glimpse 列出插件目录（以及构建目录的 `plugins/`）中的每个引擎插件，按它声明的分类放进文字识别或翻译的引擎列表，名称和说明都来自插件，不需要修改 Glimpse。

Glimpse 自己的四个引擎（`ocr-paddle`、`ocr-tesseract`、`translate-firefox`、`translate-llama`）在安装之前也会列出，用户第一次使用时会提示下载。这份清单在 `src/plugins/Engine.cpp` 中。
