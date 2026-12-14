// Controller against a scripted fake transport: no hardware, no sockets.
// The test plays the FPGA: it queues the replies the device would send,
// runs the controller, then checks the exact bytes the controller sent.
#include "Controller.hpp"
#include "Transport.hpp"
#include "toml_config.hpp"
#include "zlib.h"
#include <cstdint>
#include <algorithm>
#include <deque>
#include <gtest/gtest.h>
#include <map>
#include <memory>
#include <stop_token>
#include <vector>

namespace {

using Bytes = std::vector<uint8_t>;

// Protocol bytes, copied from Controller.cpp / handshake.md.
constexpr uint8_t RESTART_FPGA = 0x77;
constexpr uint8_t MAGIC_NR = 0x27;
constexpr uint8_t MAGIC_ANSWER = 0x72;
constexpr uint8_t START_CONFIG = 0xC5;
constexpr uint8_t M10K = 0x4D;
constexpr uint8_t DDR3 = 0x44;
constexpr uint8_t STREAM = 0x53;
constexpr uint8_t ACK = 0x01;
constexpr uint8_t NACK = 0x02;
constexpr uint8_t TRIGGER = 0x54;
constexpr uint8_t COMMAND = 0x43;
constexpr uint8_t EDGE = 0x45;
constexpr uint8_t RISING = 0x52;
constexpr uint8_t FALLING = 0x4C;
constexpr uint8_t FREQUENCY = 0x46;
constexpr uint8_t SAMPLES = 0x4E;
constexpr uint8_t STARTING_CHANNEL = 0x41;
constexpr uint8_t END_CONFIG = 0x5C;
constexpr uint8_t START_SAMPLING = 0xFF;
constexpr uint8_t FPGA_WAITING_EDGE = 0x57;
constexpr uint8_t FPGA_RUNNING = 0x75;
constexpr uint8_t CHECK_DATA = 0x84;
constexpr uint8_t TAKE_DATA = 0x48;
constexpr uint8_t FPGA_DATA_READY = 0x67;
constexpr uint8_t ACCEPT_DATA = 0x10;
constexpr uint8_t CRC_RECHECK = 0x13;
constexpr uint8_t STREAM_PAUSE = 0x55;
constexpr uint8_t STREAM_START = 0xFF;

Bytes le32(uint32_t v) {
    return {static_cast<uint8_t>(v), static_cast<uint8_t>(v >> 8),
            static_cast<uint8_t>(v >> 16), static_cast<uint8_t>(v >> 24)};
}

uint32_t crc_of(const Bytes &data) {
    return static_cast<uint32_t>(
        crc32(0L, data.data(), static_cast<uInt>(data.size())));
}

// One reply of the "device": either bytes (SUCCSESS) or a failure status.
struct Reply {
    statustransport status;
    Bytes bytes;
};

class FakeTransport : public Transport {
  public:
    // what the controller sent, one entry per Send call (failed ones too)
    std::vector<Bytes> sent;
    // what the controller will receive, one entry per Receive call;
    // an empty queue behaves like a silent device (TIMEOUT)
    std::deque<Reply> replies;
    // make the next N sends whose first byte is the key fail
    std::map<uint8_t, int> fail_sends;
    statustransport fail_status{statustransport::TIMEOUT};
    int flushes{};

    void reply(Bytes b) { replies.push_back({statustransport::SUCCSESS, std::move(b)}); }
    void reply_status(statustransport st) { replies.push_back({st, {}}); }

    statustransport SendNbytesWithTtimeout(uint32_t N_Bytes, uint64_t,
                                           const std::span<uint8_t> bytes) override {
        EXPECT_LE(N_Bytes, bytes.size());
        sent.emplace_back(bytes.begin(), bytes.begin() + N_Bytes);
        auto it = fail_sends.find(bytes[0]);
        if (it != fail_sends.end() && it->second > 0) {
            it->second--;
            return fail_status;
        }
        return statustransport::SUCCSESS;
    }

