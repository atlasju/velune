#pragma once

#include <QObject>
#include <QPointer>
#include "Preferences.h"
#include <QStringList>

#include <memory>

class QQmlEngine;
class QTranslator;

class LanguageManager : public QObject
{
  Q_OBJECT
  Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY languageChanged)
  Q_PROPERTY(QString effectiveLanguage READ effectiveLanguage NOTIFY effectiveLanguageChanged)

public:
  explicit LanguageManager(QObject *parent = nullptr);
  ~LanguageManager() override;

  QString language() const { return language_; }
  QString effectiveLanguage() const { return effectiveLanguage_; }
  void setLanguage(const QString &language);
  void exposeTo(QQmlEngine &engine);
  static QString matchSystemLanguages(const QStringList &languages);

signals:
  void languageChanged();
  void effectiveLanguageChanged();

private:
  void updateTranslation();
  void removeTranslators();

  Preferences settings_;
  QPointer<QQmlEngine> engine_;
  QString language_;
  QString effectiveLanguage_;
  std::unique_ptr<QTranslator> applicationTranslator_;
  std::unique_ptr<QTranslator> qtBaseTranslator_;
  std::unique_ptr<QTranslator> qtDeclarativeTranslator_;
};
