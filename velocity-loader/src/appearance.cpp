#include "appearance.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>

namespace {

const QColor kAccents[]{
    QColor("#adc0ff"), QColor("#bea4ff"), QColor("#7ae0b5"), QColor("#ffab70"), QColor("#d2d6e0"),
};

} // namespace

Appearance::Appearance(const QString &configPath, QObject *parent)
    : QObject(parent),
      m_configPath(configPath.isEmpty() ? QDir::homePath() + "/.config/velocity/ui.json" : configPath) {
    load();
}

QColor Appearance::accent() const {
    return accentColor(m_accentTheme);
}

QColor Appearance::accentColor(int theme) const {
    return kAccents[std::clamp(theme, 0, 4)];
}

QColor Appearance::background() const {
    if (m_surfaceStyle == 1)
        return QColor("#0b0c10");
    if (m_surfaceStyle == 2)
        return QColor(11, 12, 16, 132);
    return QColor(11, 12, 16, 210);
}

QColor Appearance::card() const {
    if (m_surfaceStyle == 1)
        return QColor("#14151a");
    if (m_surfaceStyle == 2)
        return QColor(52, 60, 88, 112);
    return QColor(24, 27, 37, 226);
}

QColor Appearance::elevated() const {
    if (m_surfaceStyle == 1)
        return QColor("#1e2028");
    if (m_surfaceStyle == 2)
        return QColor(86, 98, 136, 138);
    return QColor(42, 47, 63, 242);
}

QColor Appearance::border() const {
    if (m_surfaceStyle == 1)
        return QColor(255, 255, 255, 24);
    if (m_surfaceStyle == 2) {
        QColor color = accent();
        color.setAlpha(112);
        return color;
    }
    return QColor(255, 255, 255, 32);
}

void Appearance::setSurfaceStyle(int style) {
    style = std::clamp(style, 0, 2);
    if (m_surfaceStyle == style)
        return;
    m_surfaceStyle = style;
    save();
    emit changed();
}

void Appearance::setAccentTheme(int theme) {
    theme = std::clamp(theme, 0, 4);
    if (m_accentTheme == theme)
        return;
    m_accentTheme = theme;
    save();
    emit changed();
}

QString Appearance::surfaceName(int style) const {
    switch (style) {
    case 1: return QStringLiteral("Obsidian");
    case 2: return QStringLiteral("Liquid Glass");
    default: return QStringLiteral("Glass");
    }
}

QString Appearance::accentName(int theme) const {
    switch (theme) {
    case 1: return QStringLiteral("Violet");
    case 2: return QStringLiteral("Mint");
    case 3: return QStringLiteral("Amber");
    case 4: return QStringLiteral("Silver");
    default: return QStringLiteral("Velocity Blue");
    }
}

void Appearance::load() {
    QFile file(m_configPath);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
    m_surfaceStyle = std::clamp(object.value("surface").toInt(0), 0, 2);
    m_accentTheme = std::clamp(object.value("accent").toInt(0), 0, 4);
}

void Appearance::save() const {
    QDir().mkpath(QFileInfo(m_configPath).absolutePath());
    QFile file(m_configPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    QJsonObject object;
    object.insert("surface", m_surfaceStyle);
    object.insert("accent", m_accentTheme);
    file.write(QJsonDocument(object).toJson(QJsonDocument::Compact));
}
