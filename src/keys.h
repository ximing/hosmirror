#pragma once
#include <QKeySequence>
#include <QString>
#include <QVector>

namespace hos {
struct Shortcut {
    QString id, label, sequence;
};

class KeyMap {
public:
    static KeyMap defaults();
    QVector<Shortcut> list() const { return items; }
    void replace(QVector<Shortcut> next) { items = std::move(next); }
    bool rebind(const QString &id, const QString &sequence, QString *conflict);
    void reset();
    QString actionFor(const QKeySequence &keys) const;
private:
    QVector<Shortcut> items;
};

struct Settings {
    KeyMap keys;
    QString saveDir;
    static Settings load(const QString &path, QString *warning);
    bool save(const QString &path, QString *error) const;
};

QByteArray controlCall(quint32 id, const QString &driver, const QString &action,
                       QString *label, QString *error);
}
