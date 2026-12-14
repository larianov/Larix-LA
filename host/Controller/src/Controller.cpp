#include "Controller.hpp"
#include "Transport.hpp"
#include "toml_config.hpp"
#include "zlib.h"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <memory>
#include <span>
#include <stop_token>
#include <thread>

namespace {
constexpr uint8_t MAGIC_NR = 0x27;
constexpr uint8_t MAGIC_ANSWER = 0x72;
constexpr uint8_t START_CONFIG = 0xC5;
constexpr uint8_t M10K = 0x4D;
constexpr uint8_t DDR3 = 0x44;
constexpr uint8_t STREAM = 0X53;
constexpr uint8_t ACK = 0X01;
constexpr uint8_t TRIGGER = 0X54;
constexpr uint8_t COMMAND = 0X43;
constexpr uint8_t EDGE = 0X45;
constexpr uint8_t RISING = 0X52;
constexpr uint8_t FALLING = 0X4C;
constexpr uint8_t FREQUENCY = 0X46;
constexpr uint8_t SAMPLES = 0X4E;
constexpr uint8_t STARTING_CHANNEL = 0X41;
constexpr uint8_t END_CONFIG = 0X5C;
constexpr uint8_t START_SAMPLING = 0XFF;
constexpr uint8_t FPGA_WAITING_EDGE = 0X57;
constexpr uint8_t FPGA_RUNNING = 0X75;
constexpr uint8_t NACK = 0x02;

constexpr uint8_t FPGA_DATA_READY = 0X67;

constexpr uint8_t RESTART_FPGA = 0X77;
constexpr uint8_t CHECK_DATA = 0x84;

constexpr uint8_t TAKE_DATA = 0x48;
constexpr uint8_t ACCEPT_DATA = 0X10;

constexpr uint8_t STREAM_PAUSE = 0X55;
constexpr uint8_t STREAM_START = 0XFF;

constexpr uint8_t CRC_RECHECK = 0x13;

} // namespace

Controller::Controller(const user_config &conf,
                       std::unique_ptr<Transport> transport)
    : conf_(conf), trans_(std::move(transport)) {}

STATUS_CONTROLLER
Controller::send_N_bytes_with_N_attempts(uint8_t N_bytes, uint64_t Ttimeout,
                                         uint8_t MAX_ATTEMPTS) {
    uint8_t weak_attempts{};
    statustransport last_status{};
    while (weak_attempts < MAX_ATTEMPTS) {
        last_status = trans_.get()->SendNbytesWithTtimeout(
            N_bytes, Ttimeout + (Ttimeout * weak_attempts), buff_for_sending);
        if (last_status != statustransport::SUCCSESS) {
            weak_attempts++;
        } else {
            return STATUS_CONTROLLER::SUCC;
        }
    }
    if (last_status == statustransport::TIMEOUT) {
        return STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_TIMEOUT;
    } else if (last_status == statustransport::INVALID_PORT) {
        return STATUS_CONTROLLER::DEAF_DEVICE;
    } else {
        return STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_DATA_CHECKING;
    }
}

STATUS_CONTROLLER
Controller::read_1_byte_with_N_attempts(uint8_t expected_val, uint64_t Ttimeout,
                                        uint8_t MAX_ATTEMPTS) {
    uint8_t weak_attempts{};
    statustransport last_status{};

    while (weak_attempts < MAX_ATTEMPTS) {
        last_status = trans_.get()->RecieveNbytesWithTtimeout(
            1, Ttimeout + (Ttimeout * weak_attempts), buff_for_sending);
        if (last_status != statustransport::SUCCSESS ||
            buff_for_sending[0] != expected_val) {
            weak_attempts++;
        } else {
            return STATUS_CONTROLLER::SUCC;
        }
    }
    if (last_status == statustransport::TIMEOUT) {
        return STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_TIMEOUT;
    } else if (last_status == statustransport::INVALID_PORT) {
        return STATUS_CONTROLLER::DEAF_DEVICE;
    } else {
        return STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_DATA_CHECKING;
    }
}

