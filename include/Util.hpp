#pragma once

#include <cmath>

namespace lob {

inline double round_to_tick(double price, double tick_size) {
    return std::round(price / tick_size) * tick_size;
}

}  // namespace lob
