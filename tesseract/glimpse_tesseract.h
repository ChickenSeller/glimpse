/* glimpse-tesseract: a plain C interface to Tesseract, in a library of its
 * own so that the engine can be a plugin: Glimpse loads it at run time from
 * the ocr-tesseract plugin (or, in Linux packages, from beside itself).
 *
 * One engine must be used by one thread at a time. */
#ifndef GLIMPSE_TESSERACT_H
#define GLIMPSE_TESSERACT_H

#ifdef _WIN32
#  ifdef GLIMPSE_TESSERACT_BUILD
#    define GT_API __declspec(dllexport)
#  else
#    define GT_API __declspec(dllimport)
#  endif
#else
#  define GT_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* The interface version; Glimpse loads only the one it expects (see
 * Plugins::engineApi()). */
#define GT_API_VERSION 1
GT_API int gt_api_version(void);

typedef struct gt_engine gt_engine;

/* Starts Tesseract (LSTM) with the trained data <datapath><language>.traineddata
 * of each language in `languages` ("a+b"). Returns NULL with a message in
 * err on failure. */
GT_API gt_engine *gt_create(const char *datapath, const char *languages, char *err, int err_size);
GT_API void gt_free(gt_engine *engine);

/* Called for each text line found, in reading order: its UTF-8 text, its box
 * in image pixels, and whether it starts a new block. */
typedef void (*gt_line_callback)(void *context, const char *text, int left, int top, int right, int bottom,
                                 int block_start);

/* Recognizes an 8-bit grayscale image. Returns 0 on success. */
GT_API int gt_recognize(gt_engine *engine, const unsigned char *pixels, int width, int height, int bytes_per_line,
                        int dpi, gt_line_callback callback, void *context);

#ifdef __cplusplus
}
#endif

#endif