STATUS_CONTROLLER Controller::start_sending() {
    STATUS_CONTROLLER last_status{STATUS_CONTROLLER::IMP_ST};
    while (attempts < MAX_ATTEMPTS_STARTING) {
        buff_for_sending[0] = RESTART_FPGA;
        last_status =
            send_N_bytes_with_N_attempts(1, MS_WAITING_OP, MAX_ATTEMPTS_PER_OP);
        if (last_status != STATUS_CONTROLLER::SUCC) {
            attempts++;
            continue;
        }
        buff_for_sending[0] = MAGIC_NR;
        last_status =
            send_N_bytes_with_N_attempts(1, MS_WAITING_OP, MAX_ATTEMPTS_PER_OP);
        if (last_status != STATUS_CONTROLLER::SUCC) {
            attempts++;
            continue;
        }
        last_status = read_1_byte_with_N_attempts(MAGIC_ANSWER, MS_WAITING_OP,
                                                  MAX_ATTEMPTS_PER_OP);
        if (last_status != STATUS_CONTROLLER::SUCC) {
            attempts++;
        } else {
            return STATUS_CONTROLLER::SUCC;
        }
    }
    return last_status;
}

STATUS_CONTROLLER Controller::config_sending() {
    STATUS_CONTROLLER last_status{STATUS_CONTROLLER::IMP_ST};
    buff_for_sending[0] = START_CONFIG;
    last_status =
        send_N_bytes_with_N_attempts(1, MS_WAITING_OP, MAX_ATTEMPTS_PER_OP);
    if (last_status != STATUS_CONTROLLER::SUCC) {
        return last_status;
    }
    if (conf_.capture_t.mode_t == m10k)
        buff_for_sending[0] = M10K;
    else if (conf_.capture_t.mode_t == ddr3)
        buff_for_sending[0] = DDR3;
    else
        buff_for_sending[0] = STREAM;
    last_status =
        send_N_bytes_with_N_attempts(1, MS_WAITING_OP, MAX_ATTEMPTS_PER_OP);
    if (last_status != STATUS_CONTROLLER::SUCC) {
        return last_status;
    }
    last_status =
        read_1_byte_with_N_attempts(ACK, MS_WAITING_OP, MAX_ATTEMPTS_PER_OP);
    if (last_status != STATUS_CONTROLLER::SUCC) {
        return last_status;
    }
    buff_for_sending[0] = TRIGGER;
    last_status =
        send_N_bytes_with_N_attempts(1, MS_WAITING_OP, MAX_ATTEMPTS_PER_OP);
    if (last_status != STATUS_CONTROLLER::SUCC) {
        return last_status;
    }

    if (conf_.trig_t.type_t == command) {
        buff_for_sending[0] = COMMAND;
        buff_for_sending[1] = 0x00;
        buff_for_sending[2] = 0x00;
    } else {
        buff_for_sending[0] = EDGE;
        if (conf_.trig_t.edge_t == rising)
            buff_for_sending[1] = RISING;
        else
            buff_for_sending[1] = FALLING;
        buff_for_sending[2] = conf_.trig_t.channel;
    }
    last_status =
        send_N_bytes_with_N_attempts(3, MS_WAITING_OP, MAX_ATTEMPTS_PER_OP);
    if (last_status != STATUS_CONTROLLER::SUCC) {
        return last_status;
    }
    last_status =
        read_1_byte_with_N_attempts(ACK, MS_WAITING_OP, MAX_ATTEMPTS_PER_OP);
    if (last_status != STATUS_CONTROLLER::SUCC) {
        return last_status;
    }

    buff_for_sending[0] = FREQUENCY;
    buff_for_sending[1] = conf_.capture_t.sampling_freq_;
    buff_for_sending[2] = conf_.capture_t.sampling_freq_ >> 8;
    buff_for_sending[3] = conf_.capture_t.sampling_freq_ >> 16;
    buff_for_sending[4] = conf_.capture_t.sampling_freq_ >> 24;

    last_status =
        send_N_bytes_with_N_attempts(5, MS_WAITING_OP, MAX_ATTEMPTS_PER_OP);
    if (last_status != STATUS_CONTROLLER::SUCC) {
        return last_status;
    }
    last_status =
        read_1_byte_with_N_attempts(ACK, MS_WAITING_OP, MAX_ATTEMPTS_PER_OP);
    if (last_status != STATUS_CONTROLLER::SUCC) {
        return last_status;
    }

    buff_for_sending[0] = SAMPLES;
    buff_for_sending[1] = conf_.capture_t.samples_;
    buff_for_sending[2] = conf_.capture_t.samples_ >> 8;
    buff_for_sending[3] = conf_.capture_t.samples_ >> 16;
    buff_for_sending[4] = conf_.capture_t.samples_ >> 24;
    last_status =
        send_N_bytes_with_N_attempts(5, MS_WAITING_OP, MAX_ATTEMPTS_PER_OP);
    if (last_status != STATUS_CONTROLLER::SUCC) {
        return last_status;
    }
    last_status =
        read_1_byte_with_N_attempts(ACK, MS_WAITING_OP, MAX_ATTEMPTS_PER_OP);
    if (last_status != STATUS_CONTROLLER::SUCC) {
        return last_status;
    }

    buff_for_sending[0] = STARTING_CHANNEL;
    buff_for_sending[1] = conf_.capture_t.starting_channel;
    last_status =
        send_N_bytes_with_N_attempts(2, MS_WAITING_OP, MAX_ATTEMPTS_PER_OP);
    if (last_status != STATUS_CONTROLLER::SUCC) {
        return last_status;
    }
    last_status =
        read_1_byte_with_N_attempts(ACK, MS_WAITING_OP, MAX_ATTEMPTS_PER_OP);
    if (last_status != STATUS_CONTROLLER::SUCC) {
        return last_status;
    }

    buff_for_sending[0] = END_CONFIG;
    last_status =
        send_N_bytes_with_N_attempts(1, MS_WAITING_OP, MAX_ATTEMPTS_PER_OP);
    if (last_status != STATUS_CONTROLLER::SUCC) {
        return last_status;
    }
    last_status =
        read_1_byte_with_N_attempts(ACK, MS_WAITING_OP, MAX_ATTEMPTS_PER_OP);
    if (last_status != STATUS_CONTROLLER::SUCC) {
        return last_status;
    } else {
        return STATUS_CONTROLLER::SUCC;
    }
}

