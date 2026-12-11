/* glimpse_plugin.h: the interface of Glimpse's engine plugins, version 2.
 *
 * An engine plugin is a folder (plugins/<id>/) with a plugin.json and a
 * shared library, its entry, that exports the functions below with C
 * linkage; whatever else the engine needs (ONNX Runtime, llama.cpp...) lies
 * beside it in the same folder. Everything about an engine is the plugin's:
 * its name and texts in each language Glimpse speaks, its models (what they
 * are, where they are downloaded from), which of them a task needs, and how
 * it is done. Glimpse knows nothing of a particular engine but its id.
 *
 * plugin.json (see src/plugins/PluginStore.h) holds only what is needed
 * without loading the plugin: what it is, its version, its entry and its
 * files (checked when it is installed):
 *
 *   {"id": "ocr-paddle", "version": "2.0.0", "kind": "engine",
 *    "library": "glimpse-paddle.dll",
 *    "files": [{"path": "...", "sha256": "...", "size": 0}, ...]}
 *
 * Everything else the plugin says itself, through gp_get_info(): the
 * interface version, which must be GP_API_VERSION, the version this Glimpse
 * speaks (a plugin of another one is not used but offered for updating);
 * its capabilities; its name and description; the system and the Qt it was
 * built for.
 *
 * Categories. The capabilities are the engine's categories: an installed
 * engine plugin appears by itself among Glimpse's text recognition engines
 * (GP_OCR) or translation engines (GP_TRANSLATE), under its name.
 *
 * Settings. An engine with settings of its own (a prompt, the GPU's share...)
 * exports gp_settings_form(), gp_settings_widget(), or both: Glimpse then
 * shows an Advanced button by it, which opens a window with them. Glimpse
 * keeps their values, per engine, and passes them as the `options` of
 * gp_ocr_open() and gp_translator_open(); when they change, the engine is
 * opened anew with them.
 *
 * Models. Each model of an engine is a plugin of its own, a folder
 * <models dir>/<model id>/ with the files gp_list_models() names, which
 * Glimpse downloads (from the given address or a mirror of it), checks and
 * keeps there. Before a task, Glimpse asks which models it needs
 * (gp_ocr_needs(), gp_translate_needs()) and gets them first.
 *
 * Languages. gp_set_language() tells the plugin the language of Glimpse's
 * interface ("en", "zh_CN", "ja"; others may come); every text it returns
 * from then on (names, descriptions, messages) is in that language, or in
 * English when it has no translation. The translations are the plugin's own.
 *
 * Libraries. A plugin may use the libraries Glimpse itself is built with and
 * ships: Qt 6 (Core and Gui, and Widgets for a settings widget) and the C
 * and C++ runtime of its compiler (MinGW on Windows, GCC on Linux). They are loaded already when the plugin
 * is, and the plugin's references to them resolve to those copies: the
 * plugin brings none of them. gp_info.qt is the Qt version it was built with
 * (empty when it uses no Qt); a Glimpse with an older Qt does not use it. A
 * plugin using Qt must be built with Glimpse's compiler, and must not create
 * a QCoreApplication or install translators. Anything else it needs it
 * brings in its folder: on Linux, its libraries find each other through
 * RUNPATH $ORIGIN; on Windows Glimpse loads the entry from the folder, and an
 * entry that loads further libraries of its folder does so by their full
 * paths.
 *
 * Calls. Functions returning int return GP_OK or an error code; on error, a
 * UTF-8 message (in the interface's language) is written into err (err_size
 * bytes with the final NUL). Functions returning a handle return NULL on
 * error and set *code. A handle is used by one thread at a time; the plugin's
 * other functions may be called from any thread, one at a time. Strings and
 * structures passed to callbacks are valid during the call only. Paths and
 * texts are UTF-8. */
#ifndef GLIMPSE_PLUGIN_H
#define GLIMPSE_PLUGIN_H

#ifdef _WIN32
#  define GP_EXPORT __declspec(dllexport)
#else
#  define GP_EXPORT __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define GP_API_VERSION 2

/* Capabilities. */
#define GP_OCR 1       /* text recognition */
#define GP_TRANSLATE 2 /* translation */

