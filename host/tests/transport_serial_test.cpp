// Serial transport against a pseudo-terminal (pty): the kernel gives a pair
// of connected ends. Serial opens the "slave" end like a real /dev/ttyUSB0,
// the test plays the FPGA on the "master" end.
#include "Serial.hpp"
#include <array>
#include <chrono>
#include <cstdlib>
#include <fcntl.h>
#include <gtest/gtest.h>
#include <memory>
#include <poll.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

class SerialTransport : public ::testing::Test {
  protected:
    void SetUp() override {
        master = posix_openpt(O_RDWR | O_NOCTTY);
        ASSERT_GE(master, 0) << "no pseudo-terminals on this machine";
        ASSERT_EQ(grantpt(master), 0);
        ASSERT_EQ(unlockpt(master), 0);
        slave_path = ptsname(master);
    }
    void TearDown() override {
        if (master >= 0)
            close(master);
    }

    std::unique_ptr<Serial> open() {
        return std::make_unique<Serial>(slave_path, 3'000'000);
    }

    void master_write(const std::vector<uint8_t> &data) {
        ASSERT_EQ(write(master, data.data(), data.size()),
                  static_cast<ssize_t>(data.size()));
    }

    // reads exactly n bytes from the master end, gives up after 1 s
    std::vector<uint8_t> master_read(std::size_t n) {
        std::vector<uint8_t> out;
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        while (out.size() < n && std::chrono::steady_clock::now() < deadline) {
            pollfd p{master, POLLIN, 0};
            if (poll(&p, 1, 50) <= 0)
                continue;
            uint8_t buf[256];
            auto r = read(master, buf, std::min(sizeof(buf), n - out.size()));
            if (r > 0)
                out.insert(out.end(), buf, buf + r);
        }
        return out;
    }

    int master{-1};
    std::string slave_path;
};

} // namespace

TEST_F(SerialTransport, Opens) {
    EXPECT_NO_THROW(open());
}

TEST_F(SerialTransport, MissingPortThrows) {
    EXPECT_ANY_THROW(Serial("/dev/definitely_not_a_port", 115200));
}

TEST_F(SerialTransport, SendsBytes) {
    auto s = open();
    std::vector<uint8_t> data{0x27, 0xC5, 0x0A, 0x0D, 0x00, 0xFF};

    EXPECT_EQ(s->SendNbytesWithTtimeout(data.size(), 1000, data),
              statustransport::SUCCSESS);
    EXPECT_EQ(master_read(data.size()), data)
        << "bytes must pass unchanged (raw mode, no CR/LF translation)";
}

TEST_F(SerialTransport, SendsOnlyFirstNBytes) {
    auto s = open();
    std::vector<uint8_t> data{1, 2, 3, 4, 5, 6};
    std::vector<uint8_t> marker{0xAA};

    ASSERT_EQ(s->SendNbytesWithTtimeout(3, 1000, data),
              statustransport::SUCCSESS);
    ASSERT_EQ(s->SendNbytesWithTtimeout(1, 1000, marker),
              statustransport::SUCCSESS);
    EXPECT_EQ(master_read(4), (std::vector<uint8_t>{1, 2, 3, 0xAA}));
}

TEST_F(SerialTransport, ReceivesBytes) {
    auto s = open();
    std::vector<uint8_t> sent{0x72, 0x01, 0x0D, 0x0A, 0x03, 0x7F};
    master_write(sent);

    std::vector<uint8_t> got(sent.size());
    EXPECT_EQ(s->RecieveNbytesWithTtimeout(got.size(), 1000, got),
              statustransport::SUCCSESS);
    EXPECT_EQ(got, sent);
}

TEST_F(SerialTransport, ReceiveTimesOutWhenNothingArrives) {
    auto s = open();
    std::array<uint8_t, 1> buf{};

    auto t0 = std::chrono::steady_clock::now();
    EXPECT_EQ(s->RecieveNbytesWithTtimeout(1, 100, buf),
              statustransport::TIMEOUT);
    auto took = std::chrono::steady_clock::now() - t0;
    EXPECT_GE(took, std::chrono::milliseconds(90));
    EXPECT_LT(took, std::chrono::seconds(2));
}

TEST_F(SerialTransport, WorksAgainAfterTimeout) {
    auto s = open();
    std::array<uint8_t, 2> buf{};
    ASSERT_EQ(s->RecieveNbytesWithTtimeout(2, 50, buf),
              statustransport::TIMEOUT);

    master_write({0x10, 0x20});
    EXPECT_EQ(s->RecieveNbytesWithTtimeout(2, 1000, buf),
              statustransport::SUCCSESS);
    EXPECT_EQ(buf, (std::array<uint8_t, 2>{0x10, 0x20}));
}

TEST_F(SerialTransport, FlushDropsUnreadInput) {
    auto s = open();
    master_write({0xAA, 0xBB, 0xCC});
    std::this_thread::sleep_for(std::chrono::milliseconds(50)); // let it reach the slave

    s->fflush();

    std::array<uint8_t, 1> buf{};
    EXPECT_EQ(s->RecieveNbytesWithTtimeout(1, 100, buf), statustransport::TIMEOUT)
        << "stale bytes must not survive fflush()";
}

TEST_F(SerialTransport, FlushKeepsAlreadySentOutput) {
    auto s = open();
    std::vector<uint8_t> data{0x77, 0x27};
    ASSERT_EQ(s->SendNbytesWithTtimeout(data.size(), 1000, data),
              statustransport::SUCCSESS);

    s->fflush(); // drains output, flushes only input

    EXPECT_EQ(master_read(data.size()), data);
}

TEST_F(SerialTransport, WorksAfterFlush) {
    auto s = open();
    master_write({0x01});
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    s->fflush();

    master_write({0x72});
    std::array<uint8_t, 1> buf{};
    EXPECT_EQ(s->RecieveNbytesWithTtimeout(1, 1000, buf), statustransport::SUCCSESS);
    EXPECT_EQ(buf[0], 0x72);
}