STATUS_CONTROLLER Controller::starting_sampling() {
    STATUS_CONTROLLER last_status{STATUS_CONTROLLER::IMP_ST};
    buff_for_sending[0] = START_SAMPLING;
    last_status = send_N_bytes_with_N_attempts(1, 100, MAX_ATTEMPTS_PER_OP);
    if (last_status != STATUS_CONTROLLER::SUCC) {
        return last_status;
    }
    last_status =
        read_1_byte_with_N_attempts(ACK, MS_WAITING_OP, MAX_ATTEMPTS_PER_OP);
    if (last_status != STATUS_CONTROLLER::SUCC) {
        return last_status;
    }
    if (conf_.trig_t.type_t == command) {
        last_status =
            read_1_byte_with_N_attempts(FPGA_RUNNING, 100, MAX_ATTEMPTS_PER_OP);
    } else {
        last_status = read_1_byte_with_N_attempts(FPGA_WAITING_EDGE, 100,
                                                  MAX_ATTEMPTS_PER_OP);
    }
    if (last_status != STATUS_CONTROLLER::SUCC) {
        return last_status;
    } else {
        return STATUS_CONTROLLER::SUCC;
    }
}

STATUS_CONTROLLER Controller::waiting_result() {

    buff_for_sending[0] = CHECK_DATA;
    auto last_status =
        send_N_bytes_with_N_attempts(1, 100, MAX_ATTEMPTS_PER_OP);
    if (last_status != STATUS_CONTROLLER::SUCC) {
        return STATUS_CONTROLLER::INFINITY_WAITING;
    }
    if (trans_.get()->RecieveNbytesWithTtimeout(1, 100, buff_for_sending) ==
            statustransport::TIMEOUT ||
        (buff_for_sending[0] != ACK && buff_for_sending[0] != NACK)) {
        return STATUS_CONTROLLER::INFINITY_WAITING;
        ;
    }
    if (buff_for_sending[0] == ACK) {
        return STATUS_CONTROLLER::SUCC;
    } else {
        return STATUS_CONTROLLER::WAITING;
    }
}

