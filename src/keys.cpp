#include "keys.h"
#include "wire.h"
#include <QFileInfo>
#include <QJsonArray>
#include <QSet>
#include <QSettings>

namespace hos {
namespace {
struct Action { const char *id, *label, *api; int key; };
const Action actions[] = {
    {"back", "返回", "Driver.pressBack", -1},
    {"home", "主页", "Driver.triggerKey", 1},
    {"recents", "最近任务", "Driver.triggerKey", 2210},
    {"power", "电源", "Driver.triggerKey", 18},
    {"volumeUp", "音量加", "Driver.triggerKey", 16},
    {"volumeDown", "音量减", "Driver.triggerKey", 17},
    {"enter", "回车", "Driver.triggerKey", 2054},
    {"del", "退格", "Driver.triggerKey", 2055},
};
const char *sequences[] = {
    "Ctrl+Alt+Left", "Ctrl+Alt+H", "Ctrl+Alt+R", "Ctrl+Alt+P",
    "Ctrl+Alt+Up", "Ctrl+Alt+Down", "Return", "Backspace",
};
bool normalize(const QString &text, QString *out) {
    if (text.isEmpty()) { *out = {}; return true; }
    auto keys = QKeySequence(text, QKeySequence::PortableText);
    if (keys.isEmpty()) return false;
    *out = keys.toString(QKeySequence::PortableText);
    return true;
}
}

KeyMap KeyMap::defaults() {
    KeyMap map;
    for (int i = 0; i < int(sizeof actions / sizeof *actions); ++i)
        map.items.push_back({actions[i].id, actions[i].label, sequences[i]});
    return map;
}

bool KeyMap::rebind(const QString &id, const QString &sequence, QString *conflict) {
    int index = -1;
    for (int i = 0; i < items.size(); ++i) if (items[i].id == id) index = i;
    if (index < 0) { if (conflict) *conflict = "未知动作"; return false; }
    QString next;
    if (!normalize(sequence, &next)) { if (conflict) *conflict = "无法识别该快捷键"; return false; }
    if (!next.isEmpty()) {
        auto keys = QKeySequence(next, QKeySequence::PortableText);
        for (int i = 0; i < items.size(); ++i) {
            if (i == index || items[i].sequence.isEmpty()) continue;
            if (QKeySequence(items[i].sequence, QKeySequence::PortableText) == keys) {
                if (conflict) *conflict = "与「" + items[i].label + "」冲突，未更改";
                return false;
            }
        }
    }
    items[index].sequence = next;
    if (conflict) conflict->clear();
    return true;
}

void KeyMap::reset() { *this = defaults(); }

QString KeyMap::actionFor(const QKeySequence &keys) const {
    if (keys.isEmpty()) return {};
    for (const auto &item : items) {
        if (item.sequence.isEmpty()) continue;
        if (QKeySequence(item.sequence, QKeySequence::PortableText) == keys) return item.id;
    }
    return {};
}

Settings Settings::load(const QString &path, QString *warning) {
    Settings settings;
    settings.keys = KeyMap::defaults();
    if (path.isEmpty() || !QFileInfo::exists(path)) return settings;
    QSettings ini(path, QSettings::IniFormat);
    if (ini.status() != QSettings::NoError) {
        if (warning) *warning = "快捷键配置无法读取，已使用默认";
        return settings;
    }
    settings.saveDir = ini.value("media/dir").toString();
    auto base = KeyMap::defaults().list();
    auto next = base;
    for (auto &item : next) item.sequence.clear();
    QSet<QString> used, saved;
    bool warn = false;
    for (const auto &item : settings.keys.list())
        if (ini.contains("shortcuts/" + item.id)) saved.insert(item.id);
    for (auto &item : next) {
        if (!saved.contains(item.id)) continue;
        QString normalized;
        if (!normalize(ini.value("shortcuts/" + item.id).toString(), &normalized) ||
            (!normalized.isEmpty() && used.contains(normalized))) {
            warn = true;
            continue;
        }
        item.sequence = normalized;
        if (!normalized.isEmpty()) used.insert(normalized);
    }
    for (int i = 0; i < next.size(); ++i) {
        if (saved.contains(next[i].id) || !next[i].sequence.isEmpty()) continue;
        if (!base[i].sequence.isEmpty() && used.contains(base[i].sequence)) { warn = true; continue; }
        next[i].sequence = base[i].sequence;
        if (!base[i].sequence.isEmpty()) used.insert(base[i].sequence);
    }
    settings.keys.replace(next);
    if (warn && warning) *warning = "部分快捷键无效或冲突，已忽略";
    return settings;
}

bool Settings::save(const QString &path, QString *error) const {
    if (path.isEmpty()) { if (error) *error = "未设置配置路径"; return false; }
    QSettings ini(path, QSettings::IniFormat);
    ini.remove("shortcuts");
    for (const auto &item : keys.list()) ini.setValue("shortcuts/" + item.id, item.sequence);
    ini.setValue("media/dir", saveDir);
    ini.sync();
    if (ini.status() != QSettings::NoError) { if (error) *error = "快捷键配置未能保存"; return false; }
    return true;
}

QByteArray controlCall(quint32 id, const QString &driver, const QString &action,
                       QString *label, QString *error) {
    for (const auto &item : actions) {
        if (action != item.id) continue;
        if (label) *label = item.label;
        QJsonArray args;
        if (item.key >= 0) args << item.key;
        return driverApi(id, driver, item.api, args);
    }
    if (error) *error = "未知动作";
    return {};
}
}
