#include "spi_decoder.hpp"
#include "signal_builder.hpp"
#include <gtest/gtest.h>

namespace {

constexpr uint8_t CS = 0;
constexpr uint8_t MOSI = 1;
constexpr uint8_t MISO = 2;
constexpr uint8_t SCK = 3;

// SPI master for any of the 4 modes.
// mode 0,3 sample on the rising edge, mode 1,2 on the falling edge;
// mode 0,1 idle clock low, mode 2,3 idle clock high.
class SPIBus {
  public:
    explicit SPIBus(uint8_t mode)
        : idle_clk_(mode >= 2 ? 1 : 0),
          sample_level_((mode == 0 || mode == 3) ? 1 : 0), sig_(0) {
        sig_.set(CS, 1).set(SCK, idle_clk_).hold(4);
    }

    SPIBus &select() {
        sig_.set(CS, 0).hold(2);
        return *this;
    }
    SPIBus &deselect() {
        sig_.set(SCK, idle_clk_).hold(2);
        sig_.set(CS, 1).hold(4);
        return *this;
    }
    SPIBus &bit(uint8_t mosi, uint8_t miso) {
        sig_.set(MOSI, mosi).set(MISO, miso).set(SCK, !sample_level_).hold(2);
        sig_.set(SCK, sample_level_).hold(2); // sampling edge
        return *this;
    }
    // sends `bits` bits of both words, MSB or LSB first
    SPIBus &word(uint32_t mosi, uint32_t miso, uint8_t bits = 8,
                 bool msb_first = true) {
        for (uint8_t i = 0; i < bits; i++) {
            uint8_t idx = msb_first ? bits - 1 - i : i;
            bit((mosi >> idx) & 1, (miso >> idx) & 1);
        }
        return *this;
    }
    const std::vector<uint8_t> &samples() const { return sig_.samples(); }

  private:
    uint8_t idle_clk_;
    uint8_t sample_level_;
    SignalBuilder sig_;
};

} // namespace

class SPIDecoderModes : public ::testing::TestWithParam<uint8_t> {};

TEST_P(SPIDecoderModes, DecodesOneByteOnBothLines) {
    uint8_t mode = GetParam();
    SPIBus bus(mode);
    bus.select().word(0xA5, 0x3C).deselect();

    SPI_decoder dec(CS, MOSI, MISO, SCK, 8, mode, true);
    auto ev = run_decoder(dec, bus.samples());

    EXPECT_EQ(texts_with_prefix(ev, 0, "FIN DATA"),
              std::vector<std::string>{"FIN DATA: A5/0XA5"});
    EXPECT_EQ(texts_with_prefix(ev, 1, "FIN DATA"),
              std::vector<std::string>{"FIN DATA: 3C/0X3C"});
}

INSTANTIATE_TEST_SUITE_P(AllModes, SPIDecoderModes,
                         ::testing::Values(0, 1, 2, 3),
                         [](const auto &p) {
                             return "mode" + std::to_string(p.param);
                         });

TEST(SPIDecoder, ReportsEveryBitThenTheWord) {
    SPIBus bus(0);
    bus.select().word(0x81, 0x00).deselect();

    SPI_decoder dec(CS, MOSI, MISO, SCK, 8, 0, true);
    auto mosi = texts(run_decoder(dec, bus.samples()), 0);

    std::vector<std::string> expected{
        "CS_WAITING", "WAITING FOR A CLK", "BIT: 1", "BIT: 2",
        "BIT: 3",     "BIT: 4",            "BIT: 5", "BIT: 6",
        "BIT: 7",     "FIN DATA: 81/0X81", "CS_WAITING"};
    EXPECT_EQ(mosi, expected);
}

TEST(SPIDecoder, LsbFirst) {
    SPIBus bus(0);
    bus.select().word(0xA5, 0x01, 8, false).deselect();

    SPI_decoder dec(CS, MOSI, MISO, SCK, 8, 0, false);
    auto ev = run_decoder(dec, bus.samples());

    EXPECT_EQ(texts_with_prefix(ev, 0, "FIN DATA"),
              std::vector<std::string>{"FIN DATA: A5/0XA5"});
    EXPECT_EQ(texts_with_prefix(ev, 1, "FIN DATA"),
              std::vector<std::string>{"FIN DATA: 01/0X01"});
}

TEST(SPIDecoder, SeveralWordsInOneSelect) {
    SPIBus bus(0);
    bus.select().word(0x11, 0xEE).word(0x22, 0xDD).word(0x33, 0xCC).deselect();

    SPI_decoder dec(CS, MOSI, MISO, SCK, 8, 0, true);
    auto ev = run_decoder(dec, bus.samples());

    std::vector<std::string> mosi{"FIN DATA: 11/0X11", "FIN DATA: 22/0X22",
                                  "FIN DATA: 33/0X33"};
    std::vector<std::string> miso{"FIN DATA: EE/0XEE", "FIN DATA: DD/0XDD",
                                  "FIN DATA: CC/0XCC"};
    EXPECT_EQ(texts_with_prefix(ev, 0, "FIN DATA"), mosi);
    EXPECT_EQ(texts_with_prefix(ev, 1, "FIN DATA"), miso);
}

TEST(SPIDecoder, WideWords) {
    SPIBus bus(0);
    bus.select().word(0xABC, 0x123, 12).deselect();

    SPI_decoder dec(CS, MOSI, MISO, SCK, 12, 0, true);
    auto ev = run_decoder(dec, bus.samples());

    EXPECT_EQ(texts_with_prefix(ev, 0, "FIN DATA"),
              std::vector<std::string>{"FIN DATA: ABC/0XABC"});
    EXPECT_EQ(texts_with_prefix(ev, 1, "FIN DATA"),
              std::vector<std::string>{"FIN DATA: 123/0X123"});
}

TEST(SPIDecoder, EarlyChipSelectReleaseIsAnError) {
    SPIBus bus(0);
    bus.select().word(0x0F, 0x00, 4).deselect(); // only 4 of 8 bits

    SPI_decoder dec(CS, MOSI, MISO, SCK, 8, 0, true);
    auto ev = run_decoder(dec, bus.samples());

    EXPECT_EQ(texts_with_prefix(ev, 0, "ERROR"),
              std::vector<std::string>{"ERROR: by early cs: 15"});
    EXPECT_TRUE(texts_with_prefix(ev, 0, "FIN DATA").empty());
}

TEST(SPIDecoder, ClockIgnoredWhileNotSelected) {
    SPIBus bus(0);
    bus.word(0xFF, 0xFF); // clocking with CS high

    SPI_decoder dec(CS, MOSI, MISO, SCK, 8, 0, true);
    auto ev = run_decoder(dec, bus.samples());

    EXPECT_TRUE(texts_with_prefix(ev, 0, "BIT").empty());
    EXPECT_TRUE(texts_with_prefix(ev, 0, "FIN DATA").empty());
}

TEST(SPIDecoder, TrackNamesAndPinRoles) {
    SPI_decoder dec(CS, MOSI, MISO, SCK, 8, 0, true);
    EXPECT_EQ(dec.track_names(), (std::vector<std::string>{"MOSI", "MISO"}));
    EXPECT_EQ(dec.pin_roles(MOSI), "SPI_MOSI");
    EXPECT_EQ(dec.pin_roles(MISO), "SPI_MISO");
    EXPECT_EQ(dec.pin_roles(7), "");
}
