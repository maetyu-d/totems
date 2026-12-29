#include "core/scheme.h"
#include "core/language.h"
#include <QStringDecoder>

namespace totems {
namespace {

struct Fail { QString message; int offset; };

struct Parser {
    const QByteArray &src;
    bool holes;
    ParseResult &out;
    int pos = 0;
    int count = 0;
    Subtree *tree = nullptr;

    void skip() {
        while (pos < src.size()) {
            const char c = src[pos];
            if (c == ';') while (pos < src.size() && src[pos] != '\n') ++pos;
            else if (c == ' ' || c == '\t' || c == '\n' || c == '\r') ++pos;
            else break;
        }
    }
    [[noreturn]] void fail(const QString &m, int at) { throw Fail{m, at}; }
    bool peek(char c) { skip(); return pos < src.size() && src[pos] == c; }
    void expect(char c) {
        if (!peek(c)) fail(pos >= src.size() ? QStringLiteral("Unexpected end of file, expected '%1'").arg(QLatin1Char(c))
                                             : QStringLiteral("Expected '%1'").arg(QLatin1Char(c)), pos);
        ++pos;
    }
    QString atom(int *start) {
        skip();
        *start = pos;
        while (pos < src.size() && !strchr("(); \t\r\n", src[pos])) ++pos;
        if (pos == *start) fail(pos >= src.size() ? QStringLiteral("Unexpected end of file") : QStringLiteral("Expected a word or number"), pos);
        return QString::fromUtf8(src.constData() + *start, pos - *start);
    }
    NodeId add(Tag tag, const QString &value, QList<NodeId> kids = {}) {
        if (++count > limits::nodes) fail(QStringLiteral("Too many nodes"), pos);
        const NodeId id = QUuid::createUuid();
        tree->nodes.insert(id, Node{tag, value, std::move(kids)});
        return id;
    }
    NodeId declaration() {
        int s;
        const QString n = atom(&s);
        if (!isIdentifier(n)) fail(QStringLiteral("'%1' is not a valid name").arg(n), s);
        if (isReserved(n)) fail(QStringLiteral("'%1' is a reserved name").arg(n), s);
        return add(Tag::Declaration, n);
    }
    NodeId expr(int depth, Role role, bool top = false) {
        if (depth > limits::depth) fail(QStringLiteral("Nested deeper than %1 levels").arg(limits::depth), pos);
        if (!peek('(')) {
            int s;
            const QString a = atom(&s);
            if (holes && a == u"?") return add(Tag::Hole, roleName(role));
            if (role == Role::Instrument) {
                if (!isIdentifier(a)) fail(QStringLiteral("Expected an instrument name"), s);
                return add(Tag::Instrument, a);
            }
            if (parseNumber(a, nullptr)) return add(Tag::Number, a);
            if (a == u"true" || a == u"false") return add(Tag::Boolean, a);
            if (isIdentifier(a) && (findBuiltin(a) || !isReserved(a))) return add(Tag::Reference, a);
            fail(QStringLiteral("'%1' is not a number or name").arg(a), s);
        }
        ++pos;
        int s;
        const QString name = atom(&s);
        if (name == u"target") {
            if (role != Role::ListTarget && role != Role::NumberTarget && role != Role::RunTarget) fail(QStringLiteral("A target only belongs where a totem, list or number is pointed at"), s);
            int ls;
            const QString label = atom(&ls);
            expect(')');
            const NodeId id = add(Tag::Target, QString());
            out.labels.insert(id, label);
            return id;
        }
        const OpInfo *op = findOperator(name);
        if (!op) fail(QStringLiteral("Unknown form '%1'").arg(name), s);
        if (role == Role::Instrument || role == Role::ListTarget || role == Role::NumberTarget || role == Role::RunTarget)
            fail(QStringLiteral("Expected %1").arg(roleName(role)), s);
        if (op->op == Op::Run && !top) fail(QStringLiteral("run cannot be nested"), s);
        QList<NodeId> kids;
        int n = 0;
        while (!peek(')')) {
            const int at = pos;
            if (at >= src.size()) fail(QStringLiteral("Unexpected end of file, expected ')'"), at);
            const Role r = n < op->fixed.size() ? op->fixed[n] : op->rest;
            if (r == Role::None) fail(QStringLiteral("Too many arguments for %1").arg(name), at);
            if (r == Role::Bindings) kids << bindings(depth + 1);
            else if (r == Role::Params) kids << params();
            else if (r == Role::Control) kids << control(depth + 1);
            else kids << expr(depth + 1, r);
            ++n;
        }
        const int min = int(op->fixed.size()) + op->restMin;
        if (n < min) fail(QStringLiteral("%1 needs %2 argument(s), found %3").arg(name).arg(min).arg(n), pos);
        ++pos;
        return add(Tag::Form, name, kids);
    }
    NodeId bindings(int depth) {
        expect('(');
        QList<NodeId> kids;
        while (!peek(')')) {
            expect('(');
            const NodeId d = declaration();
            const NodeId v = expr(depth + 2, Role::Value);
            expect(')');
            kids << add(Tag::Binding, QString(), {d, v});
        }
        ++pos;
        return add(Tag::Bindings, QString(), kids);
    }
    NodeId params() {
        expect('(');
        QList<NodeId> kids;
        while (!peek(')')) kids << declaration();
        ++pos;
        return add(Tag::Params, QString(), kids);
    }
    NodeId control(int depth) {
        int s;
        const QString k = atom(&s);
        if (!k.startsWith(u':') || !isIdentifier(k.mid(1))) fail(QStringLiteral("Expected a :control name"), s);
        if (peek(')')) fail(QStringLiteral("%1 needs a value").arg(k), pos);
        return add(Tag::Control, k.mid(1), {expr(depth + 1, Role::Number)});
    }
};

}

ParseResult parseScheme(const QByteArray &src, bool allowHoles) {
    ParseResult out;
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString check = utf8(src);
    if (utf8.hasError()) { out.error = QStringLiteral("Not valid UTF-8"); out.offset = 0; return out; }
    Parser p{src, allowHoles, out};
    try {
        for (p.skip(); p.pos < src.size(); p.skip()) {
            Subtree t;
            p.tree = &t;
            t.root = p.expr(1, Role::Body, true);
            out.roots << t;
        }
    } catch (const Fail &f) {
        out.roots.clear();
        out.labels.clear();
        out.error = f.message;
        out.offset = f.offset;
    }
    return out;
}

Subtree makeTemplate(const char *source) {
    ParseResult r = parseScheme(source, true);
    Q_ASSERT(r.ok() && r.roots.size() == 1);
    return r.roots.value(0);
}

QString toScheme(const Document &d, const NodeId &id, const QHash<NodeId, QString> &labels) {
    const Node &n = d.at(id);
    QStringList kids;
    for (const NodeId &c : n.children) kids << toScheme(d, c, labels);
    const QString body = kids.join(u' ');
    switch (n.tag) {
    case Tag::Form: return u'(' + n.value + (kids.isEmpty() ? QString() : u' ' + body) + u')';
    case Tag::Bindings: case Tag::Params: case Tag::Binding: return u'(' + body + u')';
    case Tag::Control: return u':' + n.value + u' ' + body;
    case Tag::Target: return QStringLiteral("(target %1)").arg(labels.value(id, QStringLiteral("t-") + n.value));
    case Tag::Hole: return QStringLiteral("?");
    default: return n.value;
    }
}

NodeId nodeAtPath(const Document &d, const NodeId &root, const QList<int> &path) {
    NodeId id = root;
    for (int i : path) {
        const Node &n = d.at(id);
        if (i < 0 || i >= n.children.size()) return {};
        id = n.children[i];
    }
    return d.has(id) ? id : NodeId();
}

}
