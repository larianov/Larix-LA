// Tcp transport against a real server on 127.0.0.1 inside the test process.
// No threads needed: the kernel finishes the TCP handshake from the listen
// backlog, so the Tcp constructor connects before we call accept().
#include "Tcp.hpp"
#include <array>
#include <chrono>
#include <gtest/gtest.h>
#include <memory>
#include <vector>

namespace {

class TcpTransport : public ::testing::Test {
  protected:
    asio::io_context io;
    asio::ip::tcp::acceptor acceptor{
        io, asio::ip::tcp::endpoint(asio::ip::make_address("127.0.0.1"), 0)};
    asio::ip::tcp::socket server{io}; // the "FPGA" side

    uint16_t port() const { return acceptor.local_endpoint().port(); }

    std::unique_ptr<Tcp> connect() {
        auto client = std::make_unique<Tcp>("127.0.0.1", port());
        acceptor.accept(server);
        return client;
    }

    std::vector<uint8_t> server_read(std::size_t n) {
        std::vector<uint8_t> buf(n);
        asio::read(server, asio::buffer(buf));
        return buf;
    }
};

} // namespace

TEST_F(TcpTransport, Connects) {
    EXPECT_NO_THROW(connect());
}

TEST_F(TcpTransport, ConnectionRefusedThrows) {
    auto free_port = port();
    acceptor.close(); // nobody listens on this port any more
    EXPECT_THROW(Tcp("127.0.0.1", free_port), std::runtime_error);
}

TEST_F(TcpTransport, InvalidAddressThrows) {
    EXPECT_ANY_THROW(Tcp("not.an.ip", port()));
}

TEST_F(TcpTransport, SendsBytes) {
    auto client = connect();
    std::vector<uint8_t> data{0x27, 0xC5, 0x4D, 0x00, 0xFF};

    EXPECT_EQ(client->SendNbytesWithTtimeout(data.size(), 1000, data),
              statustransport::SUCCSESS);
    EXPECT_EQ(server_read(data.size()), data);
}

TEST_F(TcpTransport, SendsOnlyFirstNBytes) {
    auto client = connect();
    std::vector<uint8_t> data{1, 2, 3, 4, 5, 6};
    std::vector<uint8_t> marker{0xAA};

    ASSERT_EQ(client->SendNbytesWithTtimeout(3, 1000, data),
              statustransport::SUCCSESS);
    ASSERT_EQ(client->SendNbytesWithTtimeout(1, 1000, marker),
              statustransport::SUCCSESS);
    // if more than 3 bytes went out, 4 would show up before the marker
    EXPECT_EQ(server_read(4), (std::vector<uint8_t>{1, 2, 3, 0xAA}));
}

TEST_F(TcpTransport, ReceivesBytes) {
    auto client = connect();
    std::vector<uint8_t> sent{0x72, 0x01, 0x67, 0x00, 0x10};
    asio::write(server, asio::buffer(sent));

    std::vector<uint8_t> got(sent.size());
    EXPECT_EQ(client->RecieveNbytesWithTtimeout(got.size(), 1000, got),
              statustransport::SUCCSESS);
    EXPECT_EQ(got, sent);
}

TEST_F(TcpTransport, ReceivesOnlyNBytesAndKeepsTheRest) {
    auto client = connect();
    std::vector<uint8_t> sent{10, 20, 30, 40};
    asio::write(server, asio::buffer(sent));

    std::array<uint8_t, 4> buf{};
    ASSERT_EQ(client->RecieveNbytesWithTtimeout(1, 1000, buf),
              statustransport::SUCCSESS);
    EXPECT_EQ(buf[0], 10);
    EXPECT_EQ(buf[1], 0) << "only 1 byte must be written into the buffer";

    ASSERT_EQ(client->RecieveNbytesWithTtimeout(3, 1000, buf),
              statustransport::SUCCSESS);
    EXPECT_EQ((std::array<uint8_t, 3>{buf[0], buf[1], buf[2]}),
              (std::array<uint8_t, 3>{20, 30, 40}));
}

TEST_F(TcpTransport, ReceiveTimesOutWhenNothingArrives) {
    auto client = connect();
    std::array<uint8_t, 1> buf{};

    auto t0 = std::chrono::steady_clock::now();
    EXPECT_EQ(client->RecieveNbytesWithTtimeout(1, 100, buf),
              statustransport::TIMEOUT);
    auto took = std::chrono::steady_clock::now() - t0;
    EXPECT_GE(took, std::chrono::milliseconds(90));
    EXPECT_LT(took, std::chrono::seconds(2));
}

TEST_F(TcpTransport, PartialDataIsATimeout) {
    auto client = connect();
    std::vector<uint8_t> sent{1, 2};
    asio::write(server, asio::buffer(sent));

    std::array<uint8_t, 5> buf{};
    EXPECT_EQ(client->RecieveNbytesWithTtimeout(5, 100, buf),
              statustransport::TIMEOUT);
}

TEST_F(TcpTransport, WorksAgainAfterTimeout) {
    auto client = connect();
    std::array<uint8_t, 1> buf{};
    ASSERT_EQ(client->RecieveNbytesWithTtimeout(1, 50, buf),
              statustransport::TIMEOUT);

    std::vector<uint8_t> sent{0x42};
    asio::write(server, asio::buffer(sent));
    EXPECT_EQ(client->RecieveNbytesWithTtimeout(1, 1000, buf),
              statustransport::SUCCSESS);
    EXPECT_EQ(buf[0], 0x42);
}

TEST_F(TcpTransport, PeerClosedIsAnError) {
    auto client = connect();
    server.close();

    std::array<uint8_t, 1> buf{};
    EXPECT_EQ(client->RecieveNbytesWithTtimeout(1, 1000, buf),
              statustransport::INVALID_PORT);
}

TEST_F(TcpTransport, UsableThroughBaseClass) {
    std::unique_ptr<Transport> t = connect();
    std::vector<uint8_t> data{0x77};
    EXPECT_EQ(t->SendNbytesWithTtimeout(1, 1000, data),
              statustransport::SUCCSESS);
    EXPECT_EQ(server_read(1), data);
}

// Tcp::fflush() is a no-op for now: it only must not break the connection.
TEST_F(TcpTransport, WorksAfterFlush) {
    auto client = connect();
    client->fflush();

    std::vector<uint8_t> out{0x27};
    EXPECT_EQ(client->SendNbytesWithTtimeout(1, 1000, out), statustransport::SUCCSESS);
    EXPECT_EQ(server_read(1), out);

    std::array<uint8_t, 1> in{0x72};
    asio::write(server, asio::buffer(in));
    std::array<uint8_t, 1> got{};
    EXPECT_EQ(client->RecieveNbytesWithTtimeout(1, 1000, got), statustransport::SUCCSESS);
    EXPECT_EQ(got, in);
}
