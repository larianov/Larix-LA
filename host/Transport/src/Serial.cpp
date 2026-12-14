#include "Serial.hpp"
#include <chrono>
#include <cstddef>
#include <iostream>
#include <string>
#include <utility>
using sp = asio::serial_port_base;

Serial::Serial(std::string port, uint32_t baudrate) : serial(io_),port_(port), baudrate_(baudrate){
    serial.open(port_);
    serial.set_option(sp::baud_rate(baudrate_));
    serial.set_option(sp::character_size(8));
    serial.set_option(sp::parity(sp::parity::none));
    serial.set_option(sp::stop_bits(sp::stop_bits::one));
    serial.set_option(sp::flow_control(sp::flow_control::none));
}

statustransport Serial::SendNbytesWithTtimeout(uint32_t N_Bytes, uint64_t Ttimeout, const std::span<uint8_t> bytes){
    assert(bytes.size() >= N_Bytes);
    bool done{};
    asio::async_write(serial, asio::buffer(bytes.subspan(0, N_Bytes)), [&](const asio::error_code &ec, [[maybe_unused]] std::size_t N){ 
        done = true;
        ec_ = ec;
    });
    io_.restart();
    io_.run_for(std::chrono::milliseconds(Ttimeout));
    if (!done) {
        serial.cancel();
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

statustransport Serial::RecieveNbytesWithTtimeout(uint64_t N_bytes, uint64_t Ttimeout, std::span<uint8_t> bytes){
    assert(bytes.size() >= N_bytes);
    bool done{};
    asio::async_read(serial, asio::buffer(bytes.subspan(0, N_bytes)), [&](const asio::error_code &ec, [[maybe_unused]] std::size_t N){
        done = true;
        ec_ = ec;
    });
    io_.restart();
    io_.run_for(std::chrono::milliseconds(Ttimeout));
    if (!done) {
        serial.cancel();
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

Serial::~Serial(){
    serial.close(ec_);
    if (ec_) {
        std::cerr << ec_;
    }
}

void Serial::fflush(){
    tcflush(serial.native_handle(), TCIOFLUSH); 
    tcdrain(serial.native_handle()); 
}