#pragma once
// Helpers for tests: build captured samples (one byte per sample, one bit
// per channel) and run them through a decoder.
#include "decoders.hpp"
#include <cstdint>
#include <string>
#include <vector>

struct Recorded {
    std::size_t sample; // index of the sample that produced the event
    uint8_t track;
    std::string txt;
};

class SignalBuilder {
  public:
    explicit SignalBuilder(uint8_t initial = 0) : current_(initial) {}

    SignalBuilder &set(uint8_t pin, uint8_t level) {
        if (level)
            current_ |= static_cast<uint8_t>(1u << pin);
        else
            current_ &= static_cast<uint8_t>(~(1u << pin));
        return *this;
    }

    // append the current state `count` times
    SignalBuilder &hold(std::size_t count = 1) {
        samples_.insert(samples_.end(), count, current_);
        return *this;
    }

    const std::vector<uint8_t> &samples() const { return samples_; }

  private:
    uint8_t current_;
    std::vector<uint8_t> samples_;
};

inline std::vector<Recorded> run_decoder(Decoder &dec,
                                         const std::vector<uint8_t> &samples) {
    std::vector<Recorded> out;
    std::vector<Event> ev;
    for (std::size_t i = 0; i < samples.size(); i++) {
        dec.update(samples[i], ev);
        for (auto &e : ev)
            out.push_back({i, e.num, e.txt});
        ev.clear();
    }
    return out;
}

// texts of the events on one track, in order
inline std::vector<std::string> texts(const std::vector<Recorded> &events,
                                      uint8_t track) {
    std::vector<std::string> out;
    for (auto &e : events)
        if (e.track == track)
            out.push_back(e.txt);
    return out;
}

// only texts that start with `prefix`
inline std::vector<std::string> texts_with_prefix(
    const std::vector<Recorded> &events, uint8_t track,
    const std::string &prefix) {
    std::vector<std::string> out;
    for (auto &e : events)
        if (e.track == track && e.txt.starts_with(prefix))
            out.push_back(e.txt);
    return out;
}
