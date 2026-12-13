#include "Tcp.hpp"
#include <chrono>
#include <exception>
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
    io_.run_for(std::chrono::milliseconds(3'000'000));
    if (!done) {
        throw new std::runtime_error("timeout of initializing tcp port");
    }
    else if (!ec_) {
        throw new std::runtime_error("tcp port was not initialized");
    }
}