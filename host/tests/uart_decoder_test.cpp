#include "uart_decoder.hpp"
#include "signal_builder.hpp"
#include <gtest/gtest.h>

namespace {

constexpr uint8_t TX = 0;
constexpr uint8_t RX = 1;
constexpr uint64_t FREQ = 1'000'000;  // sample rate
constexpr uint64_t BAUD = 100'000;    // -> 10 samples per bit
constexpr std::size_t SPB = FREQ / BAUD;

// The decoder stays silent until it saw 12 good frames in a row
// (it is locking onto the stream), see handling_uart_member::update.
constexpr int WARMUP_FRAMES = 12;

struct Frame {
    uint32_t data;
    uint8_t data_bits = 8;
    char parity = 'N';   // 'N', 'E', 'O'
    uint8_t stop_bits = 1;
    bool bad_parity = false;
    bool bad_stop = false;
};

class UARTLine {
  public:
    explicit UARTLine(uint8_t pin) : pin_(pin), sig_(0xFF) { sig_.hold(3 * SPB); }

    UARTLine &frame(const Frame &f) {
        put(0); // start bit
        uint8_t ones = 0;
        for (uint8_t i = 0; i < f.data_bits; i++) {
            uint8_t b = (f.data >> i) & 1; // LSB first
            ones += b;
            put(b);
        }
        if (f.parity != 'N') {
            uint8_t p = (f.parity == 'E') ? (ones & 1) : !(ones & 1);
            put(f.bad_parity ? !p : p);
        }
        for (uint8_t i = 0; i < f.stop_bits; i++)
            put(f.bad_stop ? 0 : 1);
        put(1); // idle gap between frames
        return *this;
    }
    UARTLine &frames(int n, const Frame &f) {
        for (int i = 0; i < n; i++)
            frame(f);
        return *this;
    }
    const std::vector<uint8_t> &samples() const { return sig_.samples(); }

  private:
    void put(uint8_t level) { sig_.set(pin_, level).hold(SPB); }
    uint8_t pin_;
    SignalBuilder sig_;
};

} // namespace

TEST(UARTDecoder, SilentDuringWarmup) {
    UARTLine line(TX);
    line.frames(WARMUP_FRAMES, {0x55});

    UART_decoder dec(TX, RX, 8, 0, 1, BAUD, FREQ);
    EXPECT_TRUE(run_decoder(dec, line.samples()).empty());
}

TEST(UARTDecoder, Decodes8N1AfterWarmup) {
    UARTLine line(TX);
    line.frames(WARMUP_FRAMES, {0x55}).frame({0xA5}).frame({0x3C});

    UART_decoder dec(TX, RX, 8, 0, 1, BAUD, FREQ);
    auto ev = run_decoder(dec, line.samples());

    std::vector<std::string> fin{"STOP, FIN DATA: A5/0XA5",
                                 "STOP, FIN DATA: 3C/0X3C"};
    EXPECT_EQ(texts_with_prefix(ev, 0, "STOP"), fin);
    EXPECT_EQ(texts_with_prefix(ev, 0, "START").size(), 2u);
    EXPECT_TRUE(texts(ev, 1).empty()) << "RX line was idle";
}

TEST(UARTDecoder, ShowsDataBitByBit) {
    UARTLine line(TX);
    line.frames(WARMUP_FRAMES, {0x00}).frame({0x03});

    UART_decoder dec(TX, RX, 8, 0, 1, BAUD, FREQ);
    auto ev = texts(run_decoder(dec, line.samples()), 0);

    std::vector<std::string> expected{
        "START",          "DATA: 01/0X01", "DATA: 03/0X03", "DATA: 03/0X03",
        "DATA: 03/0X03", "DATA: 03/0X03",  "DATA: 03/0X03", "DATA: 03/0X03",
        "DATA: 03/0X03", "STOP, FIN DATA: 03/0X03"};
    EXPECT_EQ(ev, expected);
}

TEST(UARTDecoder, EvenParityOk) {
    UARTLine line(TX);
    Frame f{0x07, 8, 'E'};
    line.frames(WARMUP_FRAMES, f).frame(f);

    UART_decoder dec(TX, RX, 8, 2, 1, BAUD, FREQ);
    auto ev = run_decoder(dec, line.samples());

    EXPECT_EQ(texts_with_prefix(ev, 0, "PAIRITY"),
              std::vector<std::string>{"PAIRITY OK"});
    EXPECT_EQ(texts_with_prefix(ev, 0, "STOP"),
              std::vector<std::string>{"STOP, FIN DATA: 07/0X07"});
}

TEST(UARTDecoder, OddParityOk) {
    UARTLine line(TX);
    Frame f{0x07, 8, 'O'};
    line.frames(WARMUP_FRAMES, f).frame(f);

    UART_decoder dec(TX, RX, 8, 1, 1, BAUD, FREQ);
    auto ev = run_decoder(dec, line.samples());

    EXPECT_EQ(texts_with_prefix(ev, 0, "PAIRITY"),
              std::vector<std::string>{"PAIRITY OK"});
}

