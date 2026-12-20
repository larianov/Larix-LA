#pragma once
#include "Transport.hpp"
#include <cstdint>
#include <string>
#include "asio.hpp"
class Serial : public Transport{
public:
    Serial(std::string port, uint32_t baudrate);
    statustransport SendNbytesWithTtimeout(uint32_t N_Bytes, uint64_t Ttimeout,
                           const std::span<uint8_t> bytes) override;
    statustransport RecieveNbytesWithTtimeout(uint64_t N_bytes, uint64_t Ttimeout,
                              std::span<uint8_t> bytes) override;
    ~Serial();
    Serial(const Serial&) = delete;
    Serial& operator=(const Serial&) = delete;
    void fflush()override;

private:
    asio::io_context io_{};
    asio::error_code ec_;
    asio::serial_port serial;
    std::string port_;
    uint32_t baudrate_;
};