    statustransport RecieveNbytesWithTtimeout(uint64_t N_bytes, uint64_t,
                                              std::span<uint8_t> bytes) override {
        if (replies.empty())
            return statustransport::TIMEOUT;
        Reply r = std::move(replies.front());
        replies.pop_front();
        if (r.status != statustransport::SUCCSESS)
            return r.status;
        EXPECT_EQ(r.bytes.size(), N_bytes) << "reply size does not match the read";
        EXPECT_LE(N_bytes, bytes.size());
        std::copy_n(r.bytes.begin(), std::min<std::size_t>(r.bytes.size(), N_bytes),
                    bytes.begin());
        return statustransport::SUCCSESS;
    }

    void fflush() override { flushes++; }
};

class ControllerTest : public ::testing::Test {
  protected:
    user_config conf{};
    FakeTransport *fake{}; // owned by the controller
    std::unique_ptr<Controller> ctl;
    Bytes data;

    void SetUp() override {
        conf.capture_t.mode_t = m10k;
        conf.capture_t.sampling_freq_ = 0x12345678;
        conf.capture_t.samples_ = 8;
        conf.capture_t.starting_channel = 3;
        conf.trig_t.type_t = command;
        conf.trig_t.edge_t = rising;
        conf.trig_t.channel = 0;
    }

    void make() {
        auto t = std::make_unique<FakeTransport>();
        fake = t.get();
        ctl = std::make_unique<Controller>(conf, std::move(t));
        data.assign(conf.capture_t.samples_, 0);
    }

    STATUS_CONTROLLER run() {
        std::stop_source src;
        return ctl->RunSampling(src.get_token(), data);
    }

    // --- device scripts for each phase -------------------------------------
    void script_handshake() { fake->reply({MAGIC_ANSWER}); }
    void script_config() {
        for (int i = 0; i < 6; i++) // mode, trigger, freq, samples, channel, end
            fake->reply({ACK});
    }
    void script_start() {
        fake->reply({ACK});
        fake->reply({conf.trig_t.type_t == command ? FPGA_RUNNING : FPGA_WAITING_EDGE});
    }
    void script_ready() { fake->reply({ACK}); }
    void script_data(const Bytes &samples, uint32_t crc) {
        Bytes header{FPGA_DATA_READY};
        auto len = le32(static_cast<uint32_t>(samples.size()));
        header.insert(header.end(), len.begin(), len.end());
        fake->reply(header);
        fake->reply(samples);
        fake->reply(le32(crc));
    }
    void script_up_to_data() {
        script_handshake();
        script_config();
        script_start();
        script_ready();
    }

    // --- what the controller should send for each phase --------------------
    std::vector<Bytes> expected_handshake() { return {{RESTART_FPGA}, {MAGIC_NR}}; }
    std::vector<Bytes> expected_config(uint8_t mode_byte, Bytes trigger) {
        Bytes freq{FREQUENCY};
        auto f = le32(static_cast<uint32_t>(conf.capture_t.sampling_freq_));
        freq.insert(freq.end(), f.begin(), f.end());
        Bytes samples{SAMPLES};
        auto s = le32(conf.capture_t.samples_);
        samples.insert(samples.end(), s.begin(), s.end());
        return {{START_CONFIG},
                {mode_byte},
                {TRIGGER},
                trigger,
                freq,
                samples,
                {STARTING_CHANNEL, conf.capture_t.starting_channel},
                {END_CONFIG}};
    }

    static void append(std::vector<Bytes> &to, const std::vector<Bytes> &from) {
        to.insert(to.end(), from.begin(), from.end());
    }

    std::size_t count_sent(uint8_t first_byte) const {
        std::size_t n{};
        for (auto &b : fake->sent)
            if (!b.empty() && b[0] == first_byte)
                n++;
        return n;
    }
};

const Bytes SAMPLE_DATA{0xDE, 0xAD, 0xBE, 0xEF, 0x01, 0x02, 0x03, 0x04};

} // namespace