STATUS_CONTROLLER Controller::checking_data(std::span<uint8_t> DataBuff) {
    buff_for_sending[0] = TAKE_DATA;
    auto last_status =
        send_N_bytes_with_N_attempts(1, 100, MAX_ATTEMPTS_PER_OP);
    if (last_status != STATUS_CONTROLLER::SUCC) {
        return last_status;
    }
    if (trans_.get()->RecieveNbytesWithTtimeout(5, 1000, buff_for_sending) !=
        statustransport::SUCCSESS) {
        return STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_TIMEOUT;
    }
    if (buff_for_sending[0] != FPGA_DATA_READY) {
        return STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_DATA_CHECKING;
    }
    uint32_t length{};
    for (uint8_t i{1}; i < 5; i++) {
        length |=
            static_cast<uint32_t>(buff_for_sending[i] << static_cast<uint8_t>(
                                      (static_cast<uint8_t>((i - 1)) * 8)));
    }
    if (length != conf_.capture_t.samples_) {
        return STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_DATA_CHECKING;
    }
    if (trans_.get()->RecieveNbytesWithTtimeout(conf_.capture_t.samples_,
                                                54'000'000, DataBuff) !=
        statustransport::SUCCSESS) {
        return STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_TIMEOUT;
    }
    uint32_t crc_check{};
    if (trans_.get()->RecieveNbytesWithTtimeout(4, 1000, buff_for_sending) !=
        statustransport::SUCCSESS) {
        return STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_TIMEOUT;
    }
    for (uint8_t i{}; i < 4; i++) {
        crc_check |= static_cast<uint32_t>(buff_for_sending[i]
                                           << (static_cast<uint8_t>((i) * 8)));
    }

    uint32_t crc = crc32(0L, reinterpret_cast<const Bytef *>(DataBuff.data()),
                         static_cast<uInt>(DataBuff.size()));
    if (crc != crc_check) {
        buff_for_sending[0] = CRC_RECHECK;
        if (send_N_bytes_with_N_attempts(1, 1000, 1) !=
            STATUS_CONTROLLER::SUCC) {
            return STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_TIMEOUT;
        }
        if (trans_.get()->RecieveNbytesWithTtimeout(
                4, 1000, buff_for_sending) != statustransport::SUCCSESS) {
            return STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_TIMEOUT;
        }
        crc_check = 0;
        for (uint8_t i{}; i < 4; i++) {
            crc_check |= static_cast<uint32_t>(
                buff_for_sending[i] << (static_cast<uint8_t>((i) * 8)));
        }
        if (crc != crc_check) {
            return STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_CRC;
        }
    }

    buff_for_sending[0] = ACCEPT_DATA;

    last_status = send_N_bytes_with_N_attempts(1, 100, MAX_ATTEMPTS_PER_OP);
    if (last_status != STATUS_CONTROLLER::SUCC) {
        return STATUS_CONTROLLER::INFINITY_WAITING;
    }
    return STATUS_CONTROLLER::SUCC;
}

void Controller::reset() {
    trans_.get()->fflush();
    streaming = false;
    state_ = CONTROLLER_STATES::START_SENDING;
}

