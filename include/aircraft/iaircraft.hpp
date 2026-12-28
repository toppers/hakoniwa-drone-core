#pragma once

#include "config/drone_config.hpp"
#include <array>
#include <optional>
#include <stdexcept>

#include "aircraft/interfaces/idrone_dynamics.hpp"
#include "aircraft/interfaces/irotor_dynamics.hpp"
#include "aircraft/interfaces/ithrust_dynamics.hpp"
#include "aircraft/interfaces/ibattery_dynamics.hpp"
#include "aircraft/interfaces/icurrent_dynamics.hpp"
#include "aircraft/interfaces/isensor_acceleration.hpp"
#include "aircraft/interfaces/isensor_baro.hpp"
#include "aircraft/interfaces/isensor_gps.hpp"
#include "aircraft/interfaces/isensor_gyro.hpp"
#include "aircraft/interfaces/isensor_mag.hpp"
#include "aircraft/interfaces/isensor_range.hpp"

#include <memory>
#include <vector>

namespace hako::aircraft {

namespace impl {
class SensorFaultAccess;
}

class IAirCraft: public IAirCraftInputAccessor, public std::enable_shared_from_this<IAirCraft> {
    friend class impl::SensorFaultAccess;

protected:
    bool            enable_disturbance = false;
    IDroneDynamics *drone_dynamics = nullptr;
    std::vector<IRotorDynamics*> rotor_dynamics;
    std::vector<RotorConfigType> rotor_config;
    std::vector<DroneRotorSpeedType> rotor_speed_buffer;
    IThrustDynamics *thrust_dynamics = nullptr;
    IBatteryDynamics *battery_dynamics = nullptr;

    ISensorAcceleration *acc = nullptr;
    ISensorBaro *baro = nullptr;
    ISensorGps *gps = nullptr;
    ISensorGyro *gyro = nullptr;
    ISensorMag *mag = nullptr;
    std::unique_ptr<ISensorRange> range_sensor_;
    std::string robo_name;
    int index = 0;
    bool enable_rotor_control = false;
    double radPerSecToRPM(double rad_per_sec) {
        return rad_per_sec * (60.0 / (2 * M_PI));
    }
    uint64_t simulation_time_usec = 0;
    uint64_t delta_time_usec = 0;
    double last_vbat = 0.0;     /* the battery voltage of the last run [V] */
    AircraftInputType* aircraft_input = nullptr;
public:
    virtual ~IAirCraft() {}
    virtual void run(AircraftInputType& input) = 0;
    virtual void reset() = 0;
    const AircraftInputType& get_input() override
    {
        if (aircraft_input == nullptr) {
            throw std::runtime_error("Aircraft input is not set. Make sure to call run() before accessing input.");
        }
        return *aircraft_input;
    }

    void set_delta_time_usec(uint64_t d_time_usec)
    {
        this->delta_time_usec = d_time_usec;
    }
    void set_rotor_config(const std::vector<RotorConfigType>& configured_rotors)
    {
        if (!rotor_dynamics.empty() && rotor_dynamics.size() != configured_rotors.size()) {
            throw std::runtime_error("rotor config and rotor dynamics counts must match");
        }
        rotor_config = configured_rotors;
    }
    std::size_t get_rotor_count() const { return rotor_config.size(); }
    uint64_t get_simulation_time_usec()
    {
        return simulation_time_usec;
    }
    void enable_disturb()
    {
        this->enable_disturbance = true;
    }
    bool is_enabled_disturbance()
    {
        return this->enable_disturbance;
    }
    void set_rotor_control_enabled()
    {
        enable_rotor_control = true;
    }

