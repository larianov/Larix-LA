#include "i2c_decoder.hpp"
#include "signal_builder.hpp"
#include <gtest/gtest.h>

namespace {

constexpr uint8_t SDA = 0;
constexpr uint8_t SCL = 1;

// Bus master that drives SDA/SCL like a real I2C transaction.
// SDA only changes while SCL is low, except in START / STOP.
class I2CBus {
  public:
    I2CBus() : sig_(0xFF) { sig_.hold(4); } // idle: both lines high

    I2CBus &start() {
        sig_.set(SDA, 0).hold(2); // SDA falls while SCL high
        sig_.set(SCL, 0).hold(2);
        return *this;
    }
    I2CBus &bit(uint8_t b) {
        sig_.set(SDA, b).hold(2);
        sig_.set(SCL, 1).hold(2); // decoder samples on this rising edge
        sig_.set(SCL, 0).hold(2);
        return *this;
    }
    I2CBus &byte(uint8_t value) {
        for (int i = 7; i >= 0; i--)
            bit((value >> i) & 1);
        return *this;
    }
    I2CBus &ack() { return bit(0); }
    I2CBus &nack() { return bit(1); }
    I2CBus &repeated_start() {
        sig_.set(SDA, 1).hold(2);
        sig_.set(SCL, 1).hold(2);
        sig_.set(SDA, 0).hold(2); // SDA falls while SCL high
        sig_.set(SCL, 0).hold(2);
        return *this;
    }
    I2CBus &stop() {
        sig_.set(SDA, 0).hold(2);
        sig_.set(SCL, 1).hold(2);
        sig_.set(SDA, 1).hold(4); // SDA rises while SCL high
        return *this;
    }
    const std::vector<uint8_t> &samples() const { return sig_.samples(); }

  private:
    SignalBuilder sig_;
};

} // namespace

TEST(I2CDecoder, DecodesWriteTransaction) {
    I2CBus bus;
    bus.start().byte(0x50 << 1 | 0).ack().byte(0xA5).ack().stop();

    I2C_decoder dec(SDA, SCL);
    auto ev = texts(run_decoder(dec, bus.samples()), 0);

    std::vector<std::string> expected{"START", "ADDR: 0X50[WRITE]", "ACK",
                                      "DATA: A5", "ACK", "STOP"};
    EXPECT_EQ(ev, expected);
}

TEST(I2CDecoder, DecodesReadAddressAndNack) {
    I2CBus bus;
    bus.start().byte(0x3C << 1 | 1).ack().byte(0x00).nack().stop();

    I2C_decoder dec(SDA, SCL);
    auto ev = texts(run_decoder(dec, bus.samples()), 0);

    std::vector<std::string> expected{"START", "ADDR: 0X3C[READ]", "ACK",
                                      "DATA: 00", "NACK", "STOP"};
    EXPECT_EQ(ev, expected);
}

TEST(I2CDecoder, RepeatedStartExpectsAddressAgain) {
    I2CBus bus;
    bus.start().byte(0x50 << 1 | 0).ack().byte(0x10).ack();
    bus.repeated_start().byte(0x50 << 1 | 1).ack().byte(0x77).nack().stop();

    I2C_decoder dec(SDA, SCL);
    auto ev = texts(run_decoder(dec, bus.samples()), 0);

    std::vector<std::string> expected{
        "START",          "ADDR: 0X50[WRITE]", "ACK",
        "DATA: 10",       "ACK",               "REPEATED_START",
        "ADDR: 0X50[READ]", "ACK",             "DATA: 77",
        "NACK",           "STOP"};
    EXPECT_EQ(ev, expected);
}

TEST(I2CDecoder, IdleBusProducesNoEvents) {
    SignalBuilder sig(0xFF);
    sig.hold(100);
    I2C_decoder dec(SDA, SCL);
    EXPECT_TRUE(run_decoder(dec, sig.samples()).empty());
}

TEST(I2CDecoder, WorksOnNonZeroPins) {
    // same transaction, but SDA on pin 5 and SCL on pin 2
    SignalBuilder sig(0xFF);
    auto put = [&](uint8_t sda, uint8_t scl) {
        sig.set(5, sda).set(2, scl).hold(2);
    };
    put(1, 1);
    put(0, 1); // START
    put(0, 0);
    for (int i = 7; i >= 0; i--) {
        uint8_t b = ((0x21 << 1) >> i) & 1;
        put(b, 0);
        put(b, 1);
        put(b, 0);
    }
    I2C_decoder dec(5, 2);
    auto ev = texts(run_decoder(dec, sig.samples()), 0);
    std::vector<std::string> expected{"START", "ADDR: 0X21[WRITE]"};
    EXPECT_EQ(ev, expected);
}

TEST(I2CDecoder, TrackNamesAndPinRoles) {
    I2C_decoder dec(3, 4);
    EXPECT_EQ(dec.track_names(), std::vector<std::string>{"I2C"});
    EXPECT_EQ(dec.pin_roles(3), "I2C_SDA");
    EXPECT_EQ(dec.pin_roles(4), "I2C_SCL");
    EXPECT_EQ(dec.pin_roles(0), "");
}
