#pragma once

#include <QColor>
#include <QObject>
#include <QString>

// Shared visual presets with the in-game menu: three surface styles and five
// accent themes. Persisted in ~/.config/velocity/ui.json so the loader and the
// overlay look the same.
class Appearance : public QObject {
    Q_OBJECT
    Q_PROPERTY(int surfaceStyle READ surfaceStyle WRITE setSurfaceStyle NOTIFY changed)
    Q_PROPERTY(int accentTheme READ accentTheme WRITE setAccentTheme NOTIFY changed)
    Q_PROPERTY(QColor accent READ accent NOTIFY changed)
    Q_PROPERTY(QColor background READ background NOTIFY changed)
    Q_PROPERTY(QColor card READ card NOTIFY changed)
    Q_PROPERTY(QColor elevated READ elevated NOTIFY changed)
    Q_PROPERTY(QColor border READ border NOTIFY changed)
    Q_PROPERTY(QColor foreground READ foreground NOTIFY changed)
    Q_PROPERTY(QColor dim READ dim NOTIFY changed)
    Q_PROPERTY(QColor faint READ faint NOTIFY changed)
    Q_PROPERTY(bool blur READ blur NOTIFY changed)

public:
    explicit Appearance(const QString &configPath = {}, QObject *parent = nullptr);

    int surfaceStyle() const { return m_surfaceStyle; }
    int accentTheme() const { return m_accentTheme; }
    QColor accent() const;
    QColor background() const;
    QColor card() const;
    QColor elevated() const;
    QColor border() const;
    QColor foreground() const { return QColor("#f3f5fc"); }
    QColor dim() const { return QColor("#c1c9dc"); }
    QColor faint() const { return QColor("#7a8298"); }
    bool blur() const { return m_surfaceStyle == 0 || m_surfaceStyle == 2; }

    void setSurfaceStyle(int style);
    void setAccentTheme(int theme);
    Q_INVOKABLE QString surfaceName(int style) const;
    Q_INVOKABLE QString accentName(int theme) const;
    Q_INVOKABLE QColor accentColor(int theme) const;

signals:
    void changed();

private:
    void load();
    void save() const;

    QString m_configPath;
    int m_surfaceStyle = 0;
    int m_accentTheme = 0;
};
