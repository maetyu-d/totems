#include "sc/osc.h"
#include <QStringDecoder>
#include <QtEndian>
#include <cstring>

namespace totems::osc {
namespace {

template <class T> void put(QByteArray &b, T v) {
    char raw[sizeof(T)];
    qToBigEndian(v, raw);
    b.append(raw, sizeof(T));
}
void pad(QByteArray &b) { while (b.size() % 4) b.append('\0'); }
void putString(QByteArray &b, const QByteArray &s) { b.append(s); b.append('\0'); pad(b); }

struct Reader {
    const QByteArray &b;
    qsizetype p = 0;
    bool bad = false;
    bool need(qsizetype n) { if (n < 0 || b.size() - p < n) bad = true; return !bad; }
    template <class T> T get() { if (!need(sizeof(T))) return T(); const T v = qFromBigEndian<T>(b.constData() + p); p += sizeof(T); return v; }
    QByteArray string() {
        const qsizetype e = b.indexOf('\0', p);
        if (e < 0) { bad = true; return {}; }
        const QByteArray s = b.mid(p, e - p);
        p = (e + 4) & ~qsizetype(3);
        if (p > b.size()) bad = true;
        return s;
    }
};

}

std::optional<qint32> Message::i(int n) const {
    if (n >= args.size() || !std::holds_alternative<qint32>(args[n])) return {};
    return std::get<qint32>(args[n]);
}
std::optional<double> Message::number(int n) const {
    if (n >= args.size()) return {};
    if (auto *v = std::get_if<qint32>(&args[n])) return *v;
    if (auto *v = std::get_if<float>(&args[n])) return *v;
    if (auto *v = std::get_if<double>(&args[n])) return *v;
    return {};
}
QString Message::s(int n) const {
    return n < args.size() && std::holds_alternative<QString>(args[n]) ? std::get<QString>(args[n]) : QString();
}

QByteArray encode(const Message &m) {
    QByteArray b, tags(","), body;
    for (const Arg &a : m.args) {
        if (auto *v = std::get_if<qint32>(&a)) { tags += 'i'; put(body, *v); }
        else if (auto *v = std::get_if<float>(&a)) { tags += 'f'; quint32 r; std::memcpy(&r, v, 4); put(body, r); }
        else if (auto *v = std::get_if<QByteArray>(&a)) { tags += 'b'; put(body, qint32(v->size())); body += *v; pad(body); }
        else if (auto *v = std::get_if<QString>(&a)) { tags += 's'; putString(body, v->toUtf8()); }
        else if (auto *v = std::get_if<double>(&a)) { tags += 'd'; quint64 r; std::memcpy(&r, v, 8); put(body, r); }
        else if (auto *v = std::get_if<qint64>(&a)) { tags += 'h'; put(body, *v); }
    }
    putString(b, m.address.toUtf8());
    putString(b, tags);
    return b + body;
}

QByteArray bundle(quint64 timetag, const QList<QByteArray> &elements) {
    QByteArray b("#bundle\0", 8);
    put(b, timetag);
    for (const QByteArray &e : elements) { put(b, qint32(e.size())); b += e; }
    return b;
}

QByteArray frame(const QByteArray &packet) {
    QByteArray b;
    b.reserve(packet.size() + 4);
    put(b, quint32(packet.size()));
    return b + packet;
}

static bool decodeInto(const QByteArray &packet, QList<Message> &out, int depth) {
    if (packet.isEmpty() || packet.size() % 4 || depth > 8) return false;
    Reader r{packet};
    const QByteArray head = r.string();
    if (r.bad) return false;
    if (head == "#bundle") {
        r.get<quint64>();
        while (!r.bad && r.p < packet.size()) {
            const qint32 n = r.get<qint32>();
            if (!r.need(n) || !decodeInto(packet.mid(r.p, n), out, depth + 1)) return false;
            r.p += n;
        }
        return !r.bad;
    }
    if (!head.startsWith('/')) return false;
    Message m;
    m.address = QString::fromUtf8(head);
    if (r.p < packet.size()) {
        const QByteArray tags = r.string();
        if (r.bad || !tags.startsWith(',')) return false;
        for (char t : tags.mid(1)) {
            switch (t) {
            case 'i': m.args << r.get<qint32>(); break;
            case 'h': m.args << r.get<qint64>(); break;
            case 'f': { const quint32 v = r.get<quint32>(); float f; std::memcpy(&f, &v, 4); m.args << f; break; }
            case 'd': { const quint64 v = r.get<quint64>(); double d; std::memcpy(&d, &v, 8); m.args << d; break; }
            case 's': m.args << QString::fromUtf8(r.string()); break;
            case 'b': {
                const qint32 n = r.get<qint32>();
                if (!r.need(n)) return false;
                m.args << packet.mid(r.p, n);
                r.p = (r.p + n + 3) & ~qsizetype(3);
                break;
            }
            case 'N': case 'T': case 'F': break;
            default: return false;
            }
            if (r.bad) return false;
        }
    }
    out << m;
    return true;
}

std::optional<QList<Message>> decode(const QByteArray &packet) {
    QList<Message> out;
    if (!decodeInto(packet, out, 0)) return {};
    return out;
}

bool Deframer::feed(const QByteArray &bytes, QList<QByteArray> *packets) {
    buffer_ += bytes;
    qsizetype p = 0;
    while (buffer_.size() - p >= 4) {
        const quint32 n = qFromBigEndian<quint32>(buffer_.constData() + p);
        if (n == 0 || n > quint32(kMaxFrame) || n % 4) return false;
        if (buffer_.size() - p - 4 < qsizetype(n)) break;
        *packets << buffer_.mid(p + 4, n);
        p += 4 + n;
    }
    buffer_.remove(0, p);
    return true;
}

}
