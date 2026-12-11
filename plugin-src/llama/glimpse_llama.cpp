// glimpse-llama: chat with a GGUF language model through llama.cpp, as a
// Glimpse engine plugin (plugin-api/glimpse_plugin.h).
//
// llama.cpp (the official prebuilt Vulkan build: NVIDIA, AMD and Intel GPUs
// without CUDA, and CPU backends for each instruction set) lies beside this
// library in the plugin's folder and is loaded from there at run time
// through its C API. Uses Glimpse's Qt (libraries, files).

#include "glimpse_plugin.h"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QLibrary>
#include <QMutex>
#include <QThread>

#include <ggml-backend.h>
#include <llama.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

void setError(char *err, int size, const QString &message)
{
    if (!err || size <= 0)
        return;
    const QByteArray utf8 = message.toUtf8();
    std::strncpy(err, utf8.constData(), size_t(size) - 1);
    err[size - 1] = '\0';
}

// The llama.cpp C API, resolved from the libraries of the plugin's folder.
struct Api {
    QLibrary llama;
    QLibrary ggml;
    decltype(&ggml_backend_load_all) backendLoadAll = nullptr;
    decltype(&llama_backend_init) backendInit = nullptr;
    decltype(&llama_log_set) logSet = nullptr;
    decltype(&llama_model_default_params) modelDefaultParams = nullptr;
    decltype(&llama_context_default_params) contextDefaultParams = nullptr;
    decltype(&llama_sampler_chain_default_params) chainDefaultParams = nullptr;
    decltype(&llama_model_load_from_file) modelLoad = nullptr;
    decltype(&llama_model_free) modelFree = nullptr;
    decltype(&llama_init_from_model) contextInit = nullptr;
    decltype(&llama_free) contextFree = nullptr;
    decltype(&llama_n_ctx) nCtx = nullptr;
    decltype(&llama_get_memory) getMemory = nullptr;
    decltype(&llama_memory_clear) memoryClear = nullptr;
    decltype(&llama_model_get_vocab) modelVocab = nullptr;
    decltype(&llama_model_chat_template) chatTemplate = nullptr;
    decltype(&llama_chat_apply_template) applyTemplate = nullptr;
    decltype(&llama_tokenize) tokenize = nullptr;
    decltype(&llama_token_to_piece) tokenToPiece = nullptr;
    decltype(&llama_vocab_is_eog) isEog = nullptr;
    decltype(&llama_batch_get_one) batchGetOne = nullptr;
    decltype(&llama_decode) decode = nullptr;
    decltype(&llama_sampler_chain_init) chainInit = nullptr;
    decltype(&llama_sampler_chain_add) chainAdd = nullptr;
    decltype(&llama_sampler_init_greedy) greedy = nullptr;
    decltype(&llama_sampler_sample) sample = nullptr;
    decltype(&llama_sampler_free) samplerFree = nullptr;

    bool load(const QString &dir, QString *error)
    {
        if (modelLoad)
            return true;
        // Their own libraries first, by their paths: Windows looks for a
        // library's libraries next to the executable, not next to it, and
        // takes those loaded already from memory (on Linux the soname of a
        // library loaded already serves too).
#ifdef _WIN32
        const char *const dependencies[] = {"libomp", "ggml-base"};
#else
        const char *const dependencies[] = {"libggml-base"};
#endif
        for (const char *name : dependencies) {
            QLibrary dependency(QDir(dir).filePath(QString::fromLatin1(name)));
            dependency.load(); // missing: loading llama says what is wrong
        }
#ifdef _WIN32
        ggml.setFileName(QDir(dir).filePath(QStringLiteral("ggml")));
        llama.setFileName(QDir(dir).filePath(QStringLiteral("llama")));
#else
        ggml.setFileName(QDir(dir).filePath(QStringLiteral("libggml")));
        llama.setFileName(QDir(dir).filePath(QStringLiteral("libllama")));
#endif
        if (!ggml.load() || !llama.load()) {
            *error = QStringLiteral("llama.cpp could not be loaded: %1").arg(llama.isLoaded() ? ggml.errorString() : llama.errorString());
            return false;
        }
        bool ok = true;
        const auto get = [&ok](QLibrary &lib, auto &fn, const char *name) {
            fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(lib.resolve(name));
            ok = ok && fn;
        };
        get(ggml, backendLoadAll, "ggml_backend_load_all");
        get(llama, backendInit, "llama_backend_init");
        get(llama, logSet, "llama_log_set");
        get(llama, modelDefaultParams, "llama_model_default_params");
        get(llama, contextDefaultParams, "llama_context_default_params");
        get(llama, chainDefaultParams, "llama_sampler_chain_default_params");
        get(llama, modelLoad, "llama_model_load_from_file");
        get(llama, modelFree, "llama_model_free");
        get(llama, contextInit, "llama_init_from_model");
        get(llama, contextFree, "llama_free");
        get(llama, nCtx, "llama_n_ctx");
        get(llama, getMemory, "llama_get_memory");
        get(llama, memoryClear, "llama_memory_clear");
        get(llama, modelVocab, "llama_model_get_vocab");
        get(llama, chatTemplate, "llama_model_chat_template");
        get(llama, applyTemplate, "llama_chat_apply_template");
        get(llama, tokenize, "llama_tokenize");
        get(llama, tokenToPiece, "llama_token_to_piece");
        get(llama, isEog, "llama_vocab_is_eog");
        get(llama, batchGetOne, "llama_batch_get_one");
        get(llama, decode, "llama_decode");
        get(llama, chainInit, "llama_sampler_chain_init");
        get(llama, chainAdd, "llama_sampler_chain_add");
        get(llama, greedy, "llama_sampler_init_greedy");
        get(llama, sample, "llama_sampler_sample");
        get(llama, samplerFree, "llama_sampler_free");
        if (!ok) {
            modelLoad = nullptr;
            *error = QStringLiteral("The llama.cpp libraries of this plugin are a different version than it expects.");
            return false;
        }
        // Only errors; llama.cpp is chatty on stderr otherwise.
        logSet([](ggml_log_level level, const char *text, void *) {
            if (level == GGML_LOG_LEVEL_ERROR)
                qWarning("llama.cpp: %s", text);
        }, nullptr);
        // GPU (Vulkan) and the best CPU backend, from the plugin's folder.
        using LoadFromPath = void (*)(const char *);
        if (const auto loadFromPath = reinterpret_cast<LoadFromPath>(ggml.resolve("ggml_backend_load_all_from_path")))
            loadFromPath(QFile::encodeName(dir).constData());
        else
            backendLoadAll();
        backendInit();
        return true;
    }
};

