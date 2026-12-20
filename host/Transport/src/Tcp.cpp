#include "Tcp.hpp"
#include <cassert>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <system_error>
#include "asio.hpp"
Tcp::Tcp(std::string TCP_IP, uint32_t TCP_PORT) : sock_(io_), ep_(asio::ip::make_address(TCP_IP), TCP_PORT), TCP_PORT_(TCP_PORT), TCP_IP_(TCP_IP)
{
    bool done{};
    
    sock_.async_connect(ep_, [&](const asio::error_code &ec){
        done = true;
        ec_ = ec;
    });
    io_.restart();
    io_.run_for(std::chrono::milliseconds(3'000));
    if (!done) {
        sock_.cancel();
        io_.run();
        throw std::runtime_error("timeout of initializing tcp port");
    }
    else if (ec_) {
        throw std::runtime_error("tcp port was not initialized");
    }
    sock_.set_option(asio::ip::tcp::no_delay(true));
}

Tcp::~Tcp(){
    sock_.close(ec_);
    if (ec_) {
        std::cerr << ec_;
    }
}


statustransport Tcp::SendNbytesWithTtimeout(uint32_t N_Bytes, uint64_t Ttimeout, const std::span<uint8_t> bytes){
    assert(bytes.size() >= N_Bytes);
    bool done{};
    asio::async_write(sock_, asio::buffer(bytes.subspan(0, N_Bytes)), [&](const asio::error_code &ec, [[maybe_unused]] std::size_t N){
        done = true;
        ec_ = ec;
    });
    io_.restart();
    io_.run_for(std::chrono::milliseconds(Ttimeout));
    if (!done) {
        sock_.cancel();
        io_.run();
        return statustransport::TIMEOUT;
    }
    else if (!ec_) {
        return statustransport::SUCCSESS;
    }
    else {
        return statustransport::INVALID_PORT;
    }
}


statustransport Tcp::RecieveNbytesWithTtimeout(uint64_t N_bytes, uint64_t Ttimeout, std::span<uint8_t> bytes){
    assert(bytes.size() >= N_bytes);
    bool done{};
    asio::async_read(sock_, asio::buffer(bytes.subspan(0, N_bytes)), [&](const asio::error_code &ec, [[maybe_unused]] std::size_t N){
        done = true;
        ec_ = ec;
    });
    io_.restart();
    io_.run_for(std::chrono::milliseconds(Ttimeout));
    if (!done) {
        sock_.cancel();
        io_.run();
        return statustransport::TIMEOUT;
    }
    else if (!ec_) {
        return statustransport::SUCCSESS;
    }
    else {
        return statustransport::INVALID_PORT;
    }
}

void Tcp::fflush(){
    __asm volatile("nop");
}