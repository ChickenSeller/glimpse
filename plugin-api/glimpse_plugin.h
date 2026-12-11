/* glimpse_plugin.h: the interface of Glimpse's engine plugins, version 2.
 *
 * An engine plugin is a folder (plugins/<id>/) with a plugin.json and a
 * shared library, its entry, that exports the functions below with C
 * linkage; whatever else the engine needs (ONNX Runtime, llama.cpp...) lies
 * beside it in the same folder. Glimpse loads the entry with the folder's
 * path, checks gp_get_info(), and calls the functions of the capabilities
 * the plugin has: text recognition (GP_OCR), translation by models of
 * language pairs (GP_TRANSLATE), or chat with a language model (GP_CHAT).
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
 * its capabilities; its name; the system and the Qt it was built for.
 *
 * Libraries. A plugin may use the libraries Glimpse itself is built with and
 * ships: Qt 6 (Core and Gui) and the C and C++ runtime of its compiler
 * (MinGW on Windows, GCC on Linux). They are loaded already when the plugin
 * is, and the plugin's references to them resolve to those copies: the
 * plugin brings none of them. gp_info.qt is the Qt version it was built with
 * (empty when it uses no Qt); a Glimpse with an older Qt does not use it. A
 * plugin using Qt must be built with Glimpse's compiler, and must not create
 * a QCoreApplication. Anything else it needs it brings in its
 * folder: on Linux, its libraries find each other through RUNPATH $ORIGIN;
 * on Windows Glimpse loads the entry from the folder, and an entry that
 * loads further libraries of its folder does so by their full paths.
 *
 * Calls. Functions returning int return GP_OK or an error code; on error, a
 * UTF-8 message (English) is written into err (err_size bytes with the final
 * NUL). Functions returning a handle return NULL on error and set *code. A
 * handle is used by one thread at a time; strings passed to callbacks are
 * valid during the call only. Paths and texts are UTF-8. */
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
#define GP_OCR 1
#define GP_TRANSLATE 2
#define GP_CHAT 4

/* What text recognition gives (gp_info.ocr_output). */
#define GP_OCR_LINES 0    /* text lines in reading order, a block start flagged */
#define GP_OCR_SEGMENTS 1 /* pieces in any order, which Glimpse orders and joins into lines */

/* Results. */
#define GP_OK 0
#define GP_ERROR 1          /* see the message */
#define GP_ERROR_MEMORY 2   /* not enough memory */
#define GP_ERROR_MODEL 3    /* a model is missing, damaged or not supported */
#define GP_ERROR_TOO_LONG 4 /* an input is too long for the model */

/* What the plugin is. The strings are the plugin's own, valid while it is
 * loaded. */
typedef struct gp_info {
    int api;              /* GP_API_VERSION */
    int capabilities;     /* GP_OCR | GP_TRANSLATE | GP_CHAT */
    int ocr_output;       /* GP_OCR_LINES or GP_OCR_SEGMENTS */
    const char *name;     /* "PaddleOCR engine", shown in Glimpse */
    const char *details;  /* what runs it, e.g. "ONNX Runtime 1.23.2"; may be empty */
    const char *platform; /* the system it was built for: "windows-x64", "linux-x64" */
    const char *qt;       /* the Qt version it was built with, "6.12.0"; empty: no Qt */
} gp_info;

GP_EXPORT void gp_get_info(gp_info *info);

/* Called with each text: its index among the inputs, and the result. */
typedef void (*gp_text_fn)(void *context, int index, const char *text);

/* --- Text recognition (GP_OCR) --------------------------------------------- */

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

/* `plugin_dir` is the plugin's folder; `model_dirs` the folders of the model
 * plugins to use (each language's, or the one model's); `options` lines of
 * key=value (may be empty). */
GP_EXPORT gp_ocr *gp_ocr_open(const char *plugin_dir, const char *const *model_dirs, int model_count,
                              const char *options, int *code, char *err, int err_size);
GP_EXPORT int gp_ocr_recognize(gp_ocr *ocr, const gp_image *image, gp_region_fn region, void *context, char *err,
                               int err_size);
GP_EXPORT void gp_ocr_close(gp_ocr *ocr);

/* --- Translation by language-pair models (GP_TRANSLATE) ------------------- */

typedef struct gp_translator gp_translator;

/* `model_dirs`: the folders of the models to apply, in order (two for a
 * pivot through a middle language). */
GP_EXPORT gp_translator *gp_translator_open(const char *plugin_dir, const char *const *model_dirs, int model_count,
                                            const char *options, int *code, char *err, int err_size);
/* Calls `result` once for each of the `count` texts. */
GP_EXPORT int gp_translate(gp_translator *translator, const char *const *texts, int count, gp_text_fn result,
                           void *context, char *err, int err_size);
GP_EXPORT void gp_translator_close(gp_translator *translator);

/* --- Chat with a language model (GP_CHAT) --------------------------------- */

typedef struct gp_message {
    const char *role; /* "system", "user", "assistant" */
    const char *content;
} gp_message;

typedef struct gp_chat gp_chat;

/* `model_file`: the model (a GGUF file for llama.cpp). `options`: lines of
 * key=value, e.g. "gpu_layers=999\ncontext=4096". */
GP_EXPORT gp_chat *gp_chat_open(const char *plugin_dir, const char *model_file, const char *options, int *code,
                                char *err, int err_size);
/* Answers the conversation `messages`, formatted with the model's chat
 * template; `reply_prefix` (may be empty) is put after it, as the start of
 * the reply the model goes on from. Calls `reply` once, with index 0. */
GP_EXPORT int gp_chat_complete(gp_chat *chat, const gp_message *messages, int count, const char *reply_prefix,
                               int max_tokens, gp_text_fn reply, void *context, char *err, int err_size);
GP_EXPORT void gp_chat_close(gp_chat *chat);

#ifdef __cplusplus
}
#endif

#endif
