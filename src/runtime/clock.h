// Musical time. Onsets are computed from a segment origin, so error never accumulates per tick (spec §6).
#pragma once
#include <QtGlobal>

namespace totems {

class TickClock {
public:
    void reset(int bpm, int tpb) { *this = TickClock(); bpm_ = bpm; tpb_ = tpb; }
    void setBpm(int bpm);                 // from the current tick on; its onset is preserved
    void advance(quint64 ticks = 1) { tick_ += ticks; }
    quint64 tick() const { return tick_; }
    double onset(quint64 ahead = 0) const; // seconds since tick zero
    double interval() const { return 60.0 / (double(bpm_) * tpb_); }
    double beat() const { return double(tick_) / tpb_; }
    int bpm() const { return bpm_; }
    int tpb() const { return tpb_; }
private:
    quint64 tick_ = 0, segTick_ = 0;
    double segOnset_ = 0;
    int bpm_ = 120, tpb_ = 4;
};

// Injected so tests can run without waiting.
struct TimeSource {
    virtual ~TimeSource() = default;
    virtual qint64 steadyNs() = 0;
    virtual qint64 systemNs() = 0;        // Unix epoch
};
TimeSource &realTime();
void replaceRealTime(TimeSource *);       // for tools that film: before anything has asked for the time

// Seconds since 1900 in the high word, binary fraction in the low word; wraps modulo 2^32 seconds.
quint64 ntpFromUnixNs(qint64 unixNs);

}
