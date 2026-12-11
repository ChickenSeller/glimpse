#include "FirefoxTranslation.h"

#include "PluginTranslator.h"

namespace {

const QString kEngine = QStringLiteral("translate-firefox");

PluginTranslator::Request request(const QStringList &texts, const QString &target)
{
    return PluginTranslator::Request{texts, target, QString(), QString(), QString()};
}

} // namespace

namespace FirefoxTranslation {

QString engineId()
{
    return kEngine;
}

QString unavailableReason()
{
    return PluginTranslator::unavailableReason(kEngine);
}

QList<ModelFile> missingModels(const QStringList &texts, const QString &target, QString *unsupported)
{
    return PluginTranslator::missingModels(kEngine, request(texts, target), unsupported);
}

QStringList translate(const QStringList &texts, const QString &target, QString *error)
{
    return PluginTranslator::translate(kEngine, request(texts, target), error);
}

void release()
{
    PluginTranslator::release(kEngine);
}

} // namespace FirefoxTranslation