// ---------------------------------------------------------------------------
// Full capture
// ---------------------------------------------------------------------------

TEST_F(ControllerTest, M10kCommandCaptureSendsExactProtocol) {
    make();
    script_up_to_data();
    script_data(SAMPLE_DATA, crc_of(SAMPLE_DATA));

    ASSERT_EQ(run(), STATUS_CONTROLLER::SUCC);

    std::vector<Bytes> expected = expected_handshake();
    append(expected, expected_config(M10K, {COMMAND, 0x00, 0x00}));
    append(expected, {{START_SAMPLING}, {CHECK_DATA}, {TAKE_DATA}, {ACCEPT_DATA}});
    EXPECT_EQ(fake->sent, expected);
    EXPECT_EQ(data, SAMPLE_DATA);
    EXPECT_TRUE(fake->replies.empty()) << "controller did not read every reply";
}

TEST_F(ControllerTest, Ddr3EdgeTriggerSendsEdgeAndChannel) {
    conf.capture_t.mode_t = ddr3;
    conf.trig_t.type_t = edge;
    conf.trig_t.edge_t = falling;
    conf.trig_t.channel = 7;
    make();
    script_up_to_data(); // edge -> device answers FPGA_WAITING_EDGE
    script_data(SAMPLE_DATA, crc_of(SAMPLE_DATA));

    ASSERT_EQ(run(), STATUS_CONTROLLER::SUCC);

    auto cfg = expected_config(DDR3, {EDGE, FALLING, 7});
    std::vector<Bytes> got_cfg(fake->sent.begin() + 2, fake->sent.begin() + 2 + cfg.size());
    EXPECT_EQ(got_cfg, cfg);
}

TEST_F(ControllerTest, RisingEdgeByte) {
    conf.trig_t.type_t = edge;
    conf.trig_t.edge_t = rising;
    conf.trig_t.channel = 34;
    make();
    script_up_to_data();
    script_data(SAMPLE_DATA, crc_of(SAMPLE_DATA));

    ASSERT_EQ(run(), STATUS_CONTROLLER::SUCC);
    EXPECT_EQ(fake->sent[5], (Bytes{EDGE, RISING, 34}));
}

TEST_F(ControllerTest, FlushesBeforeHandshakeAndAfterSuccess) {
    make();
    script_up_to_data();
    script_data(SAMPLE_DATA, crc_of(SAMPLE_DATA));

    ASSERT_EQ(run(), STATUS_CONTROLLER::SUCC);
    EXPECT_EQ(fake->flushes, 2);
}

TEST_F(ControllerTest, SecondCaptureStartsWithHandshakeAgain) {
    make();
    script_up_to_data();
    script_data(SAMPLE_DATA, crc_of(SAMPLE_DATA));
    ASSERT_EQ(run(), STATUS_CONTROLLER::SUCC);

    fake->sent.clear();
    Bytes second{9, 8, 7, 6, 5, 4, 3, 2};
    script_up_to_data();
    script_data(second, crc_of(second));
    ASSERT_EQ(run(), STATUS_CONTROLLER::SUCC);

    ASSERT_GE(fake->sent.size(), 2u);
    EXPECT_EQ(fake->sent[0], Bytes{RESTART_FPGA});
    EXPECT_EQ(data, second);
}

// ---------------------------------------------------------------------------
// Handshake
// ---------------------------------------------------------------------------

TEST_F(ControllerTest, HandshakeRetriesReadAfterWrongByte) {
    make();
    fake->reply({0x00}); // garbage first, then the right answer
    script_handshake();
    script_config();
    script_start();
    script_ready();
    script_data(SAMPLE_DATA, crc_of(SAMPLE_DATA));

    EXPECT_EQ(run(), STATUS_CONTROLLER::SUCC);
    EXPECT_EQ(count_sent(MAGIC_NR), 1u) << "a retry of the read must not resend";
}

