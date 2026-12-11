---
description: Glimpse のエンジンプラグインの開発：構成、plugin.json、C インターフェース、モデル、翻訳、依存ライブラリ、ビルド、パッケージ化と公開。
---

# プラグイン開発

このページは、Glimpse のエンジンプラグインを作りたい開発者向けです。プラグインの使い方は[プラグイン](./plugins)を参照してください。

インターフェースの正式な定義はソースコードの [`plugin-api/glimpse_plugin.h`](https://github.com/ChickenSeller/glimpse/blob/master/plugin-api/glimpse_plugin.h) で、このページはその解説です。両者が食い違う場合はヘッダーが正しいものとします。

## 概要

プラグインには 2 種類あります。

| 種類 | 内容 | 例 |
| --- | --- | --- |
| エンジンプラグイン | 共通の C インターフェースを実装した共有ライブラリ（エントリー）と、それが必要とするほかのライブラリ | `ocr-paddle`（PaddleOCR + ONNX Runtime） |
| モデルプラグイン | データファイルだけ。所属するエンジンが読み込みます | `ocr-paddle-ppocrv6-small`、`translate-firefox-ja-en` |

エンジンに関することはすべてエンジンプラグイン自身が提供します。

- 名前、説明、メッセージと、それぞれの言語への翻訳
- 使えるモデル：名前、バージョン、ファイル、ダウンロード元、チェックサム
- 認識や翻訳にどのモデルが必要か
- 認識・翻訳そのもの

Glimpse が知っているのはエンジンの id だけです。ダウンロード、検証、インストール、更新と画面を受け持ちます。

エンジンプラグインは `gp_info.capabilities` で自分の分類を宣言します：文字認識（`GP_OCR`）、翻訳（`GP_TRANSLATE`）、またはその両方。インストールすると、Glimpse を変更しなくても、該当するエンジンの一覧に自分の名前で自動的に表示されます。独自の設定を持つエンジンには一覧の横に **詳細...** ボタンが表示され、そのウィンドウの内容はプラグインが決めます（[設定](#設定)を参照）。

各プラグインは、プラグインのフォルダーの中にそれぞれのフォルダーを持ちます。

```
plugins/
  ocr-paddle/                    エンジンプラグイン
    plugin.json
    glimpse-paddle.dll           エントリー
    onnxruntime.dll              必要なほかのライブラリ
  ocr-paddle-ppocrv6-small/      モデルプラグイン
    plugin.json
    PP-OCRv6_small_det.onnx
    ...
```

プラグインのフォルダーの場所は **設定 > プラグイン** の下部に表示されます。通常はプログラムフォルダーの `plugins` です。

## plugin.json

`plugin.json` には、プラグインを読み込まなくても必要な情報だけを書きます。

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

| フィールド | 説明 |
| --- | --- |
| `id` | 英小文字、数字、`.`、`_`、`-`。エンジンは機能名で始めます（文字認識は `ocr-`、翻訳は `translate-`）。モデルの id は「エンジンの id + `-` + 名前」です。例：`translate-llama-qwen3-4b` |
| `version` | プラグイン自身のバージョン（例：`2.0.0`）。内容が少しでも変わったら上げます |
| `kind` | `engine` または `model` |
| `library` | エンジン：エントリーのファイル名。`files` に含まれている必要があります |
| `engine` | モデル：所属するエンジンプラグインの id |
| `files` | `plugin.json` 以外のすべてのファイル：相対パス（`/` 区切り）、SHA-256（小文字の 16 進数）、サイズ。インストール時に 1 つずつ検証されます |

名前、説明、対象のシステム、インターフェースのバージョンなどは `plugin.json` には書かず、エントリーが `gp_get_info()` で示します。モデルプラグインの `plugin.json` は、モデルのダウンロード後にエンジンの情報をもとに Glimpse が書き込むので、手で書く必要はありません。

## エントリー

エントリーは `glimpse_plugin.h` の関数を C リンケージでエクスポートします。すべてのエンジンがエクスポートする関数は次のとおりです。

| 関数 | 役割 |
| --- | --- |
| `gp_get_info(gp_info *)` | 自分について示す：インターフェースのバージョン、機能、名前、説明、詳細、対象のシステム、ビルド時の Qt |
| `gp_set_language(const char *)` | 以後返すテキストの言語（`en`、`zh_CN`、`ja`……）。翻訳がなければ英語 |
| `gp_list_models(gp_model_fn, void *)` | 使えるモデルを 1 つずつ通知します。モデルのないエンジンは何も呼びません |

さらに、持っている機能ごとに対応する関数群をエクスポートします。`gp_info.capabilities` で示した機能の関数がそろっていないと、Glimpse はそのプラグインを使いません。独自の設定を持つエンジンは[設定](#設定)の関数もエクスポートします。

### gp_info

```c
info->api = GP_API_VERSION;       // ヘッダーのバージョン
info->capabilities = GP_OCR;      // GP_OCR、GP_TRANSLATE（組み合わせ可）
info->ocr_output = GP_OCR_LINES;  // 文字認識の結果の形（後述）
info->name = "Tesseract";         // 表示名
info->description = "…";          // 設定に表示する 1～2 文の説明。空でも可
info->details = "Tesseract 5.5.3";// 内部で使っているもの。空でも可
info->platform = "windows-x64";   // または "linux-x64"
info->qt = QT_VERSION_STR;        // Qt を使う場合はビルド時のバージョン、使わない場合は ""
```

文字列はプラグインが保持し、読み込まれている間、次の `gp_set_language()` までの間有効です。

次の場合、Glimpse はプラグインを使わず、理由をプラグインのページに表示します。

- `api` が Glimpse の `GP_API_VERSION` と違う
- `platform` が別のシステム
- `qt` が Glimpse 付属の Qt より新しい

### 文字認識（GP_OCR）

```c
int    gp_ocr_needs(const char *languages, gp_id_fn need, void *context, char *err, int err_size);
gp_ocr *gp_ocr_open(const char *plugin_dir, const char *models_dir, const char *languages,
                    const char *options, int *code, char *err, int err_size);
int    gp_ocr_recognize(gp_ocr *ocr, const gp_image *image, gp_region_fn region, void *context,
                        char *err, int err_size);
void   gp_ocr_close(gp_ocr *ocr);
```

- `languages` は Glimpse の言語コードをコンマで区切ったものです（例：`"zh_CN,en"`）。現在は `zh_CN`、`zh_TW`、`en`、`ja`、`fr` で、今後増えることがあります。知らないコードは無視してください。
- `gp_ocr_needs()` は、それらの言語の認識に必要なモデルごとに `need(context, モデルの id)` を呼びます。Glimpse は足りないモデルをダウンロードしてから `gp_ocr_open()` を呼びます。
- `plugin_dir` はプラグイン自身のフォルダー、`models_dir` はプラグインのフォルダーです。モデル `x` のファイルは `models_dir/x/` にあります。
- 画像は 1 ピクセル 32 ビットで、ネイティブのバイト順の `0xAARRGGBB` です（`QImage::Format_RGB32` と同じ）。`scale` はキャプチャのデバイスピクセル比で、200% のディスプレイでは 2 です。
- 認識結果は `region` で 1 つずつ返します：テキスト、画像のピクセル単位の位置と大きさ、フラグ。

`ocr_output` で、Glimpse による結果の扱いが決まります。

| 値 | プラグインが返すもの | Glimpse の処理 |
| --- | --- | --- |
| `GP_OCR_LINES` | 読み順に並んだ行。段落の最初の行に `GP_BLOCK_START` | そのまま使い、段落の間に空行を入れます |
| `GP_OCR_SEGMENTS` | 順不同の断片（検出枠など） | 行ごとにまとめて左から右へつなぎ、段組みほどの大きな間隔では行を分けます |

### 翻訳（GP_TRANSLATE）

```c
typedef struct gp_translation {
    const char *const *texts; int count;  // 翻訳する段落
    const char *target;       // 翻訳先の言語コード："zh-Hans"、"zh-Hant"、"en"、"ja"、"ko"……
    const char *target_name;  // 翻訳先の言語の自称："简体中文"
    const char *model;        // プラグインのモデルの id、または空（プラグインが選ぶ）
    const char *prompt;       // プロンプトを受け付けるモデルへの指示。空でも可
} gp_translation;

int  gp_translate_needs(const gp_translation *t, gp_id_fn need, void *context, char *err, int err_size);
gp_translator *gp_translator_open(const char *plugin_dir, const char *models_dir, const char *options,
                                  int *code, char *err, int err_size);
int  gp_translate(gp_translator *tr, const gp_translation *t, gp_text_fn result, void *context,
                  char *err, int err_size);
void gp_translator_close(gp_translator *tr);
```

- `gp_translate_needs()` は、その翻訳に必要なモデルを報告します。どのモデルでも翻訳できない場合（対応していない言語ペアなど）は、`GP_ERROR_UNSUPPORTED` を返して説明を書き込みます。
- `gp_translate()` は、各テキストについて `result(context, 番号, 訳文)` を 1 回ずつ呼びます。
- 翻訳器は、読み込んだモデルを次の呼び出しまで保持できます。Glimpse は一定時間使わないと `gp_translator_close()` で解放します。
- `options` はエンジンの設定です（[設定](#設定)を参照。ローカルモデルの `gpu_layers=999`、`context=4096` など）。設定が変わると、Glimpse は翻訳器を閉じ、次は新しい設定で開き直します。

### モデル

`gp_list_models()` は、モデルごとにコールバックを 1 回呼び、`gp_model` を渡します。

| フィールド | 説明 |
| --- | --- |
| `id` | モデルプラグインの id。「エンジンの id + `-`」で始まる必要があります |
| `version` | モデルのバージョン。インストール済みより新しいと、Glimpse が更新を提案します |
| `name`、`description` | 表示用。現在の言語で |
| `flags` | `GP_MODEL_DEFAULT`：最初に提案するモデル、`GP_MODEL_OWN_PROMPT`：`prompt` を受け付けない翻訳モデル、`GP_MODEL_CHOICE`：ユーザーが選ぶ翻訳モデル（後述） |
| `files` | 各ファイルのパス、ダウンロード元、SHA-256（空でも可）、サイズ（不明なら -1） |

Glimpse は、ダウンロード元またはそのミラーからファイルをダウンロードし、チェックサムがあるものを検証して `models_dir/<モデルの id>/` に置き、モデルプラグインの `plugin.json` を書き込みます。モデルプラグインは zip からもインストールできます。

翻訳エンジンのモデルに `GP_MODEL_CHOICE` があると、ユーザーが選べます。Glimpse は翻訳の設定に **モデル** の一覧を、文字認識・翻訳ウィンドウにモデルごとの項目を表示し、選ばれた id を `gp_translation.model` に入れます。ファイルのない選択肢はダウンロード不要です（ローカルモデルの「ほかの GGUF モデル ファイル」など。ファイルはその設定で選びます）。

### 設定

独自の設定（プロンプト、GPU の使い方など）を持つエンジンは次の関数をエクスポートします。Glimpse はエンジンの横に **詳細...** ボタンを表示します。

| 関数 | 役割 |
| --- | --- |
| `gp_settings_form()` | 設定ウィンドウの内容を JSON で記述し、Glimpse が描きます |
| `gp_settings_widget(parent, values)` と `gp_settings_values(widget, fn, context)` | プラグインが Qt Widgets で内容を自分で作ります |

どちらか一方でも両方でもかまいません。両方ある場合、Glimpse はプラグイン自身のウィンドウを使います。

Glimpse は設定の値をエンジンごとに保存し、`gp_ocr_open()` や `gp_translator_open()` の `options` として渡します。形式は `key=value` の行で、値の中のバックスラッシュと改行は `\\` と `\n` と書きます。`plugin-api/glimpse_plugin_settings.h` の `gp::Settings` でこの形式を読み書きできます（C++ 標準ライブラリだけに依存）。

**JSON で記述する**：`gp_settings_form()` が返す JSON は現在の表示言語で、次の `gp_set_language()` まで有効です。Glimpse はウィンドウを描き、**既定値に戻す** ボタンを付けます。既定値と違う値だけを保存するので、プラグインが後で既定値を変えると、変更していないユーザーにはそれが反映されます。

| `type` | コントロール | ほかのフィールド |
| --- | --- | --- |
| `label` | 説明の文 | `text` |
| `group` | 見出し付きのグループ | `title`、`items` |
| `text` | 1 行のテキスト | `placeholder`、`password` |
| `multiline` | 複数行のテキスト | `rows` |
| `number` | 数値 | `min`、`max`、`step`、`decimals`、`suffix` |
| `check` | チェックボックス（`true`/`false`） | |
| `choice` | ドロップダウン リスト | `choices`：`[{"value": …, "text": …}]` |
| `file`、`folder` | パスと「参照...」ボタン | `filter`（ファイルの種類。例：`GGUF (*.gguf)`） |

`label` と `group` 以外のコントロールには `key`、`label`、`default` があり、`help`（コントロールの下に表示する説明）も付けられます。`label` はそのまま表示され、句読点はプラグインが付けます（`"モデル："`）。翻訳エンジンの `prompt` という設定はそのプロンプトです。文字認識・翻訳ウィンドウに表示され、そのウィンドウの翻訳用に変更でき、変更したプロンプトは `gp_translation.prompt` で渡されます。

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

**プラグイン自身のウィンドウ**：Qt Widgets を使うプラグイン（Glimpse と同じコンパイラーでビルド）は `gp_settings_widget()` をエクスポートできます。`parent`（`QWidget *`）の下にウィジェットを作り、`values` の設定を表示します。Glimpse はそれを OK とキャンセルのあるウィンドウに入れ、OK がクリックされると `gp_settings_values()` で値を受け取ってから削除します。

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

### 戻り値とエラー

- `int` を返す関数は `GP_OK` かエラーコードを返します。ハンドルを返す関数は、エラー時に `NULL` を返し、エラーコードを `*code` に入れます。
- エラー時は、説明を現在の表示言語の UTF-8 で `err` に書き込みます。バッファは末尾の NUL を含めて `err_size` バイトです。

| エラーコード | 意味 |
| --- | --- |
| `GP_ERROR` | その他のエラー。説明を参照 |
| `GP_ERROR_MEMORY` | メモリ不足 |
| `GP_ERROR_MODEL` | モデルがない、壊れている、または対応していない |
| `GP_ERROR_TOO_LONG` | 入力がモデルには長すぎる |
| `GP_ERROR_UNSUPPORTED` | どのモデルでもできない（その言語ペアなど） |

### スレッドとメモリ

- 1 つのハンドル（`gp_ocr`、`gp_translator`）は、同時には 1 つのスレッドからしか使われません。
- プラグインのほかの関数は任意のスレッドから呼ばれることがありますが、同時には呼ばれません。
- コールバックに渡す文字列と構造体は、その呼び出しの間だけ有効です。Glimpse は必要なものをコピーします。
- パスとテキストはすべて UTF-8 です。

### 読み込みの負荷

Glimpse は、プラグインのページに情報を表示したりモデルの一覧を読んだりするために、エントリーを一時的に読み込み、`gp_set_language()`、`gp_get_info()`、`gp_list_models()` を呼んでから解放します。そのため、エントリーの読み込み時に重い処理をしないでください。ONNX Runtime や llama.cpp のような大きな依存ライブラリは、`gp_ocr_open()` や `gp_translator_open()` で読み込むようにします。

## プラグイン自身のテキストの翻訳

Glimpse は `gp_set_language()` で現在の表示言語をプラグインに伝えます。プラグインが返す名前、説明、モデル名、メッセージはその言語にし、翻訳がなければ英語にします。翻訳はプラグイン自身が持ちます。Glimpse は提供しません。

翻訳ツールを使いたくない場合は、`plugin-api/glimpse_plugin_text.h` の小さな仕組みを使えます。C++ の標準ライブラリだけに依存します。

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

// 使い方：
std::string name = gp::arg(gp::tr(kTexts, "Tesseract language: %1"), "日本語");
```

表の各行は英語の原文、簡体字中国語、日本語の順で、英語の原文で検索します。Qt を使うプラグインは独自の方法でもかまいませんが、Glimpse 本体に影響するため、グローバルな翻訳器（`QCoreApplication::installTranslator`）はインストールしないでください。

## 依存ライブラリ

- **Glimpse 付属のライブラリはそのまま使えます**：Qt 6（Core、Gui、Widgets）と、コンパイラーの C/C++ ランタイム（Windows では MinGW、Linux では GCC）。プラグインが読み込まれる時点でプロセスに読み込み済みで、プラグインからの参照はそれらに解決されます。プラグインが同梱する必要はなく、同梱しないでください。
  - Qt を使うプラグインは Glimpse と同じコンパイラーでビルドし、`gp_info.qt` にビルド時の Qt のバージョンを設定します。
  - `QCoreApplication` を作ったり、翻訳器をインストールしたりしないでください。
  - 使える Qt モジュールは Glimpse に付属のもの（Core、Gui と、設定ウィンドウ用の Widgets）だけです。
- **それ以外の依存ファイルはすべてプラグイン自身のフォルダーに置きます**：
  - Windows：エントリーはプラグインのフォルダーから読み込まれます。エントリーが同じフォルダーのほかのライブラリを読み込むときは、フルパスで、依存される側から先に読み込んでください。Windows はライブラリのフォルダーから依存ファイルを探しません。
  - Linux：ライブラリ同士は `RUNPATH=$ORIGIN` で見つかります。
- Qt を使わないプラグインは、どのコンパイラーでもビルドできます。Firefox 翻訳のプラグインは MSVC でビルドされ、C インターフェースだけで Glimpse とやり取りします。

## ビルド

### Glimpse のソースツリーで

既存のプラグインはソースツリーでビルドされており、参考になります。

| フォルダー | プラグイン | ポイント |
| --- | --- | --- |
| `plugin-src/paddle/` | `ocr-paddle` | Qt を使用。ONNX Runtime を実行時にフォルダーから読み込む。`GP_OCR_SEGMENTS` を返す |
| `plugin-src/tesseract/` | `ocr-tesseract` | Qt を使用。Tesseract を静的リンク。言語ごとに 1 つのモデル。設定ウィンドウを Qt Widgets で自作 |
| `plugin-src/llama/` | `translate-llama` | Qt を使用。llama.cpp を実行時に読み込む。ユーザーが選ぶ、プロンプトを受け付けるモデル。設定は JSON で記述 |
| `bergamot/` | `translate-firefox` | Qt を使わず MSVC でビルド。`glimpse_plugin_text.h` を使用 |

`cmake/Plugins.cmake` には 2 つの関数があります。

```cmake
# エントリー：シンボルを隠し、Windows では lib を付けず、Linux では RUNPATH=$ORIGIN
glimpse_plugin_library(glimpse-example plugin-src/example/glimpse_example.cpp)
target_link_libraries(glimpse-example PRIVATE Qt6::Core)

# build/plugins/<id>/ にプラグインを並べて plugin.json を書き込む。plugin-zips ターゲットがパッケージ化する
glimpse_engine_plugin(translate-example LIBRARY glimpse-example FILES ${EXTRA_LIBRARIES})
```

プラグインのバージョンは `cmake/Plugins.cmake` の冒頭（`GLIMPSE_PLUGIN_VERSION_<id>`）にあります。ビルドすると `build/plugins/` にプラグインができ、ビルドした Glimpse がそれを使います。

### 単独で

Glimpse とはまったく別にビルドすることもできます。必要なのは `plugin-api/` の 2 つのヘッダーだけです。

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

## 最小のプラグイン

ビルドして動かせる翻訳プラグインです。モデルを持たず、各テキストに翻訳先の言語を付けるだけで、インターフェースの形を示します。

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

struct gp_translator {}; // 呼び出しの間に保持するものはない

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

GP_EXPORT void gp_list_models(gp_model_fn, void *) {} // モデルなし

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

モデルを使うエンジンは、`gp_list_models()` でモデルを列挙し、`gp_translate_needs()` で必要なモデルの id を報告し、`gp_translate()` で `models_dir/<モデルの id>/` からファイルを読みます。完全な例は `bergamot/glimpse_bergamot.cpp` を参照してください。

## パッケージ化とインストール

プラグインの zip には、`plugin.json` とプラグインのファイルを入れます。zip の最上位でも、1 つのフォルダーの中でもかまいません。

1. エントリーと依存ファイルを 1 つのフォルダーに置き、`plugin.json` を作ります。

   ```
   cmake -DDIR=<フォルダー> -DID=translate-example -DVERSION=1.0.0 -DLIBRARY=glimpse-example.dll ^
         -P tools/plugin-manifest.cmake
   ```

2. パッケージ化します。

   ```
   cmake -DDIR=<フォルダー> -DZIP=glimpse-plugin-translate-example-1.0.0-api2-windows-x64.zip ^
         -P tools/pack-plugin.cmake
   ```

3. Glimpse の **設定 > プラグイン > ファイルからインストール** でインストールします。

開発中は、フォルダーをプラグインのフォルダー（またはビルドフォルダーの `plugins/`）に直接置いて Glimpse を再起動してもかまいません。プラグインのページにプラグインの状態が表示され、エンジンにマウスを重ねると `gp_get_info()` で示した情報が見られます。使えないプラグインは理由が表示されます。

## バージョンと公開

- **プラグインのバージョン**（`plugin.json` の `version`）：内容が少しでも変わったら上げます。Glimpse はこれをもとに更新を提案します。
- **インターフェースのバージョン**（`GP_API_VERSION`）：インターフェースに互換性のない変更があると Glimpse が上げます。古いバージョンのプラグインは更新が必要と表示されます。
- 公開用の zip の名前は `glimpse-plugin-<id>-<バージョン>-api<インターフェースのバージョン>-<プラットフォーム>.zip` です。Glimpse 公式のエンジンプラグインは Glimpse のリリースと一緒にビルドされ、パッケージレジストリにアップロードされます。ホームページの `plugins.json` に各プラグインの最新版が載ります。

## エンジンが Glimpse に表示される場所

Glimpse は、プラグインのフォルダー（とビルドフォルダーの `plugins/`）にあるすべてのエンジンプラグインを、宣言した分類に従って文字認識または翻訳のエンジン一覧に表示します。名前と説明はプラグインが示すもので、Glimpse を変更する必要はありません。

Glimpse 自身の 4 つのエンジン（`ocr-paddle`、`ocr-tesseract`、`translate-firefox`、`translate-llama`）は、インストール前から一覧に表示され、初めて使うときにダウンロードを提案します。この一覧は `src/plugins/Engine.cpp` にあります。
