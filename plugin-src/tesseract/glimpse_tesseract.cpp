// glimpse-tesseract: Tesseract 5 (LSTM) as a Glimpse engine plugin
// (plugin-api/glimpse_plugin.h), with the "fast" trained models of
// tessdata_fast. Each language is a model plugin of its own,
// ocr-tesseract-<traineddata>, a folder with <traineddata>.traineddata.
// Uses Glimpse's Qt (images, and Qt Widgets for its settings: a widget of
// its own, see gp_settings_widget()).

#include "glimpse_plugin.h"
#include "glimpse_plugin_settings.h"
#include "glimpse_plugin_text.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFormLayout>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QStringList>

#include <tesseract/baseapi.h>
#include <tesseract/resultiterator.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

// tessdata_fast's release.
const char kModelVersion[] = "4.1.0";

// Pixels of blank margin around the image; Tesseract misses text touching the edge.
constexpr int kBorder = 12;

const gp::Text kTexts[] = {
    {"Classic open-source engine. Downloads 2-4 MB per selected language on first use.",
     "经典的开源引擎。首次使用时，每种所选语言需下载 2-4 MB。",
     "定番のオープンソースエンジンです。初回使用時に、選択した言語ごとに 2～4 MB をダウンロードします。"},
    {"Tesseract language: %1", "Tesseract 语言：%1", "Tesseract 言語：%1"},
    {"Tesseract could not load its language data (%1).", "Tesseract 无法加载语言数据（%1）。",
     "Tesseract が言語データ（%1）を読み込めませんでした。"},
    {"Tesseract failed to recognize the image.", "Tesseract 识别图像失败。", "Tesseract は画像を認識できませんでした。"},
    {"How Tesseract finds the text in the image. Automatic suits most screenshots; the others help when it "
     "misses or mixes up text.",
     "Tesseract 如何在图像中寻找文字。大多数截图用「自动」即可；文字漏识或顺序错乱时可以试试其他选项。",
     "Tesseract が画像の中で文字を探す方法です。ほとんどのスクリーンショットは「自動」で十分です。文字の取りこぼしや順序の乱れがあるときはほかの方法を試してください。"},
    {"Page layout:", "页面布局：", "ページ レイアウト："},
    {"Automatic", "自动", "自動"},
    {"One column of text", "单栏文字", "1 段組みの文字"},
    {"One block of text", "一整块文字", "1 つのまとまった文字"},
    {"Scattered text (finds the most, in no order)", "零散文字（尽量多找，不分顺序）", "散在する文字（できるだけ多く、順不同）"},
    {"Keep the spaces between words (tables, code)", "保留单词之间的空格（表格、代码）", "単語間のスペースを保持する（表、コード）"},
    {nullptr, nullptr, nullptr},
};

// The page layouts offered (Tesseract's page segmentation modes).
struct Layout {
    const char *value;
    const char *text;
    tesseract::PageSegMode mode;
};
const Layout kLayouts[] = {
    {"auto", "Automatic", tesseract::PSM_AUTO},
    {"column", "One column of text", tesseract::PSM_SINGLE_COLUMN},
    {"block", "One block of text", tesseract::PSM_SINGLE_BLOCK},
    {"sparse", "Scattered text (finds the most, in no order)", tesseract::PSM_SPARSE_TEXT},
};

// Glimpse's language codes, Tesseract's names for them, and their own names.
struct Language {
    const char *code;
    const char *traineddata;
    const char *name;
};
const Language kLanguages[] = {
    {"zh_CN", "chi_sim", "简体中文"}, {"zh_TW", "chi_tra", "繁體中文"}, {"en", "eng", "English"},
    {"ja", "jpn", "日本語"},           {"fr", "fra", "Français"},
};

std::string modelId(const Language &l)
{
    return std::string("ocr-tesseract-") + l.traineddata;
}

// The languages of "zh_CN,en" Tesseract has; English when none.
std::vector<const Language *> languagesOf(const char *codes)
{
    std::vector<const Language *> found;
    const QStringList list = QString::fromUtf8(codes ? codes : "").split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (const QString &code : list) {
        for (const Language &l : kLanguages) {
            if (code.trimmed() == QLatin1String(l.code))
                found.push_back(&l);
        }
    }
    if (found.empty())
        found.push_back(&kLanguages[2]);
    return found;
}

