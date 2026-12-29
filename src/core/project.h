// The .totems file: schema 1 (spec §9).
#pragma once
#include "core/registry.h"
#include <QByteArray>
#include <optional>

namespace totems {

struct Project {
    Document doc;
    ViewState view;
    QHash<QString, QString> instruments;     // key -> definition name
    std::optional<Document> recovery;        // last acknowledged structure when the draft differs
};

inline constexpr qsizetype kMaxProjectBytes = 16 * 1024 * 1024;

bool hasDuplicateKeys(const QByteArray &json, QString *where = nullptr);
QByteArray saveProject(const Project &);
// Structural corruption is refused; incomplete drafts load.
std::optional<Project> loadProject(const QByteArray &, QString *error);
QHash<QString, QString> instrumentsUsed(const Document &, const Registry &);

}
