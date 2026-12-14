#pragma once
#include <cstdint>
#include <memory>
#include <span>
#include <stop_token>
#include <string_view>
#include <vector>
#include "Transport.hpp"
#include "toml_config.hpp"

enum class STATUS_CONTROLLER{
    IMP_ST,
    OUT_OF_ATTEMPTS_ON_CRC, 
    DEAF_DEVICE,
    CONFIG_REJECTING,
    INFINITY_WAITING,
    WAITING,
    OUT_OF_ATTEMPTS_ON_TIMEOUT,
    OUT_OF_ATTEMPTS_ON_STARTING,
    OUT_OF_ATTEMPTS_ON_DATA_CHECKING,
    CANCELED,
    SUCC
};


enum class CONTROLLER_STATES{
    START_SENDING,
    CONFIG_SENDING,
    STARTING_SAMPLING,
    WAITING_RESULT,
    CHECKING_DATA,
};

class Controller{
private:
    uint8_t static constexpr MAX_ATTEMPTS_STARTING{5};
    uint8_t static constexpr MAX_ATTEMPTS_PER_OP{3};
    uint8_t static constexpr MS_WAITING_OP{120};
    bool streaming{};
    
    uint8_t attempts{};
    const user_config &conf_;
    std::unique_ptr<Transport> trans_;
    CONTROLLER_STATES state_{};

    STATUS_CONTROLLER start_sending();
    STATUS_CONTROLLER config_sending();
    STATUS_CONTROLLER starting_sampling();
    STATUS_CONTROLLER checking_data(std::span<uint8_t> data_buff);
    STATUS_CONTROLLER waiting_result();
    STATUS_CONTROLLER send_N_bytes_with_N_attempts(uint8_t N_bytes, uint64_t Ttimeout, uint8_t MAX_ATTEMPTS);
    STATUS_CONTROLLER read_1_byte_with_N_attempts( uint8_t expected_val, uint64_t Ttimeout, uint8_t MAX_ATTEMPTS);
    std::vector<uint8_t> buff_for_sending = std::vector<uint8_t>(5);
public:
    void reset();
    Controller(const user_config &conf, std::unique_ptr<Transport> transport);
    STATUS_CONTROLLER RunSampling(std::stop_token s_t, std::span<uint8_t> Data_Arr);
    STATUS_CONTROLLER stop_stream();
    STATUS_CONTROLLER run_stream();
    static std::string_view StatusToString(STATUS_CONTROLLER st);
};