void setError(char *err, int size, const QString &message)
{
    if (!err || size <= 0)
        return;
    const QByteArray utf8 = message.toUtf8();
    std::strncpy(err, utf8.constData(), size_t(size) - 1);
    err[size - 1] = '\0';
}

// Screen text is small and often light-on-dark. Tesseract does best on dark
// text on a light background at roughly 2x typical screen size.
QImage prepare(const QImage &source, int scale)
{
    QImage gray = source.convertToFormat(QImage::Format_Grayscale8);

    qint64 sum = 0;
    for (int y = 0; y < gray.height(); ++y) {
        const uchar *row = gray.constScanLine(y);
        for (int x = 0; x < gray.width(); ++x)
            sum += row[x];
    }
    if (gray.width() * gray.height() > 0 && sum / (qint64(gray.width()) * gray.height()) < 128)
        gray.invertPixels();

    if (scale > 1)
        gray = gray.scaled(gray.size() * scale, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);

    QImage padded(gray.width() + 2 * kBorder, gray.height() + 2 * kBorder, QImage::Format_Grayscale8);
    padded.fill(255);
    QPainter(&padded).drawImage(kBorder, kBorder, gray);
    return padded;
}

} // namespace

struct gp_ocr {
    tesseract::TessBaseAPI api;
};

