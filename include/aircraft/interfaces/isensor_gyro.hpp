#pragma once

#include <array>
#include <cstdint>

#include "isensor.hpp"
#include "aircraft/interfaces/idrone_dynamics.hpp"

namespace hako::aircraft {

class ISensorGyro : public ISensor {
public:
    virtual ~ISensorGyro() {}
    virtual void run(const DroneAngularVelocityBodyFrameType& data) = 0;
    virtual DroneAngularVelocityBodyFrameType sensor_value() = 0;
    virtual std::array<bool, 3> clipped_axes() const { return {}; }
    virtual std::array<std::uint64_t, 3> clip_counts() const { return {}; }
    virtual std::uint64_t sample_sequence() const { return 0; }
    virtual bool has_sample_sequence() const { return false; }
};

}