TEST(UARTDecoder, ParityErrorIsReportedEvenDuringWarmup) {
    UARTLine line(TX);
    Frame bad{0x07, 8, 'E', 1, true};
    line.frame(bad);

    UART_decoder dec(TX, RX, 8, 2, 1, BAUD, FREQ);
    auto ev = run_decoder(dec, line.samples());

    EXPECT_EQ(texts(ev, 0), std::vector<std::string>{"PAIRITY ERR"});
}

TEST(UARTDecoder, ParityErrorRestartsWarmup) {
    UARTLine line(TX);
    Frame good{0x07, 8, 'E'};
    Frame bad{0x07, 8, 'E', 1, true};
    line.frames(WARMUP_FRAMES, good).frame(bad).frame(good);

    UART_decoder dec(TX, RX, 8, 2, 1, BAUD, FREQ);
    auto ev = run_decoder(dec, line.samples());

    // the good frame after the error is not shown: decoder is warming up again
    EXPECT_TRUE(texts_with_prefix(ev, 0, "STOP").empty());
}

TEST(UARTDecoder, FrameErrorOnMissingStopBit) {
    UARTLine line(TX);
    Frame bad{0x5A};
    bad.bad_stop = true;
    line.frames(WARMUP_FRAMES, {0x55}).frame(bad);

    UART_decoder dec(TX, RX, 8, 0, 1, BAUD, FREQ);
    auto ev = run_decoder(dec, line.samples());

    EXPECT_EQ(texts_with_prefix(ev, 0, "FRAME_ER"),
              std::vector<std::string>{"FRAME_ER, ER DATA: 5A/0X5A"});
}

TEST(UARTDecoder, TwoStopBits) {
    UARTLine line(TX);
    Frame f{0x81, 8, 'N', 2};
    line.frames(WARMUP_FRAMES, f).frame(f);

    UART_decoder dec(TX, RX, 8, 0, 2, BAUD, FREQ);
    auto ev = run_decoder(dec, line.samples());

    EXPECT_EQ(texts_with_prefix(ev, 0, "STOP"),
              std::vector<std::string>{"STOP, FIN DATA: 81/0X81"});
}

TEST(UARTDecoder, SevenDataBits) {
    UARTLine line(TX);
    Frame f{0x41, 7};
    line.frames(WARMUP_FRAMES, f).frame(f);

    UART_decoder dec(TX, RX, 7, 0, 1, BAUD, FREQ);
    auto ev = run_decoder(dec, line.samples());

    EXPECT_EQ(texts_with_prefix(ev, 0, "STOP"),
              std::vector<std::string>{"STOP, FIN DATA: 41/0X41"});
}

TEST(UARTDecoder, RxGoesToSecondTrack) {
    UARTLine line(RX);
    line.frames(WARMUP_FRAMES, {0x55}).frame({0x42});

    UART_decoder dec(TX, RX, 8, 0, 1, BAUD, FREQ);
    auto ev = run_decoder(dec, line.samples());

    EXPECT_TRUE(texts(ev, 0).empty()) << "TX line was idle";
    EXPECT_EQ(texts_with_prefix(ev, 1, "STOP"),
              std::vector<std::string>{"STOP, FIN DATA: 42/0X42"});
}

TEST(UARTDecoder, NonIntegerSamplesPerBit) {
    // 1 MHz / 115200 = 8.68 samples per bit: the decoder keeps time in 1/256
    // of a sample so it must still lock on when the sender is that fast.
    constexpr uint64_t baud = 115'200;
    SignalBuilder sig(0xFF);
    sig.hold(30);
    double t = 0;
    const double spb = double(FREQ) / baud;
    std::size_t done = 0;
    auto put = [&](uint8_t level) {
        t += spb;
        auto until = static_cast<std::size_t>(t);
        sig.set(TX, level).hold(until - done);
        done = until;
    };
    for (int n = 0; n < WARMUP_FRAMES + 1; n++) {
        uint8_t v = (n == WARMUP_FRAMES) ? 0xC3 : 0x55;
        put(0);
        for (int i = 0; i < 8; i++)
            put((v >> i) & 1);
        put(1);
        put(1);
    }

    UART_decoder dec(TX, RX, 8, 0, 1, baud, FREQ);
    auto ev = run_decoder(dec, sig.samples());

    EXPECT_EQ(texts_with_prefix(ev, 0, "STOP"),
              std::vector<std::string>{"STOP, FIN DATA: C3/0XC3"});
}

TEST(UARTDecoder, TrackNamesAndPinRoles) {
    UART_decoder dec(2, 5, 8, 0, 1, BAUD, FREQ);
    EXPECT_EQ(dec.track_names(), (std::vector<std::string>{"TX", "RX"}));
    EXPECT_EQ(dec.pin_roles(2), "UART_TX");
    EXPECT_EQ(dec.pin_roles(5), "UART_RX");
    EXPECT_EQ(dec.pin_roles(0), "");
}
