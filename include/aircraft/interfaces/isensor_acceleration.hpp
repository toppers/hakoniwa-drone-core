#pragma once


#include "aircraft/interfaces/isensor.hpp"
#include <array>
#include <cstdint>

namespace hako::aircraft {

class ISensorAcceleration : public ISensor {
protected:
    bool has_prev_data{};
    DroneVelocityBodyFrameType prev_data;
public:
    virtual ~ISensorAcceleration() {}

    virtual void run(const DroneEulerType& euler, const DroneVelocityBodyFrameType& vel, const DroneAngularVelocityBodyFrameType& angular_rate, const DroneAccelerationBodyFrameType& data) = 0;
#ifdef HAKO_ENABLE_SENSOR_MODEL_V2
    virtual void run(const DroneEulerType& euler, const DroneVelocityBodyFrameType& vel,
        const DroneAngularVelocityBodyFrameType& angular_rate,
        const DroneAccelerationBodyFrameType& data,
        const DroneAngularAccelerationBodyFrameType&)
    {
        run(euler, vel, angular_rate, data);
    }
#endif
    virtual DroneAccelerationBodyFrameType sensor_value() = 0;
    virtual std::array<bool, 3> clipped_axes() const { return {}; }
    virtual std::array<std::uint64_t, 3> clip_counts() const { return {}; }
    virtual std::uint64_t sample_sequence() const { return 0; }
    virtual bool has_sample_sequence() const { return false; }
};

}
