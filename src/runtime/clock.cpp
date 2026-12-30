#include "runtime/clock.h"
#include <chrono>

namespace totems {

double TickClock::onset(quint64 ahead) const {
    return segOnset_ + double(tick_ + ahead - segTick_) * 60.0 / (double(bpm_) * tpb_);
}

void TickClock::setBpm(int bpm) {
    if (bpm == bpm_) return;
    segOnset_ = onset();
    segTick_ = tick_;
    bpm_ = bpm;
}

static TimeSource *stand_in = nullptr;
void replaceRealTime(TimeSource *t) { stand_in = t; }

TimeSource &realTime() {
    if (stand_in) return *stand_in;
    struct Real final : TimeSource {
        qint64 steadyNs() override { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
        qint64 systemNs() override { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }
    };
    static Real r;
    return r;
}

quint64 ntpFromUnixNs(qint64 ns) {
    const quint64 seconds = quint64(ns / 1000000000) + 2208988800ULL;
    const quint64 frac = (quint64(ns % 1000000000) << 32) / 1000000000ULL;
    return ((seconds & 0xffffffffULL) << 32) | frac;
}

}