extern "C" {

GP_EXPORT void gp_get_info(gp_info *info)
{
    info->api = GP_API_VERSION;
    info->capabilities = GP_OCR;
    info->ocr_output = GP_OCR_LINES;
    info->name = "Tesseract";
    info->description = gp::tr(kTexts, "Classic open-source engine. Downloads 2-4 MB per selected language on first use.");
    info->details = "Tesseract " GLIMPSE_TESSERACT_VERSION ", tessdata_fast 4.1.0";
    info->platform = GLIMPSE_PLUGIN_PLATFORM;
    info->qt = QT_VERSION_STR;
}

GP_EXPORT void gp_set_language(const char *language)
{
    gp::setLanguage(language);
}

GP_EXPORT void gp_list_models(gp_model_fn model, void *context)
{
    for (const Language &l : kLanguages) {
        const std::string id = modelId(l);
        const std::string file = std::string(l.traineddata) + ".traineddata";
        const std::string url = "https://raw.githubusercontent.com/tesseract-ocr/tessdata_fast/main/" + file;
        const std::string name = gp::arg(gp::tr(kTexts, "Tesseract language: %1"), l.name);
        const gp_model_file files[] = {{file.c_str(), url.c_str(), "", -1}};
        const gp_model m{id.c_str(), kModelVersion, name.c_str(), "", 0, files, 1};
        model(context, &m);
    }
}

GP_EXPORT int gp_ocr_needs(const char *languages, gp_id_fn need, void *context, char *, int)
{
    for (const Language *l : languagesOf(languages))
        need(context, modelId(*l).c_str());
    return GP_OK;
}

GP_EXPORT gp_ocr *gp_ocr_open(const char *, const char *models_dir, const char *languages, const char *options,
                              int *code, char *err, int err_size)
{
    // Tesseract reads <data path><language>.traineddata for each language of
    // "a+b": with the models' folder as the data path, each language is named
    // through its own folder, "ocr-tesseract-chi_sim/chi_sim".
    QStringList names;
    for (const Language *l : languagesOf(languages))
        names << QString::fromStdString(modelId(*l)) + QLatin1Char('/') + QString::fromLatin1(l->traineddata);

    auto ocr = std::make_unique<gp_ocr>();
    const QByteArray path = QDir::toNativeSeparators(QString::fromUtf8(models_dir) + QLatin1Char('/')).toLocal8Bit();
    const QByteArray language = names.join(QLatin1Char('+')).toLocal8Bit();
    if (ocr->api.Init(path.constData(), language.constData(), tesseract::OEM_LSTM_ONLY) != 0) {
        *code = GP_ERROR_MODEL;
        setError(err, err_size,
                 QString::fromUtf8(gp::tr(kTexts, "Tesseract could not load its language data (%1)."))
                     .arg(QString::fromLocal8Bit(language)));
        return nullptr;
    }
    // The settings (gp_settings_widget()).
    const gp::Settings settings = gp::Settings::parse(options);
    tesseract::PageSegMode mode = tesseract::PSM_AUTO;
    for (const Layout &layout : kLayouts) {
        if (settings.text("layout") == layout.value)
            mode = layout.mode;
    }
    ocr->api.SetPageSegMode(mode);
    if (settings.check("keep_spaces", false))
        ocr->api.SetVariable("preserve_interword_spaces", "1");
    *code = GP_OK;
    return ocr.release();
}

GP_EXPORT int gp_ocr_recognize(gp_ocr *ocr, const gp_image *image, gp_region_fn region, void *context, char *err,
                               int err_size)
{
    const QImage source(image->pixels, image->width, image->height, image->stride, QImage::Format_RGB32);
    // HiDPI captures already have enough pixels per glyph.
    const int scale = image->scale >= 1.75 ? 1 : 2;
    const QImage input = prepare(source, scale);

    ocr->api.SetImage(input.constBits(), input.width(), input.height(), 1, int(input.bytesPerLine()));
    ocr->api.SetSourceResolution(int(96 * image->scale * scale));
    if (ocr->api.Recognize(nullptr) != 0) {
        setError(err, err_size, QString::fromUtf8(gp::tr(kTexts, "Tesseract failed to recognize the image.")));
        return GP_ERROR;
    }
    std::unique_ptr<tesseract::ResultIterator> it(ocr->api.GetIterator());
    if (!it)
        return GP_OK;
    const auto level = tesseract::RIL_TEXTLINE;
    do {
        const std::unique_ptr<char[]> text(it->GetUTF8Text(level));
        if (!text)
            continue;
        int left = 0, top = 0, right = 0, bottom = 0;
        it->BoundingBox(level, &left, &top, &right, &bottom);
        // Back to the image's pixels: without the margin, at its scale.
        const QRect box(QPoint((left - kBorder) / scale, (top - kBorder) / scale),
                        QPoint((right - kBorder) / scale, (bottom - kBorder) / scale));
        region(context, text.get(), box.x(), box.y(), box.width(), box.height(),
               it->IsAtBeginningOf(tesseract::RIL_BLOCK) ? GP_BLOCK_START : 0);
    } while (it->Next(level));
    return GP_OK;
}

// The settings window's content, a widget of the plugin's own (it might as
// well be described as a form: see gp_settings_form() in the llama plugin).
GP_EXPORT void *gp_settings_widget(void *parent, const char *values)
{
    const gp::Settings settings = gp::Settings::parse(values);
    auto *widget = new QWidget(static_cast<QWidget *>(parent));
    auto *form = new QFormLayout(widget);
    form->setContentsMargins(0, 0, 0, 0);
    auto *layout = new QComboBox(widget);
    layout->setObjectName(QStringLiteral("layout"));
    for (const Layout &l : kLayouts)
        layout->addItem(QString::fromUtf8(gp::tr(kTexts, l.text)), QString::fromLatin1(l.value));
    layout->setCurrentIndex(std::max(0, layout->findData(QString::fromStdString(settings.text("layout", "auto")))));
    form->addRow(QString::fromUtf8(gp::tr(kTexts, "Page layout:")), layout);
    auto *note = new QLabel(QString::fromUtf8(gp::tr(kTexts, "How Tesseract finds the text in the image. Automatic suits "
                                                             "most screenshots; the others help when it misses or "
                                                             "mixes up text.")),
                            widget);
    note->setWordWrap(true);
    note->setEnabled(false);
    form->addRow(QString(), note);
    auto *spaces = new QCheckBox(QString::fromUtf8(gp::tr(kTexts, "Keep the spaces between words (tables, code)")), widget);
    spaces->setObjectName(QStringLiteral("keep_spaces"));
    spaces->setChecked(settings.check("keep_spaces", false));
    form->addRow(spaces);
    widget->setMinimumWidth(420);
    return widget;
}

GP_EXPORT void gp_settings_values(void *widget, gp_string_fn values, void *context)
{
    const auto *content = static_cast<QWidget *>(widget);
    gp::Settings settings;
    if (const auto *layout = content->findChild<QComboBox *>(QStringLiteral("layout")))
        settings.set("layout", layout->currentData().toString().toStdString());
    if (const auto *spaces = content->findChild<QCheckBox *>(QStringLiteral("keep_spaces")))
        settings.set("keep_spaces", spaces->isChecked());
    values(context, settings.format().c_str());
}

GP_EXPORT void gp_ocr_close(gp_ocr *ocr)
{
    if (ocr) {
        ocr->api.End();
        delete ocr;
    }
}

} // extern "C"
