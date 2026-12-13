#include "fst_parser.hpp"
#include "toml_config.hpp"
#include "toml_parser.hpp"
#include <cstdint>
#include <iostream>
#include <span>
#include <string>
#include <vector>
int main(int argc, char **argv) {
    if (argc < 2) {
        std::cout << "Wrong Conf\n";
        return 1;
    }
    std::string str = argv[1];
    user_config conf;
    std::vector<std::string> namings;
    auto t = parse_config(str, conf, namings);
    if (t) {
        std::cout << *t << std::endl;
        return 1;
    }
    std::vector<uint8_t>chans;
    for (uint8_t i{}; i < 7; i++) {
        chans.push_back(conf.capture_t.starting_channel+i);
    }
    fst_parse(std::span<uint8_t>(chans), conf.capture_t.sampling_freq_, conf.file_output, conf.decoders_, namings, chans);
}