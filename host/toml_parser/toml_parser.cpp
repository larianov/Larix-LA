#include "toml_parser.hpp"
#include "decoders.hpp"
#include "i2c_decoder.hpp"
#include "spi_decoder.hpp"
#include "toml_config.hpp"
#include "uart_decoder.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fcntl.h>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <toml++/impl/node.hpp>
#include <toml++/impl/parser.inl>
#include <toml++/impl/table.hpp>
#include <toml++/toml.hpp>
#include <utility>
#include <vector>

toml::optional<std::string> parse_i2c(user_config &conf,
                                      const std::vector<std::string> &namings,
                                      const toml::table *table_decs) {
    std::optional<std::string> to_ret;
    uint8_t sda_{};
    uint8_t scl_{};
    to_ret = error_handler(
        "decoder", "sda",
        {conf.capture_t.starting_channel,
         static_cast<uint8_t>(conf.capture_t.starting_channel + 7)},
        *table_decs, sda_, true);
    if (to_ret)
        return *to_ret;

    to_ret = error_handler(
        "decoder", "scl",
        {conf.capture_t.starting_channel,
         static_cast<uint8_t>(conf.capture_t.starting_channel + 7)},
        *table_decs, scl_, true);
    if (to_ret)
        return *to_ret;

    if (sda_ == scl_) {
        return "Duplicating pins on: " + namings.back();
    }
    conf.decoders_.push_back(
        std::make_unique<I2C_decoder>(sda_ - conf.capture_t.starting_channel,
                                      scl_ - conf.capture_t.starting_channel));
    return std::nullopt;
}

toml::optional<std::string> parse_spi(user_config &conf,
                                      const std::vector<std::string> &namings,
                                      const toml::table *table_decs) {
    uint8_t cs{};
    uint8_t mosi{};
    uint8_t miso{};
    uint8_t sck{};
    uint8_t bits{};
    uint8_t mode{};
    bool msb_first{};
    std::optional<std::string> to_ret;

    to_ret = error_handler(
        "decoder", "cs",
        {conf.capture_t.starting_channel,
         static_cast<uint8_t>(conf.capture_t.starting_channel + 7)},
        *table_decs, cs, true);
    if (to_ret)
        return *to_ret;

    to_ret = error_handler(
        "decoder", "mosi",
        {conf.capture_t.starting_channel,
         static_cast<uint8_t>(conf.capture_t.starting_channel + 7)},
        *table_decs, mosi, true);
    if (to_ret)
        return *to_ret;

    to_ret = error_handler(
        "decoder", "miso",
        {conf.capture_t.starting_channel,
         static_cast<uint8_t>(conf.capture_t.starting_channel + 7)},
        *table_decs, miso, true);
    if (to_ret)
        return *to_ret;

    to_ret = error_handler(
        "decoder", "sck",
        {conf.capture_t.starting_channel,
         static_cast<uint8_t>(conf.capture_t.starting_channel + 7)},
        *table_decs, sck, true);
    if (to_ret)
        return *to_ret;

    to_ret = error_handler("decoder", "bits", {1, 32}, *table_decs, bits, true);
    if (to_ret)
        return *to_ret;

    to_ret = error_handler("decoder", "mode", {0, 3}, *table_decs, mode, true);
    if (to_ret)
        return *to_ret;

    to_ret = error_handler("decoder", "msb_first", {}, *table_decs, msb_first,
                           false, true);
    if (to_ret)
        return *to_ret;

    bool all_different = cs != mosi && cs != miso && cs != sck &&
                         mosi != miso && mosi != sck && miso != sck;

    if (!all_different) {
        return "Duplicating pins on: " + namings.back();
    }
    auto st_ch = conf.capture_t.starting_channel;
    conf.decoders_.push_back(std::make_unique<SPI_decoder>(
        cs-st_ch, mosi-st_ch, miso-st_ch, sck-st_ch, bits, mode, msb_first));
    return std::nullopt;
}

toml::optional<std::string> parse_uart(user_config &conf,
                                       const std::vector<std::string> &namings,
                                       const toml::table *table_decs) {
    uint8_t tx, rx, byte_size, parity, amm_stop_bits;
    uint64_t baud;
    std::string UartConf{};
    std::optional<std::string> to_ret;
    to_ret = error_handler(
        "decoder", "rx",
        {conf.capture_t.starting_channel,
         static_cast<uint8_t>(conf.capture_t.starting_channel + 7)},
        *table_decs, rx, true);
    if (to_ret)
        return *to_ret;

    to_ret = error_handler(
        "decoder", "tx",
        {conf.capture_t.starting_channel,
         static_cast<uint8_t>(conf.capture_t.starting_channel + 7)},
        *table_decs, tx, true);
    if (to_ret)
        return *to_ret;

    to_ret = error_handler("decoder", "baudrate",
                           {1, conf.capture_t.sampling_freq_ / 10}, *table_decs,
                           baud, true);
    if (to_ret)
        return *to_ret;

    to_ret =
        error_handler("decoder", "config", {}, *table_decs, UartConf, false);
    if (to_ret)
        return *to_ret;
    if (UartConf.size() != 3)
        return std::format("Uart Config with name {} has wrong format",
                           namings.back());
    byte_size = UartConf[0] - '0';
    if (byte_size > 9 || byte_size < 1)
        return std::format(
            "Uart Config with name {} has wrong ammount data bits",
            namings.back());
    char ch_parity = UartConf[1];
    if (ch_parity == 'N')
        parity = 0;
    else if (ch_parity == 'O')
        parity = 1;
    else if (ch_parity == 'E')
        parity = 2;
    else
        return std::format("Uart Config with name {} has wrong parity",
                           namings.back());
    amm_stop_bits = UartConf[2] - '0';
    if (amm_stop_bits < 1 || amm_stop_bits > 2)
        return std::format(
            "Uart Config with name {} has wrong ammount stop bits",
            namings.back());

    if (tx == rx) return "Duplicating pins on: " + namings.back();
    conf.decoders_.push_back(
        std::make_unique<UART_decoder>(tx-conf.capture_t.starting_channel, rx-conf.capture_t.starting_channel, byte_size, parity, amm_stop_bits,
                                       baud, conf.capture_t.sampling_freq_));
    return std::nullopt;
}

