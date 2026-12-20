#pragma once
#include <cstdint>
#include <span>
enum class statustransport { SUCCSESS, TIMEOUT, INVALID_PORT };
class Transport {
  public:
    virtual statustransport
    SendNbytesWithTtimeout(uint32_t N_Bytes, uint64_t Ttimeout,
                           const std::span<uint8_t> bytes) = 0;
    virtual statustransport
    RecieveNbytesWithTtimeout(uint64_t N_bytes, uint64_t Ttimeout,
                              std::span<uint8_t> bytes) = 0;
    virtual void fflush() = 0;
    virtual ~Transport() = default;
};