TEST_F(ControllerTest, SilentDeviceTimesOutAfterAllStartAttempts) {
    make(); // no replies at all

    EXPECT_EQ(run(), STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_TIMEOUT);
    EXPECT_EQ(count_sent(RESTART_FPGA), 5u);
    EXPECT_EQ(count_sent(MAGIC_NR), 5u);
    EXPECT_EQ(count_sent(START_CONFIG), 0u);
}

TEST_F(ControllerTest, WrongMagicAnswerEveryTime) {
    make();
    for (int i = 0; i < 5 * 3; i++)
        fake->reply({0x00});

    EXPECT_EQ(run(), STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_DATA_CHECKING);
    EXPECT_EQ(count_sent(START_CONFIG), 0u);
}

TEST_F(ControllerTest, InvalidPortIsDeafDevice) {
    make();
    fake->fail_status = statustransport::INVALID_PORT;
    fake->fail_sends[RESTART_FPGA] = 1000;

    EXPECT_EQ(run(), STATUS_CONTROLLER::DEAF_DEVICE);
    EXPECT_EQ(count_sent(MAGIC_NR), 0u);
}

TEST_F(ControllerTest, SendRetriesThenSucceeds) {
    make();
    fake->fail_sends[MAGIC_NR] = 2; // 3 attempts per op -> third one passes
    script_up_to_data();
    script_data(SAMPLE_DATA, crc_of(SAMPLE_DATA));

    EXPECT_EQ(run(), STATUS_CONTROLLER::SUCC);
    EXPECT_EQ(count_sent(MAGIC_NR), 3u);
}

// ---------------------------------------------------------------------------
// Config / start
// ---------------------------------------------------------------------------

TEST_F(ControllerTest, NackOnConfigIsConfigRejecting) {
    make();
    script_handshake();
    fake->reply({ACK});  // mode
    fake->reply({NACK}); // trigger rejected
    fake->reply({NACK});
    fake->reply({NACK});

    EXPECT_EQ(run(), STATUS_CONTROLLER::CONFIG_REJECTING);
    EXPECT_EQ(count_sent(FREQUENCY), 0u);
}

TEST_F(ControllerTest, NoRunningStatusIsStartFailure) {
    make();
    script_handshake();
    script_config();
    fake->reply({ACK}); // START_SAMPLING acked, then the device goes silent

    EXPECT_EQ(run(), STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_STARTING);
    EXPECT_EQ(count_sent(CHECK_DATA), 0u);
}

TEST_F(ControllerTest, CommandTriggerRejectsWaitingEdgeStatus) {
    make();
    script_handshake();
    script_config();
    fake->reply({ACK});
    for (int i = 0; i < 3; i++)
        fake->reply({FPGA_WAITING_EDGE}); // wrong one for a command trigger

    EXPECT_EQ(run(), STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_STARTING);
}

// ---------------------------------------------------------------------------
// Waiting for the result
// ---------------------------------------------------------------------------

TEST_F(ControllerTest, NackMeansNotReadyAndPollsAgain) {
    make();
    script_handshake();
    script_config();
    script_start();
    fake->reply({NACK});
    fake->reply({NACK});
    script_ready();
    script_data(SAMPLE_DATA, crc_of(SAMPLE_DATA));

    EXPECT_EQ(run(), STATUS_CONTROLLER::SUCC);
    EXPECT_EQ(count_sent(CHECK_DATA), 3u);
}

TEST_F(ControllerTest, DeviceNeverAnswersCheckData) {
    make();
    script_handshake();
    script_config();
    script_start();

    EXPECT_EQ(run(), STATUS_CONTROLLER::INFINITY_WAITING);
    EXPECT_EQ(count_sent(CHECK_DATA), 10u);
    EXPECT_EQ(count_sent(TAKE_DATA), 0u);
}

// ---------------------------------------------------------------------------
// Data transfer
// ---------------------------------------------------------------------------