toml::optional<std::string> parse_config(const std::string &path,
                                         user_config &conf,
                                         std::vector<std::string> &namings) {
    toml::table tbl;
    try {
        tbl = toml::parse_file(path);
    } catch (...) {
        return "Toml file parsing failed";
    }

    conf = user_config{};
    namings = {};
    std::string temp;
    auto to_ret =
        error_handler("device", "transport", {"serial", "tcp"}, tbl, temp);
    if (to_ret) {
        return *to_ret;
    }

    if (temp == "serial") {
        conf.device_t.tr_ = serial;
        to_ret = error_handler("device", "port", {}, tbl, conf.device_t.port_);
        if (to_ret)
            return *to_ret;
        to_ret = error_handler("device", "baud", {1, 20'000'000}, tbl,
                               conf.device_t.baudrate_, true);
        if (to_ret)
            return *to_ret;
    } else {
        conf.device_t.tr_ = tcp;
        auto noda = tbl["device"]["port"].node();
        if(noda){
            return "Found key port that can't exist in context of tcp";
        }
        
        noda = tbl["device"]["baud"].node();
        if(noda){
            return "Found key baud that can't exist in context of tcp";
        }
    }

    to_ret =
        error_handler("capture", "mode", {"m10k", "ddr3", "stream"}, tbl, temp);
    if (to_ret)
        return *to_ret;
    if (temp == "stream") {
        conf.capture_t.mode_t = stream;
        to_ret = error_handler("capture", "rate_hz", {1, MAX_STREAM_FREQ}, tbl,
                               conf.capture_t.sampling_freq_, true);
        if (to_ret)
            return *to_ret;
        auto noda = tbl["capture"]["samples"].node();
        if(noda){
            return "Found key samples that can't exist in context of stream";
        }
    } else {
        if (temp == "m10k") {
            conf.capture_t.mode_t = m10k;
            to_ret = error_handler("capture", "samples", {1, MAX_M10K_SAMPLES},
                                   tbl, conf.capture_t.samples_, true);
            if (to_ret)
                return *to_ret;
        } else {
            conf.capture_t.mode_t = ddr3;
            to_ret = error_handler("capture", "samples", {1, MAX_DDR3_SAMPLES},
                                   tbl, conf.capture_t.samples_, true);
            if (to_ret)
                return *to_ret;
        }
        to_ret = error_handler("capture", "rate_hz", {1, MAX_FREQ}, tbl,
                               conf.capture_t.sampling_freq_, true);
        if (to_ret)
            return *to_ret;
    }
    to_ret =
        error_handler("capture", "starting_channel", {0, CHANNEL_RANGE - 7},
                      tbl, conf.capture_t.starting_channel, true);
    if (to_ret)
        return *to_ret;

    to_ret = error_handler("trigger", "type", {"edge", "command"}, tbl, temp);
    if (to_ret)
        return *to_ret;
    if (temp == "command") {
        conf.trig_t.type_t = command;
        auto noda = tbl["trigger"]["channel"].node();
        if(noda){
            return "Found key channel that can't exist in context of command";
        }
        noda = tbl["trigger"]["edge"].node();
        if(noda){
            return "Found key edge that can't exist in context of command";
        }
    } else {
        conf.trig_t.type_t = edge;
        to_ret = error_handler(
            "trigger", "channel",
            {conf.capture_t.starting_channel,
             static_cast<uint8_t>(conf.capture_t.starting_channel + 7)},
            tbl, conf.trig_t.channel, true);
        if (to_ret)
            return *to_ret;
        to_ret =
            error_handler("trigger", "edge", {"rising", "falling"}, tbl, temp);
        if (to_ret)
            return *to_ret;
        if (temp == "rising")
            conf.trig_t.edge_t = rising;
        else
            conf.trig_t.edge_t = falling;
    }
    to_ret = error_handler("output", "file", {}, tbl, conf.file_output);
    if (to_ret)
        return *to_ret;

    const toml::array *arr = tbl["decoder"].as_array();
    if (!arr) {
        return std::nullopt;
    }
    for (std::size_t i{}; i < arr->size(); i++) {
        const auto *table_decs = (*arr)[i].as_table();
        if (!table_decs) {
            return "Error Via Parsing table decoder";
        }
        to_ret = error_handler("decoder", "name", {}, *table_decs, temp);
        if (to_ret)
            return *to_ret;
        
        if (std::find(namings.begin(), namings.end(), temp) != namings.end()) {
            return "Same names in decoder_names is forbidden: " + temp;
        }
        
        namings.push_back(temp);
        to_ret = error_handler("decoder", "type", {"i2c", "uart", "spi"},
                               *table_decs, temp);
        if (to_ret)
            return *to_ret;
        if (temp == "i2c") {
            to_ret = parse_i2c(conf, namings, table_decs);
            if (to_ret)
                return *to_ret;
        } else if (temp == "spi") {
            to_ret = parse_spi(conf, namings, table_decs);
            if (to_ret)
                return *to_ret;
        } else if (temp == "uart") {
            to_ret = parse_uart(conf, namings, table_decs);
            if (to_ret)
                return *to_ret;
        }
    }


    return std::nullopt;
}