STATUS_CONTROLLER Controller::RunSampling(std::stop_token s_t,
                                          std::span<uint8_t> Data_Arr) {
    assert(Data_Arr.size() == conf_.capture_t.samples_);
    while (true) {
        if (s_t.stop_requested()) {
            reset();
            return STATUS_CONTROLLER::CANCELED;
            ;
        }
        switch (state_) {
        case CONTROLLER_STATES::START_SENDING: {
            trans_.get()->fflush();
            attempts = 0;
            auto status = start_sending();
            if (status != STATUS_CONTROLLER::SUCC) {
                return status;
            } else {
                state_ = CONTROLLER_STATES::CONFIG_SENDING;
            }
            break;
        }
        case CONTROLLER_STATES::CONFIG_SENDING: {
            auto status = config_sending();
            if (status != STATUS_CONTROLLER::SUCC) {
                return STATUS_CONTROLLER::CONFIG_REJECTING;
            } else {
                state_ = CONTROLLER_STATES::STARTING_SAMPLING;
            }
            break;
        }
        case CONTROLLER_STATES::STARTING_SAMPLING: {
            auto status = starting_sampling();
            if (status != STATUS_CONTROLLER::SUCC) {
                return STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_STARTING;
            } else if (conf_.capture_t.mode_t == stream) {
                state_ = CONTROLLER_STATES::START_SENDING;
                streaming = true;
                return STATUS_CONTROLLER::SUCC;
            } else {
                state_ = CONTROLLER_STATES::WAITING_RESULT;
            }
            break;
        }
        case CONTROLLER_STATES::WAITING_RESULT: {
            attempts = 0;
            auto time_then = std::chrono::steady_clock::now();
            auto minimal_time = std::chrono::seconds{5};
            auto approx_time = std::chrono::seconds(
                static_cast<int>(conf_.capture_t.samples_ /
                                 (float)conf_.capture_t.sampling_freq_ * 4));
            auto comparing_time =
                approx_time < minimal_time ? minimal_time : approx_time;
            while (attempts < 10 &&
                   std::chrono::steady_clock::now() - time_then <
                       comparing_time) {
                auto status = waiting_result();
                if (status == STATUS_CONTROLLER::INFINITY_WAITING) {
                    attempts++;
                    continue;
                }
                if (status == STATUS_CONTROLLER::SUCC) {
                    state_ = CONTROLLER_STATES::CHECKING_DATA;
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds{100});
            }
            if (state_ == CONTROLLER_STATES::WAITING_RESULT) {
                return STATUS_CONTROLLER::INFINITY_WAITING;
            }
            break;
        }
        case CONTROLLER_STATES::CHECKING_DATA: {
            auto st = checking_data(Data_Arr);
            if (st != STATUS_CONTROLLER::SUCC &&
                st != STATUS_CONTROLLER::INFINITY_WAITING) {
                return st;
            } else if (st == STATUS_CONTROLLER::INFINITY_WAITING) {
                attempts = 0;
                while (attempts < MAX_ATTEMPTS_PER_OP) {
                    buff_for_sending[0] = ACCEPT_DATA;
                    st = send_N_bytes_with_N_attempts(1, 100,
                                                      MAX_ATTEMPTS_PER_OP);
                    if (st != STATUS_CONTROLLER::SUCC) {
                        attempts++;
                    } else {
                        reset();
                        return STATUS_CONTROLLER::SUCC;
                    }
                }
                return STATUS_CONTROLLER::INFINITY_WAITING;
            } else {
                reset();
                return STATUS_CONTROLLER::SUCC;
            }
            break;
        }
        }
    }
    return STATUS_CONTROLLER::IMP_ST;
}

STATUS_CONTROLLER Controller::stop_stream() {
    if (!streaming) {
        return STATUS_CONTROLLER::DEAF_DEVICE;
    }
    buff_for_sending[0] = STREAM_PAUSE;
    if (send_N_bytes_with_N_attempts(1, 100, 3) != STATUS_CONTROLLER::SUCC) {
        return STATUS_CONTROLLER::INFINITY_WAITING;
    }
    if (read_1_byte_with_N_attempts(ACK, 100, MAX_ATTEMPTS_PER_OP) !=
        STATUS_CONTROLLER::SUCC) {
        return STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_TIMEOUT;
    } else {
        return STATUS_CONTROLLER::SUCC;
    }
}
STATUS_CONTROLLER Controller::run_stream() {
    if (!streaming) {
        return STATUS_CONTROLLER::DEAF_DEVICE;
    }
    buff_for_sending[0] = STREAM_START;
    if (send_N_bytes_with_N_attempts(1, 100, 3) != STATUS_CONTROLLER::SUCC) {
        return STATUS_CONTROLLER::INFINITY_WAITING;
    }
    if (read_1_byte_with_N_attempts(ACK, 100, MAX_ATTEMPTS_PER_OP) !=
        STATUS_CONTROLLER::SUCC) {
        return STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_TIMEOUT;
    } else {
        return STATUS_CONTROLLER::SUCC;
    }
}

std::string_view Controller::StatusToString(STATUS_CONTROLLER st) {
    switch (st) {
    case STATUS_CONTROLLER::IMP_ST:
        return "impossible state";
    case STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_CRC:
        return "CRC mismatch";
    case STATUS_CONTROLLER::DEAF_DEVICE:
        return "device not responding (invalid port)";
    case STATUS_CONTROLLER::CONFIG_REJECTING:
        return "config rejected";
    case STATUS_CONTROLLER::INFINITY_WAITING:
        return "waiting for result timed out";
    case STATUS_CONTROLLER::WAITING:
        return "data not ready yet";
    case STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_TIMEOUT:
        return "timeout";
    case STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_STARTING:
        return "failed to start sampling";
    case STATUS_CONTROLLER::OUT_OF_ATTEMPTS_ON_DATA_CHECKING:
        return "unexpected data from device";
    case STATUS_CONTROLLER::CANCELED:
        return "canceled";
    case STATUS_CONTROLLER::SUCC:
        return "success";
    }
    return "unknown status";
}