    bool is_rotor_control_enabled()
    {
        return enable_rotor_control;
    }
    void set_name(const std::string& name)
    {
        this->robo_name = name;
    }
    std::string get_name() const
    {
        return this->robo_name;
    }
    void set_index(int _index)
    {
        this->index = _index;
    }
    uint32_t get_index()
    {
        return this->index;
    }
    void set_drone_dynamics(IDroneDynamics *src)
    {
        this->drone_dynamics = src;
    }
    IDroneDynamics& get_drone_dynamics()
    {
        return *drone_dynamics;
    }
    void set_rotor_dynamics(const std::vector<IRotorDynamics*>& src)
    {
        if (!rotor_config.empty() && rotor_config.size() != src.size()) {
            throw std::runtime_error("rotor config and rotor dynamics counts must match");
        }
        rotor_dynamics = src;
        rotor_speed_buffer.resize(rotor_dynamics.size());
        for (auto* rotor : rotor_dynamics) {
            rotor->set_aircraft_input_accessor(std::static_pointer_cast<IAirCraftInputAccessor>(shared_from_this()));
        }
    }
    void set_battery_dynamics(IBatteryDynamics *src)
    {
        this->battery_dynamics = src;
    }
    IBatteryDynamics *get_battery_dynamics()
    {
        return this->battery_dynamics;
    }
    /*
     * The rotor vibration at the IMU point as the last run made it (sensor
     * spec 4.4): acceleration [m/s^2] and angular velocity [rad/s], body FRD.
     * It is made also with simulation.sensorModels false, for a host that
     * makes the sensors itself and adds it to the IMU truth. false when the
     * aircraft has no vibration generator (components.propellerVibration).
     */
    virtual bool get_rotor_vibration(std::array<double, 3>& accel_body_mps2,
                                     std::array<double, 3>& gyro_body_radps) const
    {
        (void)accel_body_mps2;
        (void)gyro_body_radps;
        return false;
    }
    virtual void set_propeller_unbalance(std::size_t rotor, double mass_kg,
                                         std::optional<double> radius_m = std::nullopt)
    {
        (void)rotor;
        (void)mass_kg;
        (void)radius_m;
        throw std::runtime_error("propeller_damage needs components.propellerVibration");
    }
    virtual void clear_propeller_unbalance()
    {
        throw std::runtime_error("propeller_damage needs components.propellerVibration");
    }
    // Check that the proposed setting is supported without changing the aircraft.
    virtual void check_propeller_unbalance(std::size_t rotor, double mass_kg,
                                           std::optional<double> radius_m = std::nullopt) const
    {
        (void)rotor;
        (void)mass_kg;
        (void)radius_m;
        throw std::runtime_error("propeller_damage needs components.propellerVibration");
    }
    /*
     * The state of rotor rotor_index as the last run left it (speed, current,
     * voltage, duty). false for an index the aircraft does not have.
     */
    bool get_rotor_status(std::size_t rotor_index, RotorStatusType& status)
    {
        if (rotor_index >= rotor_dynamics.size() || rotor_dynamics[rotor_index] == nullptr) {
            return false;
        }
        IRotorDynamics* rotor = rotor_dynamics[rotor_index];
        auto* current = dynamic_cast<ICurrentDynamics*>(rotor);
        status.rad_per_sec = rotor->get_rotor_speed().data;
        status.rpm = radPerSecToRPM(status.rad_per_sec);
        status.duty = rotor->get_pwm_duty_rate();
        status.has_current = rotor->has_battery_dynamics() && current != nullptr;
        status.current = status.has_current ? current->get_current() : 0.0;
        status.voltage = (battery_dynamics != nullptr) ? last_vbat : 0.0;
        return true;
    }
    double get_rpm_max(int rotor_index)
    {
        if (rotor_index >= 0 && static_cast<std::size_t>(rotor_index) < rotor_dynamics.size()) {
            return radPerSecToRPM(this->rotor_dynamics[rotor_index]->get_rad_per_sec_max());
        }
        else {
            return -1;
        }
    }
    IRotorDynamics *get_rotor_dynamics(int rotor_index)
    {
        if (rotor_index >= 0 && static_cast<std::size_t>(rotor_index) < rotor_dynamics.size()) {
            return this->rotor_dynamics[rotor_index];
        }
        else {
            return nullptr;
        }
    }
    void set_thrus_dynamics(IThrustDynamics *src)
    {
        this->thrust_dynamics = src;

        if (this->thrust_dynamics != nullptr) {
            this->thrust_dynamics->set_aircraft_input_accessor(std::static_pointer_cast<IAirCraftInputAccessor>(shared_from_this()));
        }
    }
    void set_acc(ISensorAcceleration *src)
    {
        this->acc = src;
        if (this->acc != nullptr) {
            this->acc->set_aircraft_input_accessor(std::static_pointer_cast<IAirCraftInputAccessor>(shared_from_this()));
        }
    }
    ISensorAcceleration& get_acc()
    {
        return *acc;
    }
    void set_gps(ISensorGps *src)
    {
        this->gps = src;
        if (this->gps != nullptr) {
            this->gps->set_aircraft_input_accessor(std::static_pointer_cast<IAirCraftInputAccessor>(shared_from_this()));
        }
    }
    ISensorGps& get_gps()
    {
        return *gps;
    }
    void set_baro(ISensorBaro *src)
    {
        this->baro = src;
        if (this->baro != nullptr) {
            this->baro->set_aircraft_input_accessor(std::static_pointer_cast<IAirCraftInputAccessor>(shared_from_this()));
        }
    }
    bool has_baro() const { return baro != nullptr; }
    ISensorBaro& get_baro()
    {
        return *baro;
    }
    void set_gyro(ISensorGyro *src)
    {
        this->gyro = src;
        if (this->gyro != nullptr) {
            this->gyro->set_aircraft_input_accessor(std::static_pointer_cast<IAirCraftInputAccessor>(shared_from_this()));
        }
    }
    ISensorGyro& get_gyro()
    {
        return *gyro;
    }

    void set_range_sensor(std::unique_ptr<ISensorRange> sensor)
    {
        range_sensor_ = std::move(sensor);
    }
    const ISensorRange* get_range_sensor() const { return range_sensor_.get(); }

    void set_mag(ISensorMag *src)
    {
        this->mag = src;
        if (this->mag != nullptr) {
            this->mag->set_aircraft_input_accessor(std::static_pointer_cast<IAirCraftInputAccessor>(shared_from_this()));
        }
    }
    ISensorMag& get_mag()
    {
        return *mag;
    }

};

class IAirCraftContainer {
public:
    static std::shared_ptr<IAirCraftContainer> create();
    virtual ~IAirCraftContainer() {}
    /*
     * create different air crafts from config directory.
     */
    virtual void createAirCrafts(config::DroneConfigManager& configManager) = 0;
    /*
     * create same air crafts from config 0.
     */
    virtual bool createSameAirCrafts(config::DroneConfigManager& configManager, int create_num) = 0;
    virtual std::shared_ptr<IAirCraft> getAirCraft(size_t index) = 0;
    virtual std::vector<std::shared_ptr<IAirCraft>> getAllAirCrafts() = 0;
};
extern std::shared_ptr<IAirCraft> create_aircraft(int index, const config::DroneConfig& drone_config);

}