/* What text recognition gives (gp_info.ocr_output). */
#define GP_OCR_LINES 0    /* text lines in reading order, a block start flagged */
#define GP_OCR_SEGMENTS 1 /* pieces in any order, which Glimpse orders and joins into lines */

/* Results. */
#define GP_OK 0
#define GP_ERROR 1             /* see the message */
#define GP_ERROR_MEMORY 2      /* not enough memory */
#define GP_ERROR_MODEL 3       /* a model is missing, damaged or not supported */
#define GP_ERROR_TOO_LONG 4    /* an input is too long for the model */
#define GP_ERROR_UNSUPPORTED 5 /* no model can do this (e.g. that language pair) */

/* What the plugin is. The strings are the plugin's own, valid while it is
 * loaded and until the next gp_set_language(). */
typedef struct gp_info {
    int api;                 /* GP_API_VERSION */
    int capabilities;        /* GP_OCR | GP_TRANSLATE */
    int ocr_output;          /* GP_OCR_LINES or GP_OCR_SEGMENTS */
    const char *name;        /* "PaddleOCR", shown in Glimpse */
    const char *description; /* a sentence or two for the settings; may be empty */
    const char *details;     /* what runs it, e.g. "ONNX Runtime 1.23.2"; may be empty */
    const char *platform;    /* the system it was built for: "windows-x64", "linux-x64" */
    const char *qt;          /* the Qt version it was built with, "6.12.0"; empty: no Qt */
} gp_info;

GP_EXPORT void gp_get_info(gp_info *info);

/* The language of the texts the plugin returns from now on. */
GP_EXPORT void gp_set_language(const char *language);

/* Called with each text: its index among the inputs, and the result. */
typedef void (*gp_text_fn)(void *context, int index, const char *text);
/* Called with each id (of a model). */
typedef void (*gp_id_fn)(void *context, const char *id);
/* Called with a text. */
typedef void (*gp_string_fn)(void *context, const char *text);

/* --- Models ------------------------------------------------------------------ */

typedef struct gp_model_file {
    const char *path;   /* in the model's folder, '/'-separated */
    const char *url;    /* where it is downloaded from */
    const char *sha256; /* hex; may be empty (not checked) */
    long long size;     /* bytes; -1 when not known */
} gp_model_file;

#define GP_MODEL_DEFAULT 1     /* the one to offer first */
#define GP_MODEL_OWN_PROMPT 2  /* translation models: they take no instructions (gp_translation.prompt) */
#define GP_MODEL_CHOICE 4      /* translation models: one the user chooses (gp_translation.model). A choice
                                  without files (e.g. "a file chosen in the settings") needs no download */

typedef struct gp_model {
    const char *id;          /* the model plugin's id: "<engine id>-<name>" */
    const char *version;
    const char *name;        /* shown in Glimpse */
    const char *description; /* may be empty */
    int flags;               /* GP_MODEL_* */
    const gp_model_file *files;
    int file_count;
} gp_model;

typedef void (*gp_model_fn)(void *context, const gp_model *model);

/* Calls `model` with each model the engine can use. */
GP_EXPORT void gp_list_models(gp_model_fn model, void *context);

/* --- Settings (optional) ---------------------------------------------------- */

/* Options and values: lines of key=value, a value's backslashes and line
 * breaks written as \\ and \n (glimpse_plugin_settings.h reads and writes
 * them). They hold what the user set, over the form's defaults.
 *
 * gp_settings_form(): the content of the settings window as JSON, in the
 * current language, valid until the next gp_set_language(). Glimpse draws
 * it, keeps the values that differ from the defaults, and has a Restore
 * Defaults button:
 *
 *   {"items": [
 *     {"type": "label", "text": "..."},
 *     {"type": "group", "title": "...", "items": [...]},
 *     {"type": "text", "key": "url", "label": "...:", "default": "", "placeholder": "", "password": false},
 *     {"type": "multiline", "key": "prompt", "label": "...", "default": "...", "rows": 6},
 *     {"type": "number", "key": "gpu_layers", "label": "...", "default": 999, "min": 0, "max": 999,
 *      "step": 1, "decimals": 0, "suffix": ""},
 *     {"type": "check", "key": "fast", "label": "...", "default": false},
 *     {"type": "choice", "key": "mode", "label": "...", "default": "a",
 *      "choices": [{"value": "a", "text": "..."}, ...]},
 *     {"type": "file", "key": "model_file", "label": "...", "default": "", "filter": "GGUF (*.gguf)"},
 *     {"type": "folder", "key": "dir", "label": "...", "default": ""}]}
 *
 * A field's "label" is shown as it is, with its punctuation ("Model:",
 * "模型："). Every field but a label and a group may have "help", a line
 * shown under it. Checks are "true" or "false" among the values, numbers their text. A
 * translation engine's setting "prompt" is its instructions: the
 * translation window shows it and can change it for its own translations
 * (gp_translation.prompt).
 *
 * gp_settings_widget(): for a plugin built with Glimpse's Qt Widgets, the
 * window's content as a widget of its own: a QWidget created as a child of
 * `parent` (a QWidget *) and showing `values`. Glimpse puts it in a window
 * with OK and Cancel, calls gp_settings_values() with it on OK, and deletes
 * it. Used rather than the form when the plugin has both. */
