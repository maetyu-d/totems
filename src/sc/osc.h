// OSC 1.0 encoding, decoding and TCP framing (spec §8). No Qt event loop needed.
#pragma once
#include <QByteArray>
#include <QList>
#include <QString>
#include <optional>
#include <variant>

namespace totems::osc {

using Arg = std::variant<qint32, float, QByteArray, QString, double, qint64>;  // blob is QByteArray
struct Message {
    QString address;
    QList<Arg> args;
    std::optional<qint32> i(int n) const;
    std::optional<double> number(int n) const;
    QString s(int n) const;
};

inline constexpr quint64 kImmediately = 1;
inline constexpr qsizetype kMaxFrame = 4 * 1024 * 1024;

QByteArray encode(const Message &);
QByteArray bundle(quint64 timetag, const QList<QByteArray> &elements);
QByteArray frame(const QByteArray &packet);

// Decodes a message, or every message inside a (nested) bundle. nullopt when malformed.
std::optional<QList<Message>> decode(const QByteArray &packet);

// Reassembles length-prefixed packets from arbitrary reads.
class Deframer {
public:
    // False when the stream is corrupt; the connection must then be dropped.
    bool feed(const QByteArray &bytes, QList<QByteArray> *packets);
private:
    QByteArray buffer_;
};

}
