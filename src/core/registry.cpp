#include "core/registry.h"
#include "core/language.h"
#include "core/project.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtEndian>
#include <cmath>
#include <cstring>

namespace totems {

int InstrumentDef::controlIndex(const QString &k) const {
    for (int i = 0; i < controls.size(); ++i)
        if (controls[i].key == k) return i;
    return -1;
}

static bool set(QString *e, const QString &m) { if (e) *e = m; return false; }

Registry Registry::builtin() {
    Registry r;
    const QList<ControlSpec> common = {
        {QStringLiteral("freq"), 440, 20, 18000, QStringLiteral("Hz")},
        {QStringLiteral("amp"), 0.06, 0, 0.25, QStringLiteral("linear")},
        {QStringLiteral("dur"), 0.2, 0.01, 8, QStringLiteral("s")},
        {QStringLiteral("pan"), 0, -1, 1, QStringLiteral("bipolar")}};
    QList<ControlSpec> pulse = common;
    pulse << ControlSpec{QStringLiteral("cutoff"), 1800, 40, 18000, QStringLiteral("Hz")}
          << ControlSpec{QStringLiteral("width"), 0.5, 0.05, 0.95, QStringLiteral("ratio")};
    for (const char *k : {"sine", "pulse", "noise"}) {
        const QString key = QString::fromLatin1(k), def = QStringLiteral("totems_%1_v1").arg(key);
        r.add(std::make_shared<InstrumentDef>(InstrumentDef{key, def, def + QStringLiteral(".scsyndef"), 9,
                                                            key == u"pulse" ? pulse : common}));
    }
    return r;
}

InstrumentPtr Registry::parseManifest(const QByteArray &json, QString *error) {
    QString why;
    if (json.size() > 64 * 1024) { set(error, QStringLiteral("Manifest is larger than 64 KiB")); return {}; }
    if (hasDuplicateKeys(json, &why)) { set(error, why); return {}; }
    QJsonParseError pe;
    const QJsonObject o = QJsonDocument::fromJson(json, &pe).object();
    if (pe.error != QJsonParseError::NoError) { set(error, pe.errorString()); return {}; }
    if (o[u"schema"].toInt() != 1) { set(error, QStringLiteral("Unsupported manifest schema")); return {}; }
    auto d = std::make_shared<InstrumentDef>();
    d->key = o[u"key"].toString();
    d->def = o[u"def"].toString();
    d->file = o[u"file"].toString();
    d->maxLifetime = o[u"maxLifetimeSec"].toDouble();
    if (!isIdentifier(d->key) || isReserved(d->key) || d->key == u"master") { set(error, QStringLiteral("Bad instrument key")); return {}; }
    if (!isIdentifier(d->def) || d->def.size() > 200 || d->def == QLatin1String(kMasterDef)) { set(error, QStringLiteral("Bad definition name")); return {}; }
    if (d->file != QFileInfo(d->file).fileName() || d->file != d->def + QStringLiteral(".scsyndef")) {
        set(error, QStringLiteral("The file must sit beside its manifest and be named after the definition")); return {};
    }
    if (!(d->maxLifetime > 0 && d->maxLifetime <= 600)) { set(error, QStringLiteral("maxLifetimeSec must be above 0 and at most 600")); return {}; }
    const QJsonObject c = o[u"controls"].toObject();
    // Common controls first, in a stable reading order.
    QStringList keys = c.keys();
    const QStringList first = {QStringLiteral("freq"), QStringLiteral("amp"), QStringLiteral("dur"), QStringLiteral("pan")};
    QStringList ordered;
    for (const QString &k : first) if (keys.removeOne(k)) ordered << k;
    ordered << keys;
    for (const QString &k : ordered) {
        const QJsonArray a = c[k].toArray();
        if (!isIdentifier(k) || k == u"out" || k == u"target" || k == u"gate" || a.size() != 4 || !a[0].isDouble() || !a[1].isDouble() || !a[2].isDouble() || !a[3].isString()) {
            set(error, QStringLiteral("Control '%1' needs [default, min, max, unit]").arg(k)); return {};
        }
        ControlSpec s{k, a[0].toDouble(), a[1].toDouble(), a[2].toDouble(), a[3].toString()};
        if (!(s.min <= s.def && s.def <= s.max) || std::fabs(s.min) > 1e9 || std::fabs(s.max) > 1e9) {
            set(error, QStringLiteral("Control '%1' has an invalid range").arg(k)); return {};
        }
        d->controls << s;
    }
    if (d->controls.size() > 64) { set(error, QStringLiteral("Too many controls")); return {}; }
    return d;
}

std::optional<SynthDefInfo> readSynthDef(const QByteArray &b, QString *error) {
    qsizetype p = 0;
    bool bad = false;
    auto need = [&](qsizetype n) { if (n < 0 || b.size() - p < n) bad = true; return !bad; };
    auto i32 = [&]() -> qint32 { if (!need(4)) return 0; const auto v = qFromBigEndian<qint32>(b.constData() + p); p += 4; return v; };
    auto i16 = [&]() -> qint32 { if (!need(2)) return 0; const auto v = qFromBigEndian<qint16>(b.constData() + p); p += 2; return v; };
    auto f32 = [&]() -> float { const qint32 v = i32(); float f; std::memcpy(&f, &v, 4); return f; };
    auto pstr = [&]() -> QString {
        if (!need(1)) return {};
        const int n = quint8(b[p++]);
        if (!need(n)) return {};
        const QString s = QString::fromLatin1(b.constData() + p, n);
        p += n;
        return s;
    };
    if (b.size() > 4 * 1024 * 1024) { set(error, QStringLiteral("SynthDef file is too large")); return {}; }
    if (!b.startsWith("SCgf")) { set(error, QStringLiteral("Not a compiled SynthDef")); return {}; }
    p = 4;
    const int version = i32();
    if (version < 1 || version > 2) { set(error, QStringLiteral("Unsupported SynthDef version")); return {}; }
    if (i16() != 1) { set(error, QStringLiteral("The file must contain exactly one SynthDef")); return {}; }
    auto num = [&] { return version == 2 ? i32() : i16(); };
    SynthDefInfo info;
    info.name = pstr();
    const int constants = num();
    if (!need(qsizetype(constants) * 4)) { set(error, QStringLiteral("Truncated SynthDef")); return {}; }
    p += qsizetype(constants) * 4;
    const int params = num();
    if (!need(qsizetype(params) * 4)) { set(error, QStringLiteral("Truncated SynthDef")); return {}; }
    QList<float> values;
    for (int i = 0; i < params; ++i) values << f32();
    const int names = num();
    for (int i = 0; i < names && !bad; ++i) {
        const QString n = pstr();
        const int at = num();
        if (at < 0 || at >= values.size()) bad = true;
        else info.controls << qMakePair(n, values[at]);
    }
    if (bad) { set(error, QStringLiteral("Truncated SynthDef")); return {}; }
    return info;
}

InstrumentPtr Registry::loadPair(const QString &path, QString *error) {
    QFile mf(path);
    if (!mf.open(QIODevice::ReadOnly)) { set(error, mf.errorString()); return {}; }
    const InstrumentPtr d = parseManifest(mf.read(64 * 1024 + 1), error);
    if (!d) return {};
    const QFileInfo fi(QFileInfo(path).dir().filePath(d->file));
    if (!fi.isFile() || fi.isSymLink()) { set(error, QStringLiteral("%1 is missing").arg(d->file)); return {}; }
    if (fi.size() > 4 * 1024 * 1024) { set(error, QStringLiteral("%1 is too large").arg(d->file)); return {}; }
    QFile sf(fi.absoluteFilePath());
    if (!sf.open(QIODevice::ReadOnly)) { set(error, sf.errorString()); return {}; }
    const auto info = readSynthDef(sf.readAll(), error);
    if (!info) return {};
    if (info->name != d->def) { set(error, QStringLiteral("The compiled definition is named '%1', not '%2'").arg(info->name, d->def)); return {}; }
    bool hasOut = false;
    QSet<QString> seen;
    for (const auto &[name, def] : info->controls) {
        if (name == u"out") { hasOut = true; continue; }
        seen.insert(name);
        const int i = d->controlIndex(name);
        if (i < 0) { set(error, QStringLiteral("The definition has a control '%1' that the manifest does not list").arg(name)); return {}; }
        if (std::fabs(d->controls[i].def - def) > 1e-5 * std::max(1.0, std::fabs(d->controls[i].def))) {
            set(error, QStringLiteral("Default for '%1' differs between manifest and definition").arg(name)); return {};
        }
    }
    if (!hasOut) { set(error, QStringLiteral("The definition has no 'out' control")); return {}; }
    for (const ControlSpec &c : d->controls)
        if (!seen.contains(c.key)) { set(error, QStringLiteral("The definition has no control named '%1'").arg(c.key)); return {}; }
    auto full = std::make_shared<InstrumentDef>(*d);
    full->file = fi.absoluteFilePath();
    return full;
}

bool Registry::add(InstrumentPtr d, QString *error, bool replace) {
    if (defs_.contains(d->key) && !replace) return set(error, QStringLiteral("An instrument named '%1' already exists").arg(d->key));
    for (const InstrumentPtr &o : std::as_const(defs_))
        if (o->def == d->def && o->key != d->key) return set(error, QStringLiteral("Definition '%1' is already in use").arg(d->def));
    if (!defs_.contains(d->key)) order_ << d->key;
    defs_.insert(d->key, std::move(d));
    return true;
}

int Registry::loadDirectory(const QString &dir, QStringList *problems, bool replace) {
    int n = 0;
    const QDir q(dir);
    for (const QString &f : q.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name)) {
        if (f == u"totems_master_v1.json") continue;
        QString e;
        const InstrumentPtr d = loadPair(q.filePath(f), &e);
        if (d && add(d, &e, replace)) ++n;
        else if (problems) *problems << f + QStringLiteral(": ") + e;
    }
    return n;
}

}
