#include "Controller.hpp"
#include "Tcp.hpp"
#include "fst_parser.hpp"
#include "toml_config.hpp"
#include "toml_parser.hpp"
#include <cstdint>
#include <future>
#include <iostream>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>
#include "Transport.hpp"
#include "Tcp.hpp"
#include "Serial.hpp"
int main(int argc, char **argv) {
    if (argc < 2) {
        std::cerr << "$LARIX-LA: " << "NOT FOUNDED CONFIG\n";
        return 1;
    }
    std::string str = argv[1];
    user_config conf;
    std::vector<std::string> namings;
    auto t = parse_config(str, conf, namings);
    if (t) {
        std::cerr << "$LARIX-LA: " << *t << std::endl;
        return 1;
    }
    std::vector<uint8_t>chans;
    for (uint8_t i{}; i < 8; i++) {
        chans.push_back(conf.capture_t.starting_channel+i);
    }
    std::unique_ptr<Transport> trans;
    if (conf.device_t.tr_ == tcp) {
        trans = std::make_unique<Tcp>(TCP_IP, static_cast<uint32_t>(TCP_PORT));
    }
    else {
        trans =std::make_unique<Serial>(conf.device_t.port_, conf.device_t.baudrate_);
    }
    std::promise<STATUS_CONTROLLER> prom;
    std::future<STATUS_CONTROLLER> fut = prom.get_future();
    std::vector<uint8_t> samples_buff(conf.capture_t.samples_);
    Controller control{conf, std::move(trans)};
    auto lam_jthread = [&](std::stop_token s_t){
        prom.set_value(control.RunSampling(s_t, samples_buff));
    };
    std::jthread sampler{lam_jthread};

    STATUS_CONTROLLER SC = fut.get();
    if (SC != STATUS_CONTROLLER::SUCC) {
        std::cerr << "$LARIX-LA: " <<Controller::StatusToString(SC) << std::endl;
        return 1; 
    }
    
    fst_parse(samples_buff, conf.capture_t.sampling_freq_, conf.file_output, conf.decoders_, namings, chans);
}