GP_EXPORT const char *gp_settings_form(void);
GP_EXPORT void *gp_settings_widget(void *parent, const char *values);
GP_EXPORT void gp_settings_values(void *widget, gp_string_fn values, void *context);

/* --- Text recognition (GP_OCR) --------------------------------------------- */

/* The languages to read are codes of Glimpse's: "zh_CN", "zh_TW", "en", "ja",
 * "fr" (others may come), comma-separated. */

/* Calls `need` with each model reading `languages` takes. */
GP_EXPORT int gp_ocr_needs(const char *languages, gp_id_fn need, void *context, char *err, int err_size);

/* 32 bits per pixel, each a native-endian 0xAARRGGBB (QImage::Format_RGB32
 * or Format_ARGB32). `scale` is the device pixel ratio of the capture (2 for
 * a 200% display): image pixels per logical pixel. */
typedef struct gp_image {
    const unsigned char *pixels;
    int width;
    int height;
    int stride; /* bytes per row */
    double scale;
} gp_image;

#define GP_BLOCK_START 1 /* a line that starts a block (paragraph) */

/* A recognized line or segment, its box in image pixels. */
typedef void (*gp_region_fn)(void *context, const char *text, int x, int y, int width, int height, int flags);

typedef struct gp_ocr gp_ocr;

/* `plugin_dir` is the plugin's folder, `models_dir` the folder of the model
 * plugins; `options` the engine's settings (see Settings; may be empty). */
GP_EXPORT gp_ocr *gp_ocr_open(const char *plugin_dir, const char *models_dir, const char *languages,
                              const char *options, int *code, char *err, int err_size);
GP_EXPORT int gp_ocr_recognize(gp_ocr *ocr, const gp_image *image, gp_region_fn region, void *context, char *err,
                               int err_size);
GP_EXPORT void gp_ocr_close(gp_ocr *ocr);

/* --- Translation (GP_TRANSLATE) ------------------------------------------- */

typedef struct gp_translation {
    const char *const *texts; /* the paragraphs */
    int count;
    const char *target;       /* the language to translate into: "zh-Hans", "zh-Hant", "en", "ja", "ko", ... */
    const char *target_name;  /* its name in itself: "简体中文" */
    const char *model;        /* a model id of the plugin, or empty: the plugin chooses */
    const char *prompt;       /* instructions, for models that take them; empty: the plugin's own */
} gp_translation;

/* Calls `need` with each model `translation` takes. GP_ERROR_UNSUPPORTED
 * when none can translate it. */
GP_EXPORT int gp_translate_needs(const gp_translation *translation, gp_id_fn need, void *context, char *err,
                                 int err_size);

typedef struct gp_translator gp_translator;

/* `options`: the engine's settings (see Settings; may be empty). */
GP_EXPORT gp_translator *gp_translator_open(const char *plugin_dir, const char *models_dir, const char *options,
                                            int *code, char *err, int err_size);
/* Calls `result` once for each text, with its translation. A translator
 * keeps what it loaded for the next call. */
GP_EXPORT int gp_translate(gp_translator *translator, const gp_translation *translation, gp_text_fn result,
                           void *context, char *err, int err_size);
GP_EXPORT void gp_translator_close(gp_translator *translator);

#ifdef __cplusplus
}
#endif

#endif
