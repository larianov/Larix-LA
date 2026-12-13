#include <cstdint>
#include <vector>
#include "Transport.hpp"
#include "toml_config.hpp"


class Controller{
private:

    const user_config &conf_;
    Transport &trans_;
public:
    Controller(const user_config &conf, Transport &transport);
    
}; 

