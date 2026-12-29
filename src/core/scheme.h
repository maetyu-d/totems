// Scheme notation: fixtures, chooser templates, export. Never evaluated as host code (spec §4).
#pragma once
#include "core/model.h"

namespace totems {

struct ParseResult {
    QList<Subtree> roots;
    QHash<NodeId, QString> labels;   // target node -> fixture label, for the fixture loader
    QString error;                   // empty on success
    int offset = -1;                 // UTF-8 byte offset of the error
    bool ok() const { return error.isEmpty(); }
};

// allowHoles accepts ? as an empty slot and is used only for built-in templates.
ParseResult parseScheme(const QByteArray &utf8, bool allowHoles = false);
Subtree makeTemplate(const char *source);
QString toScheme(const Document &, const NodeId &id, const QHash<NodeId, QString> &labels = {});

NodeId nodeAtPath(const Document &, const NodeId &root, const QList<int> &path);

}