TEST_F(ControllerTest, WrongDataReadyByte) {
    make();
    script_up_to_data();
    fake->reply({0x00, 8, 0, 0, 0});

    EXPECT_EQ(run(), STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_DATA_CHECKING);
}

TEST_F(ControllerTest, WrongLengthIsRejected) {
    make();
    script_up_to_data();
    fake->reply({FPGA_DATA_READY, 7, 0, 0, 0}); // config says 8

    EXPECT_EQ(run(), STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_DATA_CHECKING);
    EXPECT_EQ(count_sent(ACCEPT_DATA), 0u);
}

TEST_F(ControllerTest, LengthUsesAllFourBytes) {
    conf.capture_t.samples_ = 0x00010203;
    make();
    script_up_to_data();
    fake->reply({FPGA_DATA_READY, 0x03, 0x02, 0x01, 0x00});
    Bytes big(conf.capture_t.samples_, 0xAB);
    fake->reply(big);
    fake->reply(le32(crc_of(big)));

    EXPECT_EQ(run(), STATUS_CONTROLLER::SUCC);
    EXPECT_EQ(data, big);
}

TEST_F(ControllerTest, BadCrcThenGoodRecheck) {
    make();
    script_up_to_data();
    script_data(SAMPLE_DATA, crc_of(SAMPLE_DATA) ^ 1);
    fake->reply(le32(crc_of(SAMPLE_DATA)));

    EXPECT_EQ(run(), STATUS_CONTROLLER::SUCC);
    EXPECT_EQ(count_sent(CRC_RECHECK), 1u);
    EXPECT_EQ(count_sent(ACCEPT_DATA), 1u);
}

TEST_F(ControllerTest, BadCrcTwiceIsCrcError) {
    make();
    script_up_to_data();
    script_data(SAMPLE_DATA, crc_of(SAMPLE_DATA) ^ 1);
    fake->reply(le32(crc_of(SAMPLE_DATA) ^ 2));

    EXPECT_EQ(run(), STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_CRC);
    EXPECT_EQ(count_sent(ACCEPT_DATA), 0u);
}

TEST_F(ControllerTest, CrcOfHighBytesWithTopBitSet) {
    make();
    Bytes d{0xFF, 0xFF, 0xFF, 0xFF, 0x80, 0x80, 0x80, 0x80};
    script_up_to_data();
    script_data(d, crc_of(d));

    EXPECT_EQ(run(), STATUS_CONTROLLER::SUCC);
    EXPECT_EQ(count_sent(CRC_RECHECK), 0u);
}

TEST_F(ControllerTest, AcceptDataNeverGoesThrough) {
    make();
    script_up_to_data();
    script_data(SAMPLE_DATA, crc_of(SAMPLE_DATA));
    fake->fail_sends[ACCEPT_DATA] = 1000;

    EXPECT_EQ(run(), STATUS_CONTROLLER::INFINITY_WAITING);
}

TEST_F(ControllerTest, AcceptDataGoesThroughOnLaterRetry) {
    make();
    script_up_to_data();
    script_data(SAMPLE_DATA, crc_of(SAMPLE_DATA));
    fake->fail_sends[ACCEPT_DATA] = 4; // 3 inside checking_data + 1 more

    EXPECT_EQ(run(), STATUS_CONTROLLER::SUCC);
    EXPECT_EQ(data, SAMPLE_DATA);
}

// ---------------------------------------------------------------------------
// Cancel / reset
// ---------------------------------------------------------------------------

TEST_F(ControllerTest, StopRequestedBeforeRunCancels) {
    make();
    std::stop_source src;
    src.request_stop();

    EXPECT_EQ(ctl->RunSampling(src.get_token(), data), STATUS_CONTROLLER::CANCELED);
    EXPECT_TRUE(fake->sent.empty());
    EXPECT_EQ(fake->flushes, 1);
}

