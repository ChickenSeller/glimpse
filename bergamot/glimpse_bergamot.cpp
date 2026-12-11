// glimpse-bergamot: Mozilla's Bergamot translation engine (Firefox's offline
// translations) as a Glimpse engine plugin (plugin-api/glimpse_plugin.h).
//
// The engine is C++ and builds with MSVC on Windows, while Glimpse uses
// MinGW: this library uses no Qt, only the plain C interface. Each model
// plugin is a translation direction's folder, with Firefox's files:
// model.<pair>.intgemm.alphas.bin, a vocabulary (vocab.<pair>.spm, or
// srcvocab and trgvocab) and a shortlist (lex.*.s2t.bin).

#include "glimpse_plugin.h"

#include "translator/parser.h"
#include "translator/response_options.h"
#include "translator/service.h"
#include "translator/translation_model.h"

#include <cstring>
#include <exception>
#include <filesystem>
#include <map>
#include <mutex>
#include <stdexcept>
#include <memory>
#include <string>
#include <vector>

namespace mb = marian::bergamot;
namespace fs = std::filesystem;

namespace {

void setError(char *err, int size, const std::string &message)
{
    if (!err || size <= 0)
        return;
    std::strncpy(err, message.c_str(), size_t(size) - 1);
    err[size - 1] = '\0';
}

// One service for the process; it batches and runs on the calling thread.
mb::BlockingService &service()
{
    static mb::BlockingService instance{mb::BlockingService::Config{}};
    return instance;
}

// YAML strings need quoting for Windows paths.
std::string yamlString(const std::string &path)
{
    std::string out = "\"";
    for (char c : path) {
        if (c == '"' || c == '\\')
            out += '\\';
        out += c;
    }
    return out + "\"";
}

std::string utf8(const fs::path &path)
{
    const auto text = path.u8string();
    return std::string(text.begin(), text.end());
}

// The file in `dir` whose name starts with `prefix` and ends with `suffix`.
std::string find(const fs::path &dir, const std::string &prefix, const std::string &suffix)
{
    std::error_code ec;
    for (const auto &entry : fs::directory_iterator(dir, ec)) {
        const std::string name = utf8(entry.path().filename());
        if (name.size() >= prefix.size() + suffix.size() && name.compare(0, prefix.size(), prefix) == 0
            && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0)
            return utf8(entry.path());
    }
    return {};
}

// Loads one direction from its folder, or takes the one loaded already (a
// direction serves alone and in pivots).
std::shared_ptr<mb::TranslationModel> loadModel(const char *folder)
{
    static std::mutex mutex;
    static std::map<std::string, std::weak_ptr<mb::TranslationModel>> loaded;
    std::lock_guard<std::mutex> lock(mutex);
    if (auto translation = loaded[folder].lock())
        return translation;

    const fs::path dir = fs::u8path(folder);
    const std::string model = find(dir, "model.", ".intgemm.alphas.bin");
    std::string srcVocab = find(dir, "srcvocab.", ".spm");
    std::string trgVocab = find(dir, "trgvocab.", ".spm");
    if (srcVocab.empty())
        srcVocab = trgVocab = find(dir, "vocab.", ".spm");
    const std::string lex = find(dir, "lex.", ".s2t.bin");
    if (model.empty() || srcVocab.empty() || trgVocab.empty())
        throw std::runtime_error("not a Firefox translation model: " + std::string(folder));

    // The settings Firefox's translation worker uses.
    std::string config = "models:\n  - " + yamlString(model) + "\nvocabs:\n  - " + yamlString(srcVocab) + "\n  - "
                         + yamlString(trgVocab) + "\n";
    if (!lex.empty())
        config += "shortlist:\n  - " + yamlString(lex) + "\n  - false\n";
    config += "beam-size: 1\n"
              "normalize: 1.0\n"
              "word-penalty: 0\n"
              "max-length-break: 128\n"
              "mini-batch-words: 1024\n"
              "workspace: 128\n"
              "max-length-factor: 2.0\n"
              "skip-cost: true\n"
              "cpu-threads: 0\n"
              "quiet: true\n"
              "quiet-translation: true\n"
              "gemm-precision: int8shiftAlphaAll\n"
              "alignment: soft\n";
    auto options = mb::parseOptionsFromString(config, /*validate=*/false);
    auto translation = std::make_shared<mb::TranslationModel>(options);
    loaded[folder] = translation;
    return translation;
}

} // namespace

struct gp_translator {
    std::vector<std::shared_ptr<mb::TranslationModel>> models;
};

extern "C" {

GP_EXPORT void gp_get_info(gp_info *info)
{
    info->api = GP_API_VERSION;
    info->capabilities = GP_TRANSLATE;
    info->ocr_output = GP_OCR_LINES;
    info->name = "Firefox translation engine";
    info->details = "Bergamot (mozilla/translations " GLIMPSE_BERGAMOT_COMMIT ")";
    info->platform = GLIMPSE_PLUGIN_PLATFORM;
    info->qt = "";
}

GP_EXPORT gp_translator *gp_translator_open(const char *, const char *const *model_dirs, int model_count, const char *,
                                            int *code, char *err, int err_size)
{
    if (model_count < 1 || model_count > 2) {
        *code = GP_ERROR_MODEL;
        setError(err, err_size, "one or two models (a pivot) are needed");
        return nullptr;
    }
    try {
        auto translator = std::make_unique<gp_translator>();
        for (int i = 0; i < model_count; ++i)
            translator->models.push_back(loadModel(model_dirs[i]));
        *code = GP_OK;
        return translator.release();
    } catch (const std::exception &e) {
        setError(err, err_size, e.what());
    } catch (...) {
        setError(err, err_size, "unknown error while loading the model");
    }
    *code = GP_ERROR_MODEL;
    return nullptr;
}

GP_EXPORT int gp_translate(gp_translator *translator, const char *const *texts, int count, gp_text_fn result,
                           void *context, char *err, int err_size)
{
    try {
        std::vector<std::string> sources;
        sources.reserve(size_t(count));
        for (int i = 0; i < count; ++i)
            sources.emplace_back(texts[i] ? texts[i] : "");
        const std::vector<mb::ResponseOptions> options(static_cast<size_t>(count));
        std::vector<mb::Response> responses =
            translator->models.size() == 2
                ? service().pivotMultiple(translator->models[0], translator->models[1], std::move(sources), options)
                : service().translateMultiple(translator->models[0], std::move(sources), options);
        for (int i = 0; i < count; ++i)
            result(context, i, responses[size_t(i)].target.text.c_str());
        return GP_OK;
    } catch (const std::exception &e) {
        setError(err, err_size, e.what());
    } catch (...) {
        setError(err, err_size, "unknown error while translating");
    }
    return GP_ERROR;
}

GP_EXPORT void gp_translator_close(gp_translator *translator)
{
    delete translator;
}

} // extern "C"
