#pragma once

#include "isensor.hpp"

#include <cstdint>

namespace hako::aircraft {

struct RangeSensorSample {
    std::uint64_t time_usec{0};
    double distance_m{0.0};
    int quality_percent{0};
    double min_distance_m{0.0};
    double max_distance_m{0.0};
    std::uint64_t sample_sequence{0};
    bool has_sample_sequence{false};
};

class ISensorRange : public ISensor {
public:
    virtual void run(const DronePositionType& position, const DroneEulerType& angle) = 0;
    virtual RangeSensorSample sensor_value() const = 0;
};

}  // namespace hako::aircraft
