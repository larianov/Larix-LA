#pragma once
#include "Transport.hpp"
#include <cstdint>
#include <string>
#include "asio.hpp"

class Tcp : public Transport{
public:
    Tcp(std::string TCP_IP, uint32_t TCP_PORT);
    statustransport SendNbytesWithTtimeout(uint32_t N_Bytes, uint64_t Ttimeout,
                           const std::span<uint8_t> bytes) override;
    statustransport RecieveNbytesWithTtimeout(uint64_t N_bytes, uint64_t Ttimeout,
                              std::span<uint8_t> bytes) override;
    void fflush()override;
    ~Tcp();
    
    Tcp(const Tcp&) = delete;
    Tcp& operator=(const Tcp&) = delete;
private:
    asio::io_context io_{};
    asio::error_code ec_;
    asio::ip::tcp::socket sock_;
    asio::ip::tcp::endpoint ep_;
    uint32_t TCP_PORT_;
    std::string TCP_IP_;
    
};