QMutex g_apiMutex;
Api g_api;

// "key=value" lines.
QHash<QString, QString> parseOptions(const char *options)
{
    QHash<QString, QString> values;
    const QStringList lines = QString::fromUtf8(options ? options : "").split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString &line : lines) {
        const qsizetype eq = line.indexOf(QLatin1Char('='));
        if (eq > 0)
            values.insert(line.left(eq).trimmed(), line.mid(eq + 1).trimmed());
    }
    return values;
}

} // namespace

struct gp_chat {
    llama_model *model = nullptr;
    llama_context *context = nullptr;
    llama_sampler *sampler = nullptr;
};

extern "C" {

GP_EXPORT void gp_get_info(gp_info *info)
{
    info->api = GP_API_VERSION;
    info->capabilities = GP_CHAT;
    info->ocr_output = GP_OCR_LINES;
    info->name = "Local translation engine (llama.cpp)";
    info->details = "llama.cpp " GLIMPSE_LLAMA_BUILD;
    info->platform = GLIMPSE_PLUGIN_PLATFORM;
    info->qt = QT_VERSION_STR;
}

GP_EXPORT void gp_chat_close(gp_chat *chat)
{
    if (!chat)
        return;
    if (chat->sampler)
        g_api.samplerFree(chat->sampler);
    if (chat->context)
        g_api.contextFree(chat->context);
    if (chat->model)
        g_api.modelFree(chat->model);
    delete chat;
}

GP_EXPORT gp_chat *gp_chat_open(const char *plugin_dir, const char *model_file, const char *options, int *code,
                                char *err, int err_size)
{
    QString error;
    {
        QMutexLocker lock(&g_apiMutex);
        if (!g_api.load(QString::fromUtf8(plugin_dir), &error)) {
            *code = GP_ERROR;
            setError(err, err_size, error);
            return nullptr;
        }
    }
    const QHash<QString, QString> values = parseOptions(options);
    const QString path = QString::fromUtf8(model_file);
    if (!QFile::exists(path)) {
        *code = GP_ERROR_MODEL;
        setError(err, err_size, QStringLiteral("The model file does not exist: %1").arg(QDir::toNativeSeparators(path)));
        return nullptr;
    }

    auto chat = std::make_unique<gp_chat>();
    llama_model_params modelParams = g_api.modelDefaultParams();
    // Everything the GPU can take, unless told otherwise.
    modelParams.n_gpu_layers = values.value(QStringLiteral("gpu_layers"), QStringLiteral("999")).toInt();
    chat->model = g_api.modelLoad(QFile::encodeName(path).constData(), modelParams);
    if (!chat->model) {
        *code = GP_ERROR_MODEL;
        setError(err, err_size, QStringLiteral("The model could not be loaded (is it a GGUF model llama.cpp supports?): %1")
                                    .arg(QDir::toNativeSeparators(path)));
        return nullptr;
    }
    llama_context_params contextParams = g_api.contextDefaultParams();
    contextParams.n_ctx = values.value(QStringLiteral("context"), QStringLiteral("4096")).toUInt();
    contextParams.n_batch = 1024;
    // On the CPU: reading the prompt uses every core; generating is memory
    // bound and does best with about one thread per physical core.
    const int cores = std::max(1, QThread::idealThreadCount());
    contextParams.n_threads = std::clamp(cores / 2, 1, 16);
    contextParams.n_threads_batch = cores;
    chat->context = g_api.contextInit(chat->model, contextParams);
    if (!chat->context) {
        gp_chat_close(chat.release());
        *code = GP_ERROR_MEMORY;
        setError(err, err_size, QStringLiteral("Not enough memory to run the model."));
        return nullptr;
    }
    // Greedy decoding: answers (translations) should be deterministic.
    chat->sampler = g_api.chainInit(g_api.chainDefaultParams());
    g_api.chainAdd(chat->sampler, g_api.greedy());
    *code = GP_OK;
    return chat.release();
}

GP_EXPORT int gp_chat_complete(gp_chat *chat, const gp_message *messages, int count, const char *reply_prefix,
                               int max_tokens, gp_text_fn reply, void *context, char *err, int err_size)
{
    // The conversation in the form the model was trained on.
    std::vector<llama_chat_message> chatMessages;
    size_t length = 0;
    for (int i = 0; i < count; ++i) {
        chatMessages.push_back({messages[i].role, messages[i].content});
        length += std::strlen(messages[i].content);
    }
    const char *tmpl = g_api.chatTemplate(chat->model, nullptr);
    std::string prompt(length * 2 + 1024, '\0');
    int32_t n = g_api.applyTemplate(tmpl, chatMessages.data(), chatMessages.size(), true, prompt.data(),
                                    int32_t(prompt.size()));
    if (n > int32_t(prompt.size())) {
        prompt.resize(size_t(n));
        n = g_api.applyTemplate(tmpl, chatMessages.data(), chatMessages.size(), true, prompt.data(),
                                int32_t(prompt.size()));
    }
    if (n > 0) {
        prompt.resize(size_t(n));
    } else {
        // A template llama.cpp does not know: ChatML, which most models accept.
        prompt.clear();
        for (int i = 0; i < count; ++i)
            prompt += std::string("<|im_start|>") + messages[i].role + "\n" + messages[i].content + "<|im_end|>\n";
        prompt += "<|im_start|>assistant\n";
    }
    if (reply_prefix)
        prompt += reply_prefix;

    const llama_vocab *vocab = g_api.modelVocab(chat->model);
    std::vector<llama_token> tokens(prompt.size() + 16);
    int32_t tokenCount = g_api.tokenize(vocab, prompt.data(), int32_t(prompt.size()), tokens.data(),
                                        int32_t(tokens.size()), true, true);
    if (tokenCount < 0) {
        tokens.resize(size_t(-tokenCount));
        tokenCount = g_api.tokenize(vocab, prompt.data(), int32_t(prompt.size()), tokens.data(),
                                    int32_t(tokens.size()), true, true);
    }
    const int32_t contextSize = int32_t(g_api.nCtx(chat->context));
    if (tokenCount <= 0 || tokenCount > contextSize - 256) {
        setError(err, err_size, QStringLiteral("The text is too long for the model."));
        return GP_ERROR_TOO_LONG;
    }
    tokens.resize(size_t(tokenCount));

    g_api.memoryClear(g_api.getMemory(chat->context), true);
    for (int32_t i = 0; i < tokenCount; i += 1024) {
        const int32_t chunk = std::min<int32_t>(1024, tokenCount - i);
        if (g_api.decode(chat->context, g_api.batchGetOne(tokens.data() + i, chunk)) != 0) {
            setError(err, err_size, QStringLiteral("The model failed to read the text."));
            return GP_ERROR;
        }
    }

    std::string output;
    const int32_t limit = std::min(contextSize - tokenCount - 8, max_tokens > 0 ? max_tokens : 2048);
    for (int32_t i = 0; i < limit; ++i) {
        llama_token token = g_api.sample(chat->sampler, chat->context, -1);
        if (g_api.isEog(vocab, token))
            break;
        char piece[256];
        // Special tokens rendered too, so that a thinking block arrives whole
        // (Qwen3's </think> is one) and can be told from the answer.
        const int32_t pieceLength = g_api.tokenToPiece(vocab, token, piece, sizeof(piece), 0, true);
        if (pieceLength > 0)
            output.append(piece, size_t(pieceLength));
        if (g_api.decode(chat->context, g_api.batchGetOne(&token, 1)) != 0)
            break;
    }
    reply(context, 0, output.c_str());
    return GP_OK;
}

} // extern "C"
