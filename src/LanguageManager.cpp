#include "LanguageManager.h"

#include <QCoreApplication>
#include <QLibraryInfo>
#include <QLocale>
#include <QQmlContext>
#include <QQmlEngine>
#include <QTranslator>

#include <utility>

namespace {

const auto systemLanguage = QStringLiteral("system");
const auto english = QStringLiteral("en");
const auto languageKey = QStringLiteral("ui/language");
const QStringList supportedLanguages = {
  systemLanguage, english, QStringLiteral("zh_CN"), QStringLiteral("zh_TW"),
  QStringLiteral("ja"), QStringLiteral("ko")
};

std::unique_ptr<QTranslator> loadTranslator(const QString &name, const QString &directory)
{
  auto translator = std::make_unique<QTranslator>();
  if (translator->load(name, directory)) {
    return translator;
  }
  return nullptr;
}

} // namespace

LanguageManager::LanguageManager(QObject *parent)
  : QObject(parent)
{
  const QString saved = settings_.value(languageKey, systemLanguage).toString();
  language_ = supportedLanguages.contains(saved) ? saved : systemLanguage;
  updateTranslation();
}

LanguageManager::~LanguageManager()
{
  removeTranslators();
}

void LanguageManager::setLanguage(const QString &language)
{
  if (!supportedLanguages.contains(language)) {
    return;
  }
  if (language_ == language) {
    return;
  }

  language_ = language;
  settings_.setValue(languageKey, language_);
  updateTranslation();
  emit languageChanged();
}

void LanguageManager::exposeTo(QQmlEngine &engine)
{
  engine_ = &engine;
  engine.rootContext()->setContextProperty(QStringLiteral("languageManager"), this);
}

QString LanguageManager::matchSystemLanguages(const QStringList &languages)
{
  for (QString candidate : languages) {
    candidate = candidate.toLower().section(u'@', 0, 0).section(u'.', 0, 0);
    const auto subtags = candidate.replace(u'_', u'-').split(u'-', Qt::SkipEmptyParts);
    const auto primary = subtags.value(0);
    if (primary == english || primary == QStringLiteral("ja") || primary == QStringLiteral("ko")) {
      return primary;
    }
    if (primary == QStringLiteral("zh") || primary == QStringLiteral("yue")) {
      if (subtags.contains(QStringLiteral("hans"))) {
        return QStringLiteral("zh_CN");
      }
      if (subtags.contains(QStringLiteral("hant")) || subtags.contains(QStringLiteral("hk"))
        || subtags.contains(QStringLiteral("tw")) || subtags.contains(QStringLiteral("mo"))
        || primary == QStringLiteral("yue")) {
        return QStringLiteral("zh_TW");
      }
      return QStringLiteral("zh_CN");
    }
  }
  return english;
}

void LanguageManager::updateTranslation()
{
  QString effective = language_ == systemLanguage
    ? matchSystemLanguages(QLocale::system().uiLanguages()) : language_;
  if (effective == effectiveLanguage_) {
    return;
  }

  const auto builtInDirectory = QStringLiteral(":/i18n");
  auto application = loadTranslator(QStringLiteral("velune_") + effective, builtInDirectory);
  if (!application && effective != english) {
    effective = english;
    application = loadTranslator(QStringLiteral("velune_en"), builtInDirectory);
  }
  if (!application) {
    qWarning("Unable to load Velune's English translation catalog.");
  }

  removeTranslators();
  effectiveLanguage_ = effective;
  applicationTranslator_ = std::move(application);
  const auto qtDirectory = QLibraryInfo::path(QLibraryInfo::TranslationsPath);
  qtBaseTranslator_ = loadTranslator(QStringLiteral("qtbase_") + effective, qtDirectory);
  qtDeclarativeTranslator_ = loadTranslator(QStringLiteral("qtdeclarative_") + effective, qtDirectory);
  for (auto *translator : {qtBaseTranslator_.get(), qtDeclarativeTranslator_.get(), applicationTranslator_.get()}) {
    if (translator) {
      QCoreApplication::installTranslator(translator);
    }
  }
  if (engine_) {
    engine_->retranslate();
  }
  emit effectiveLanguageChanged();
}

void LanguageManager::removeTranslators()
{
  for (auto *translator : {applicationTranslator_.get(), qtDeclarativeTranslator_.get(), qtBaseTranslator_.get()}) {
    if (translator) {
      QCoreApplication::removeTranslator(translator);
    }
  }
}
