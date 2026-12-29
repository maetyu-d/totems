// Instruments described by versioned JSON manifests (spec §8).
#pragma once
#include "core/model.h"
#include <memory>
#include <optional>

namespace totems {

struct ControlSpec {
    QString key;
    double def = 0, min = 0, max = 0;
    QString unit;
};

struct InstrumentDef {
    QString key, def, file;     // file is an absolute path once loaded from disk
    double maxLifetime = 9;
    QList<ControlSpec> controls;
    int controlIndex(const QString &key) const;
};
using InstrumentPtr = std::shared_ptr<const InstrumentDef>;

// Names and defaults read back out of a compiled .scsyndef (format versions 1 and 2).
struct SynthDefInfo { QString name; QList<QPair<QString, float>> controls; };
std::optional<SynthDefInfo> readSynthDef(const QByteArray &bytes, QString *error);

class Registry {
public:
    static Registry builtin();                      // compiled-in copy of the shipped manifests
    static InstrumentPtr parseManifest(const QByteArray &json, QString *error);
    // Validates manifest and compiled file against each other.
    static InstrumentPtr loadPair(const QString &manifestPath, QString *error);

    bool add(InstrumentPtr, QString *error = nullptr, bool replace = false);
    InstrumentPtr find(const QString &key) const { return defs_.value(key); }
    QStringList keys() const { return order_; }
    int loadDirectory(const QString &dir, QStringList *problems, bool replace);

private:
    QHash<QString, InstrumentPtr> defs_;
    QStringList order_;
};

inline constexpr const char *kMasterDef = "totems_master_v1";

}
