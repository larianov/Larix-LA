// Integration test: run fst_parse on a fake capture, read the produced
// .fst back with the FST reader from the same library and check it.
#include "fst_parser.hpp"
#include "i2c_decoder.hpp"
#include "signal_builder.hpp"
#include <filesystem>
#include <gtest/gtest.h>
#include <map>

namespace {

namespace fs = std::filesystem;

struct FstContent {
    signed char timescale{};
    uint64_t end_time{};
    std::map<std::string, fstHandle> vars;                  // name -> handle
    std::map<fstHandle, std::vector<std::pair<uint64_t, std::string>>> changes;
};

void on_change(void *user, uint64_t time, fstHandle h, const unsigned char *v) {
    static_cast<FstContent *>(user)->changes[h].emplace_back(
        time, reinterpret_cast<const char *>(v));
}

void on_change_varlen(void *user, uint64_t time, fstHandle h,
                      const unsigned char *v, uint32_t len) {
    static_cast<FstContent *>(user)->changes[h].emplace_back(
        time, std::string(reinterpret_cast<const char *>(v), len));
}

FstContent read_fst(const fs::path &file) {
    FstContent out;
    void *ctx = fstReaderOpen(file.c_str());
    if (!ctx)
        return out;
    out.timescale = fstReaderGetTimescale(ctx);
    out.end_time = fstReaderGetEndTime(ctx);
    fstReaderIterateHierRewind(ctx);
    while (fstHier *h = fstReaderIterateHier(ctx)) {
        if (h->htyp == FST_HT_VAR)
            out.vars[std::string(h->u.var.name, h->u.var.name_length)] =
                h->u.var.handle;
    }
    fstReaderSetFacProcessMaskAll(ctx);
    fstReaderIterBlocks2(ctx, on_change, on_change_varlen, &out, nullptr);
    fstReaderClose(ctx);
    return out;
}

class FstParser : public ::testing::Test {
  protected:
    fs::path file = fs::path(::testing::TempDir()) /
                    (std::string(::testing::UnitTest::GetInstance()
                                     ->current_test_info()
                                     ->name()) +
                     ".fst");
    void TearDown() override { fs::remove(file); }
};

} // namespace

TEST_F(FstParser, WritesWiresAndDecodedTrack) {
    // I2C START + address 0x50 write on pin 0 (SDA) / 1 (SCL)
    SignalBuilder sig(0xFF);
    auto put = [&](uint8_t sda, uint8_t scl) { sig.set(0, sda).set(1, scl).hold(); };
    put(1, 1);
    put(0, 1);
    put(0, 0);
    for (int i = 7; i >= 0; i--) {
        uint8_t b = ((0x50 << 1) >> i) & 1;
        put(b, 0);
        put(b, 1);
        put(b, 0);
    }

    std::vector<std::unique_ptr<Decoder>> decoders;
    decoders.push_back(std::make_unique<I2C_decoder>(0, 1));
    std::vector<std::string> namings{"bus"};
    std::vector<uint8_t> chans{28, 29, 30};
    const uint64_t freq = 1'000'000; // 1 sample = 1 us = 1e9 fs

    fst_parse(sig.samples(), freq, file.string(), decoders, namings, chans);
    ASSERT_TRUE(fs::exists(file));

    auto fst = read_fst(file);
    EXPECT_EQ(fst.timescale, -15);
    EXPECT_EQ(fst.end_time, (sig.samples().size() - 1) * 1'000'000'000ULL);

    // one wire per channel, named after the real channel and the decoder role
    ASSERT_TRUE(fst.vars.contains("wire28 I2C_SDA"));
    ASSERT_TRUE(fst.vars.contains("wire29 I2C_SCL"));
    ASSERT_TRUE(fst.vars.contains("wire30"));
    ASSERT_TRUE(fst.vars.contains("bus.I2C"));
    EXPECT_EQ(fst.vars.size(), 4u);

    // SCL toggles: first value 1, then 0 at sample 2
    auto &scl = fst.changes[fst.vars["wire29 I2C_SCL"]];
    ASSERT_GE(scl.size(), 2u);
    EXPECT_EQ(scl[0], (std::pair<uint64_t, std::string>{0, "1"}));
    EXPECT_EQ(scl[1], (std::pair<uint64_t, std::string>{2'000'000'000ULL, "0"}));

    // channel 30 is not part of the I2C pins but still high all the time
    auto &unused = fst.changes[fst.vars["wire30"]];
    ASSERT_EQ(unused.size(), 1u);
    EXPECT_EQ(unused[0].second, "1");

    std::vector<std::string> decoded;
    for (auto &[t, s] : fst.changes[fst.vars["bus.I2C"]])
        decoded.push_back(s);
    EXPECT_EQ(decoded, (std::vector<std::string>{"START", "ADDR: 0X50[WRITE]"}));
    // START is detected on sample 1
    EXPECT_EQ(fst.changes[fst.vars["bus.I2C"]][0].first, 1'000'000'000ULL);
}

TEST_F(FstParser, TwoTrackDecoderGetsTwoStringVars) {
    struct Fake : Decoder {
        void update(uint8_t byte, std::vector<Event> &ev) override {
            if (byte == 1)
                ev.push_back({1, "second"});
        }
        std::vector<std::string> track_names() override { return {"A", "B"}; }
        std::string pin_roles(uint8_t) override { return ""; }
    };
    std::vector<std::unique_ptr<Decoder>> decoders;
    decoders.push_back(std::make_unique<Fake>());
    std::vector<std::string> namings{"fake"};
    std::vector<uint8_t> chans{0};
    std::vector<uint8_t> samples{0, 1, 0};

    fst_parse(samples, 1000, file.string(), decoders, namings, chans);
    auto fst = read_fst(file);

    ASSERT_TRUE(fst.vars.contains("fake.A"));
    ASSERT_TRUE(fst.vars.contains("fake.B"));
    EXPECT_TRUE(fst.changes[fst.vars["fake.A"]].empty());
    ASSERT_EQ(fst.changes[fst.vars["fake.B"]].size(), 1u);
    EXPECT_EQ(fst.changes[fst.vars["fake.B"]][0].second, "second");
}