TEST_F(ControllerTest, ResetAfterErrorRestartsFromHandshake) {
    make();
    script_handshake();
    for (int i = 0; i < 3; i++)
        fake->reply({NACK});
    ASSERT_EQ(run(), STATUS_CONTROLLER::CONFIG_REJECTING);

    ctl->reset();
    fake->sent.clear();
    script_up_to_data();
    script_data(SAMPLE_DATA, crc_of(SAMPLE_DATA));

    EXPECT_EQ(run(), STATUS_CONTROLLER::SUCC);
    EXPECT_EQ(fake->sent[0], Bytes{RESTART_FPGA});
}

// ---------------------------------------------------------------------------
// Stream mode
// ---------------------------------------------------------------------------

TEST_F(ControllerTest, StreamSetupReturnsAfterStart) {
    conf.capture_t.mode_t = stream;
    make();
    script_handshake();
    script_config();
    script_start();

    EXPECT_EQ(run(), STATUS_CONTROLLER::SUCC);
    EXPECT_EQ(fake->sent[3], Bytes{STREAM});
    EXPECT_EQ(fake->sent.back(), Bytes{START_SAMPLING});
    EXPECT_EQ(count_sent(CHECK_DATA), 0u) << "stream data never crosses the host link";
}

TEST_F(ControllerTest, StreamPauseAndResume) {
    conf.capture_t.mode_t = stream;
    make();
    script_handshake();
    script_config();
    script_start();
    ASSERT_EQ(run(), STATUS_CONTROLLER::SUCC);

    fake->sent.clear();
    fake->reply({ACK});
    EXPECT_EQ(ctl->stop_stream(), STATUS_CONTROLLER::SUCC);
    fake->reply({ACK});
    EXPECT_EQ(ctl->run_stream(), STATUS_CONTROLLER::SUCC);
    EXPECT_EQ(fake->sent, (std::vector<Bytes>{{STREAM_PAUSE}, {STREAM_START}}));
}

TEST_F(ControllerTest, StreamCommandWithoutAckTimesOut) {
    conf.capture_t.mode_t = stream;
    make();
    script_handshake();
    script_config();
    script_start();
    ASSERT_EQ(run(), STATUS_CONTROLLER::SUCC);

    EXPECT_EQ(ctl->stop_stream(), STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_TIMEOUT);
}

TEST_F(ControllerTest, StreamCommandsNeedAStartedStream) {
    make();
    EXPECT_EQ(ctl->run_stream(), STATUS_CONTROLLER::DEAF_DEVICE);
    EXPECT_EQ(ctl->stop_stream(), STATUS_CONTROLLER::DEAF_DEVICE);
    EXPECT_TRUE(fake->sent.empty());
}

TEST_F(ControllerTest, ResetStopsStreamMode) {
    conf.capture_t.mode_t = stream;
    make();
    script_handshake();
    script_config();
    script_start();
    ASSERT_EQ(run(), STATUS_CONTROLLER::SUCC);

    ctl->reset();
    EXPECT_EQ(ctl->run_stream(), STATUS_CONTROLLER::DEAF_DEVICE);
}

// ---------------------------------------------------------------------------
// StatusToString
// ---------------------------------------------------------------------------

TEST(ControllerStatus, EveryStatusHasAName) {
    for (auto st : {STATUS_CONTROLLER::IMP_ST, STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_CRC,
                    STATUS_CONTROLLER::DEAF_DEVICE, STATUS_CONTROLLER::CONFIG_REJECTING,
                    STATUS_CONTROLLER::INFINITY_WAITING, STATUS_CONTROLLER::WAITING,
                    STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_TIMEOUT,
                    STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_STARTING,
                    STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_DATA_CHECKING,
                    STATUS_CONTROLLER::CANCELED, STATUS_CONTROLLER::SUCC}) {
        EXPECT_FALSE(Controller::StatusToString(st).empty());
        EXPECT_NE(Controller::StatusToString(st), "unknown status");
    }
    EXPECT_EQ(Controller::StatusToString(STATUS_CONTROLLER::SUCC), "success");
}
