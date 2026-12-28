#pragma once

#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#include <vector>
#include <filesystem>
#include <optional>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>

#include <regex>
#include <algorithm>
#include "config/drone_config_types.hpp"
#include "config/fleet_validator.hpp"
#ifdef HAKO_ENABLE_EXTERNAL_SENSORS
#include "config/external_sensor_config.hpp"
#endif
#ifdef HAKO_ENABLE_SENSOR_MODEL_V2
// The sensor model v2 and rotor vibration settings are implementation types: declared here only, defined in
// src/aircraft/impl (sensors/sensor_models.hpp, vibration/rotor_vibration_generator.hpp). The getters that
// return them are defined in src/config/impl/drone_config.cpp, so this header needs no implementation header.
namespace hako::aircraft::impl {
struct GyroModelConfig;
struct AccelerationModelConfig;
struct GeomagnetModelConfig;
struct BarometricModelConfig;
struct GpsModelConfig;
struct RotorVibrationConfig;
}
#endif

namespace fs = std::filesystem;
#ifdef __APPLE__
#define SHARED_LIB_EXT  ".so"
#elif __linux__
#define SHARED_LIB_EXT  ".so"
#else
#define SHARED_LIB_EXT  ".dll"
#endif

namespace hako::config {
/*
 * this value is used when POS_DIST_CONTROL = 1 on control parameter file.
 * if you set hako_drone_control_disabled_target_yaw_deg to yaw target,
 * then the target yaw control is automatically calculated from the position target.
 */
constexpr double hako_drone_control_disabled_target_yaw_deg = 9999999.0;
/* #define DRONE_PX4_RX_DEBUG_ENABLE */
/* DRONE_PX4_TX_DEBUG_ENABLE */
/* DRONE_PID_CONTROL_CPP */
struct RotorPosition {
    std::vector<double> position;
    double rotationDirection{};
};
/*
 * Per-rotor scale of the thrust coefficient Ct and the torque coefficient Cq
 * (motor and propeller unit-to-unit differences, issue #395). Read by
 * getCompThrusterRotorScales(); absent from every rotor = no scaling.
 */
struct RotorScale {
    double thrustScale{1.0};
    double torqueScale{1.0};
};
#define DEGREE2RADIAN(v)    ( (v) * M_PI / (180.0) )
#define RADIAN2DEGREE(v)    ( (180.0 * (v)) / M_PI )

class DroneConfig {
private:
    nlohmann::json configJson;
    bool simTimeStepOverridden{false};
    std::string config_filepath;
    std::string controllerParamText = "";
    mutable bool gps_quality_warning_emitted_{false};
    mutable bool sensor_update_warning_emitted_{false};
    bool validate_loaded_config() const;
    static std::string join_module_filename(const std::string& module_directory, const std::string& module_name);
    fs::path getConfigDirectoryPath() const;
    static std::string normalize_path_string(const fs::path& path);
    std::string resolvePath(const std::string& raw_path, bool must_exist) const;
    std::string resolveModuleDirectory(const std::string& raw_directory) const;
public:
    struct GyroDriftConfig {
        std::string mode;
        double speed_deg_s_per_min{0.0};
        double time_min{0.0};
        double random_walk_deg_s_sqrt_sec{0.0};
        std::uint32_t seed{0};
    };
    DroneConfig() {}
    bool init(const std::string& configFilePath);
    bool init_from_text(const std::string& configText);
#ifdef HAKO_ENABLE_EXTERNAL_SENSORS
    std::vector<ExternalSensorConfig> getExternalSensorConfigs() const;
#endif

    /* Simulation parameters */
    // The physics step from outside, before the aircraft is made (e.g. by athrill-device, whose
    // sensor chips need a step no longer than their output period). It replaces
    // simulation.timeStep and, for a MuJoCo body, the model's <option timestep>.
    void setSimTimeStep(double step_sec) {
        if (!(step_sec > 0.0) || !std::isfinite(step_sec)) {
            throw std::runtime_error("the physics step must be a positive finite number of seconds");
        }
        const double configured = configJson["simulation"]["timeStep"].get<double>();
        if (configured != step_sec) {
            std::cout << "INFO: physics step " << step_sec << " s set from outside (the configuration has "
                      << configured << " s)" << std::endl;
        }
        configJson["simulation"]["timeStep"] = step_sec;
        simTimeStepOverridden = true;
    }
    bool isSimTimeStepOverridden() const { return simTimeStepOverridden; }
    double getSimTimeStep() const {
        return configJson["simulation"]["timeStep"].get<double>();
    }
    bool getSimLockStep() const {
        return configJson["simulation"]["lockstep"].get<bool>();
    }
    // simulation.sensorModels: false runs the aircraft without its sensor models (physics only), for a host
    // that makes the sensors itself from the true state. Absent: true.
    bool getSimSensorModels() const {
        if (configJson.contains("simulation") && configJson["simulation"].contains("sensorModels")) {
            const auto& value = configJson["simulation"]["sensorModels"];
            if (!value.is_boolean()) {
                throw std::runtime_error("simulation.sensorModels must be true or false");
            }
            return value.get<bool>();
        }
        return true;
    }
    // [SEN-COM-530] controller.ekf.fromSensors: the EKF's noise assumptions from the sensors (spec 5.6).
    // Absent: on for configVersion "5.0", off for 4.1 and 4.2 (their behaviour does not change).
    bool getControllerEkfFromSensors() const {
        if (configJson.contains("controller") && configJson["controller"].contains("ekf") &&
            configJson["controller"]["ekf"].contains("fromSensors")) {
            const auto& value = configJson["controller"]["ekf"]["fromSensors"];
            if (!value.is_boolean()) {
                throw std::runtime_error("controller.ekf.fromSensors must be true or false");
            }
            return value.get<bool>();
        }
        return configJson.contains("configVersion") && configJson["configVersion"].is_string() &&
               configJson["configVersion"].get<std::string>() == "5.0";
    }
    std::optional<std::uint32_t> getSimRandomSeed() const {
        if (!configJson.contains("simulation") ||
            !configJson["simulation"].contains("randomSeed")) {
            return std::nullopt;
        }
        const auto& value = configJson["simulation"]["randomSeed"];
        if (!value.is_number_unsigned() && !value.is_number_integer()) {
            throw std::runtime_error("simulation.randomSeed must be an integer");
        }
        std::uint64_t seed = 0;
        if (value.is_number_unsigned()) {
            seed = value.get<std::uint64_t>();
        }
        else {
            const auto signed_seed = value.get<std::int64_t>();
            if (signed_seed < 0) {
                throw std::runtime_error("simulation.randomSeed must be in 0..4294967295");
            }
            seed = static_cast<std::uint64_t>(signed_seed);
        }
        if (seed > std::numeric_limits<std::uint32_t>::max()) {
            throw std::runtime_error("simulation.randomSeed must be in 0..4294967295");
        }
        return static_cast<std::uint32_t>(seed);
    }
    SitlConfig getSimSitlConfig() const {
        SitlConfig config;
        if (!configJson.contains("simulation")) {
            return config;
        }
        const auto& simulation = configJson["simulation"];
        if (!simulation.contains("sitl") || !simulation["sitl"].is_object()) {
            return config;
        }
        const auto& sitl = simulation["sitl"];
        if (sitl.contains("actuator_timeout_msec")) {
            config.actuator_timeout_msec = sitl["actuator_timeout_msec"].get<std::uint64_t>();
        }
        if (sitl.contains("actuator_to_rotor_index")) {
            config.actuator_to_rotor_index =
                sitl["actuator_to_rotor_index"].get<std::vector<std::uint32_t>>();
        }
        if (sitl.contains("sensor_period_msec")) {
            config.sensor_period_msec = sitl["sensor_period_msec"].get<std::uint64_t>();
        }
#ifdef HAKO_ENABLE_SENSOR_MODEL_V2
        if (sitl.contains("transport")) {
            config.transport = sitl["transport"].get<std::string>();
        }
        if (sitl.contains("shm") && sitl["shm"].is_object()) {
            const auto& shm = sitl["shm"];
            config.shm_hil_sensor_channel = shm.value("hil_sensor_channel", -1);
            config.shm_hil_gps_channel = shm.value("hil_gps_channel", -1);
            config.shm_hil_actuator_channel = shm.value("hil_actuator_channel", -1);
        }
#endif
        return config;
    }
    LoggingMode getSimLoggingMode() const;
    LoggingConfig getSimLoggingConfig() const;
    std::string getSimLogOutputDirectory() const;
    std::string getRoboName() const
    {
        return configJson["name"].get<std::string>();
    }
    std::string getSimLogFullPath(const std::string& filename) const
    {
        std::string logDirectory = getSimLogOutputDirectory();

        if (logDirectory.back() != '/' && logDirectory.back() != '\\') {
            logDirectory += "/";
        }

        return logDirectory + filename;
    }
    std::string getSimLogFullPathFromIndex(int index, const std::string& name) const
    {
        std::string logDirectory = getSimLogDirectoryPathFromIndex(index);
        if (logDirectory.back() != '/' && logDirectory.back() != '\\') {
            logDirectory += "/";
        }
        return logDirectory + name;
    }
    std::string getSimLogDirectoryPathFromIndex(int index) const
    {
        std::string logDirectory = getSimLogOutputDirectory();
        if (logDirectory.back() != '/' && logDirectory.back() != '\\') {
            logDirectory += "/";
        }
        std::string path = logDirectory + "drone_log" + std::to_string(index);
        return path;
    }

    /* Log Output for Sensors */
    bool isSimSensorLogEnabled(const std::string& sensorName) const {
        return configJson["simulation"]["logOutput"]["sensors"][sensorName].get<bool>();
    }

    /* Log Output for MAVLINK */
    bool isMSimavlinkLogEnabled(const std::string& mavlinkMessage) const {
        return configJson["simulation"]["logOutput"]["mavlink"][mavlinkMessage].get<bool>();
    }

    /* Location parameters */
    double getSimLatitude() const {
        return configJson["simulation"]["location"]["latitude"].get<double>();
    }

    double getSimLongitude() const {
        return configJson["simulation"]["location"]["longitude"].get<double>();
    }

    double getSimAltitude() const {
        return configJson["simulation"]["location"]["altitude"].get<double>();
    }

    struct MagneticField {
        double intensity_nT;
        double declination_deg;
        double inclination_deg;
    };

    MagneticField getSimMagneticField() const;

    /* Drone Dynamics parameters */
    std::string getCompDroneDynamicsPhysicsEquation() const {
        return configJson["components"]["droneDynamics"]["physicsEquation"].get<std::string>();
    }
    bool getCompDroneDynamicsMuJoCoParameters(MuJoCoParameters& params) const {
        // The output object may be reused. An omitted optional block must
        // always mean that yaw air drag is disabled.
        params.yawAirDragLinearCoefficient = 0.0;
        params.yawAirDragQuadraticCoefficient = 0.0;
        if (configJson["components"]["droneDynamics"].contains("mujoco")) {
            // From drone_config's folder first, then the current one (as the other files the config names).
            // A path found in neither is kept as written, so the model loader reports it.
            const auto raw_model_path =
                configJson["components"]["droneDynamics"]["mujoco"]["modelPath"].get<std::string>();
            const auto resolved_model_path = resolvePath(raw_model_path, true);
            params.modelPath = resolved_model_path.empty() ? raw_model_path : resolved_model_path;
            params.timeStepOverridden = simTimeStepOverridden;
            params.modelName = configJson["components"]["droneDynamics"]["mujoco"]["modelName"].get<std::string>();
            params.propNames.clear();
            for (const auto& item : configJson["components"]["droneDynamics"]["mujoco"]["propNames"]) {
                params.propNames.push_back(item);
            }
            if (configJson["components"]["droneDynamics"]["mujoco"].contains("yawAirDrag")) {
                const auto& yaw_air_drag =
                    configJson["components"]["droneDynamics"]["mujoco"]["yawAirDrag"];
                params.yawAirDragLinearCoefficient =
                    yaw_air_drag.value("linearCoefficient", 0.0);
                params.yawAirDragQuadraticCoefficient =
                    yaw_air_drag.value("quadraticCoefficient", 0.0);
            }
            return true;
        }
        return false;
    }
    bool getCompDroneDynamicsUseQuaternion() const {
        if (configJson["components"]["droneDynamics"].contains("useQuaternion")) {
            return configJson["components"]["droneDynamics"]["useQuaternion"].get<bool>();
        }
        return false;
    }
    std::vector<double> getCompDroneDynamicsAirFrictionCoefficient() const {
        std::vector<double> frictions;
        for (const auto& item : configJson["components"]["droneDynamics"]["airFrictionCoefficient"]) {
            frictions.push_back(item);
        }
        return frictions;
    }
    bool getCompDroneDynamicsCollisionDetection() const {
        return configJson["components"]["droneDynamics"]["collision_detection"].get<bool>();
    }
    bool getCompDroneDynamicsEnableDisturbance() const {
         if (configJson["components"]["droneDynamics"].contains("enable_disturbance")) {
            return configJson["components"]["droneDynamics"]["enable_disturbance"].get<bool>();
         }
         else {
            return false;
         }
    }
    bool getCompDroneDynamicsManualControl() const {
        return configJson["components"]["droneDynamics"]["manual_control"].get<bool>();
    }
    std::vector<double> getCompDroneDynamicsBodySize() const {
        std::vector<double> body_size;
        for (const auto& item : configJson["components"]["droneDynamics"]["body_size"]) {
            body_size.push_back(item);
        }
        return body_size;
    }
    std::vector<double> getCompDroneDynamicsInertia() const {
        std::vector<double> inertia;
        for (const auto& item : configJson["components"]["droneDynamics"]["inertia"]) {
            inertia.push_back(item);
        }
        return inertia;
    }
    std::vector<double> getCompDroneDynamicsPosition() const {
        std::vector<double> inertia;
        for (const auto& item : configJson["components"]["droneDynamics"]["position_meter"]) {
            inertia.push_back(item);
        }
        return inertia;
    }
    std::vector<double> getCompDroneDynamicsAngle() const {
        std::vector<double> inertia;
        for (const auto& item : configJson["components"]["droneDynamics"]["angle_degree"]) {
            inertia.push_back(item);
        }
        return inertia;
    }
    double getCompDroneDynamicsMass() const {
        return configJson["components"]["droneDynamics"]["mass_kg"].get<double>();
    }
    std::optional<hako::config::OutOfBoundsReset> getCompDroneDynamicsOutOfBoundsReset() const {
        if (configJson["components"]["droneDynamics"].contains("out_of_bounds_reset")) {
            std::cout << "out_of_bounds_reset values are enabled." << std::endl;
            hako::config::OutOfBoundsReset out_of_bounds_reset;
            out_of_bounds_reset.position = configJson["components"]["droneDynamics"]["out_of_bounds_reset"]["position"].get<std::vector<bool>>();
            out_of_bounds_reset.velocity = configJson["components"]["droneDynamics"]["out_of_bounds_reset"]["velocity"].get<std::vector<bool>>();
            out_of_bounds_reset.angular_velocity = configJson["components"]["droneDynamics"]["out_of_bounds_reset"]["angular_velocity"].get<std::vector<bool>>();
            return std::make_optional(out_of_bounds_reset);
        }
        return std::nullopt;
    }
    //body_boundary_disturbance power
    double getCompDroneDynamicsBodyBoundaryDisturbancePower() const {
        if (configJson["components"]["droneDynamics"].contains("body_boundary_disturbance_power")) {
            std::cout << "body_boundary_disturbance_power is enabled: power = "
                      << configJson["components"]["droneDynamics"]["body_boundary_disturbance_power"].get<double>() << std::endl;
            return configJson["components"]["droneDynamics"]["body_boundary_disturbance_power"].get<double>();
        } else {
            std::cout << "WARNING: body_boundary_disturbance_power is not defined in the configuration." << std::endl;
            return 1.0; // Default value
        }
    }

    std::string getCompRotorVendor() const {
        if (configJson["components"]["rotor"].contains("vendor")) {
            return configJson["components"]["rotor"]["vendor"].get<std::string>();
        } else {
            return "None";
        }
    }

    hako::config::BatteryModelParameters getComDroneDynamicsBattery() const {
        hako::config::BatteryModelParameters params = {};
        try {
            if (configJson["components"].contains("battery")) {
                params.vendor = configJson["components"]["battery"]["vendor"].get<std::string>();
                if (configJson["components"]["battery"].contains("BatteryModelCsvFilePath")) {
                    params.BatteryModelCsvFilePath = configJson["components"]["battery"]["BatteryModelCsvFilePath"].get<std::string>();
                }
                if (configJson["components"]["battery"].contains("model")) {
                    params.model = configJson["components"]["battery"]["model"].get<std::string>();
                }
                else {
                    params.model = "constant";
                }
                params.VoltageLevelGreen = configJson["components"]["battery"]["VoltageLevelGreen"].get<double>();
                params.VoltageLevelYellow = configJson["components"]["battery"]["VoltageLevelYellow"].get<double>();
                params.NominalVoltage = configJson["components"]["battery"]["NominalVoltage"].get<double>();
                params.NominalCapacity = configJson["components"]["battery"]["NominalCapacity"].get<double>();
                params.EODVoltage = configJson["components"]["battery"]["EODVoltage"].get<double>();
                params.CapacityLevelYellow = configJson["components"]["battery"]["CapacityLevelYellow"].get<double>();
#ifdef HAKO_DEBUG_LOG
                std::cout << "Battery model is enabled." << std::endl;
#endif
                return params;
            }
            else {
                std::cout << "ERROR: Battery model config is invalid." << std::endl;
            }
        } catch (const std::exception& e) {
            std::cerr << "Error retrieving Battery Model config: " << e.what() << std::endl;
        }
        return params;
    }

    hako::config::RotorBatteryModelConstants getCompDroneDynamicsRotorDynamicsConstants() const {
        hako::config::RotorBatteryModelConstants constants = {};
        try {
            if (configJson.contains("components") &&
                configJson["components"].contains("rotor") &&
                configJson["components"]["rotor"].contains("dynamics_constants")) {
                
                constants.R  = configJson["components"]["rotor"]["dynamics_constants"]["R"].get<double>();
                constants.Cq = configJson["components"]["rotor"]["dynamics_constants"]["Cq"].get<double>();
                if (configJson["components"]["rotor"]["dynamics_constants"].contains("Ct")) {
                    //for rigid body model
                    constants.Ct = configJson["components"]["rotor"]["dynamics_constants"]["Ct"].get<double>();
                }
                else {
                    constants.Ct = 0.0;
                }
                constants.K  = configJson["components"]["rotor"]["dynamics_constants"]["K"].get<double>();
                constants.D  = configJson["components"]["rotor"]["dynamics_constants"]["D"].get<double>();
                constants.J  = configJson["components"]["rotor"]["dynamics_constants"]["J"].get<double>();
#ifdef HAKO_DEBUG_LOG
                std::cout << "Rotor battery model is enabled." << std::endl;
#endif
                return constants;
            }
        } catch (const std::exception& e) {
            std::cerr << "Error retrieving rotor dynamics constants: " << e.what() << std::endl;
        }
        std::cout << "ERROR: Rotor battery model config is invalid." << std::endl;
        return constants;
    }
    int getCompRotorRpmMax() const {
        return configJson["components"]["rotor"]["rpmMax"].get<int>();
    }
    // components.rotor.softDelayMsec: the flight controller software's lag before its rotor command reaches
    // the motors (e.g. PX4 SITL's actuator exchange). Applied where Drone PRO hands its controller's duty to
    // the aircraft (Control Link only); the motor's own response is the rotor model. 0 when absent.
    double getCompRotorSoftDelayMsec() const {
        if (!configJson.contains("components") || !configJson["components"].contains("rotor")
            || !configJson["components"]["rotor"].contains("softDelayMsec")) {
            return 0.0;
        }
        return configJson["components"]["rotor"]["softDelayMsec"].get<double>();
    }
    std::optional<double> getCompRotorMaxRadPerSec() const {
        if (configJson["components"]["rotor"].contains("max_rad_per_sec")) {
            return configJson["components"]["rotor"]["max_rad_per_sec"].get<double>();
        }
        return std::nullopt;
    }
    bool hasCompRotorRadius() const {
        return configJson["components"]["rotor"].contains("radius");
    }
    double getCompRotorRadius() const {
        if (!hasCompRotorRadius()) {
            std::cerr << "ERROR: Rotor radius is not defined in the configuration." << std::endl;
            return 0.1;
        }
        return configJson["components"]["rotor"]["radius"].get<double>();
    }

    /* Thruster parameters */
    std::vector<RotorPosition> getCompThrusterRotorPositions() const {
        std::vector<RotorPosition> positions;
        for (const auto& item : configJson["components"]["thruster"]["rotorPositions"]) {
            RotorPosition pos;
            pos.position = item["position"].get<std::vector<double>>();
            pos.rotationDirection = item["rotationDirection"].get<double>();
            positions.push_back(pos);
        }
        return positions;
    }

    /*
     * Per-rotor Ct/Cq scales from components.thruster.rotorPositions[i].thrustScale
     * and .torqueScale (issue #395).
     * - No rotor has either key: returns an empty vector (the model is unchanged).
     * - Otherwise every rotor must have both keys, each a finite number > 0, and the
     *   vehicle must use the MuJoCo thruster with the BatteryModel rotor (the only
     *   path where each rotor computes its own thrust, anti-torque and load torque).
     *   Anything else throws std::runtime_error naming the rotor and the key.
     */
    std::vector<RotorScale> getCompThrusterRotorScales() const {
        const auto& items = configJson["components"]["thruster"]["rotorPositions"];
        bool any = false;
        for (const auto& item : items) {
            if (item.contains("thrustScale") || item.contains("torqueScale")) {
                any = true;
                break;
            }
        }
        if (!any) {
            return {};
        }
        if (getCompThrusterVendor() != "MuJoCo" || getCompRotorVendor() != "BatteryModel") {
            throw std::runtime_error(
                "components.thruster.rotorPositions[].thrustScale/torqueScale need "
                "components.thruster.vendor \"MuJoCo\" and components.rotor.vendor \"BatteryModel\"");
        }
        std::vector<RotorScale> scales;
        std::size_t index = 0;
        for (const auto& item : items) {
            RotorScale scale;
            for (const char* key : {"thrustScale", "torqueScale"}) {
                const std::string name = "components.thruster.rotorPositions[" + std::to_string(index) + "]." + key;
                if (!item.contains(key)) {
                    throw std::runtime_error(name + " is missing: when one rotor has a scale, every rotor must set "
                                             "both thrustScale and torqueScale");
                }
                if (!item[key].is_number()) {
                    throw std::runtime_error(name + " must be a number");
                }
                const double value = item[key].get<double>();
                if (!std::isfinite(value) || value <= 0.0) {
                    throw std::runtime_error(name + " must be a finite number greater than 0");
                }
                (std::string(key) == "thrustScale" ? scale.thrustScale : scale.torqueScale) = value;
            }
            scales.push_back(scale);
            ++index;
        }
        return scales;
    }

    double getCompThrusterParameter(const std::string& param_name) const {
        if (configJson["components"]["thruster"].contains(param_name)) {
            return configJson["components"]["thruster"][param_name].get<double>();
        } else {
            return 0.0;
        }
    }

    std::string getCompThrusterVendor() const {
        if (configJson["components"]["thruster"].contains("vendor")) {
            return configJson["components"]["thruster"]["vendor"].get<std::string>();
        } else {
            return "None";
        }
    }
    std::string getLastDirectoryName(const std::string& pathStr) const {
        fs::path pathObj(pathStr);

        if (!pathObj.empty()) {
            if (pathObj.filename() == "." || pathObj.filename() == ".." || pathObj.filename() == fs::path()) {
                pathObj = pathObj.parent_path();
            }
            return pathObj.filename().string();
        } else {
            return "";
        }
    }
    std::string getCompSensorVendor(const std::string& sensor_name) const;
    std::string getCompSensorContextModuleName(const std::string& sensor_name) const
    {
        return getCompSensorContext(sensor_name, "moduleName");
    }

    std::string getCompSensorContext(const std::string& sensor_name, const std::string& param) const
    {
         if (configJson["components"]["sensors"][sensor_name].contains("context")) {
            if (configJson["components"]["sensors"][sensor_name]["context"].contains(param)) {
                return configJson["components"]["sensors"][sensor_name]["context"][param];
            }
        }
        return "";
    }

    int getCompSensorSampleCount(const std::string& sensor_name) const {
        return configJson["components"]["sensors"][sensor_name]["sampleCount"].get<int>();
    }
#ifdef HAKO_ENABLE_SENSOR_MODEL_V2
    int getCompSensorSampleCountV2(const std::string& sensor_name) const {
        const auto& sensor = configJson["components"]["sensors"][sensor_name];
        if (!sensor.contains("sampleCount")) return 1;
        const auto& value = sensor["sampleCount"];
        if (!value.is_number_integer() || value.get<int>() != 1) {
            throw std::runtime_error("components.sensors." + sensor_name + ".sampleCount must be 1");
        }
        return 1;
    }
#endif
    double getCompSensorNoise(const std::string& sensor_name) const {
        return configJson["components"]["sensors"][sensor_name]["noise"].get<double>();
    }
    hako::config::GpsNoiseConfig getCompGpsNoiseConfig() const {
        hako::config::GpsNoiseConfig cfg{};
        const auto& gps = configJson["components"]["sensors"]["gps"];
#ifdef HAKO_ENABLE_SENSOR_MODEL_V2
        if (gps.contains("noiseDensity")) {
            throw std::runtime_error("gps.noiseDensity is not supported");
        }
#endif
        if (gps.contains("noise") && gps.contains("positionNoise")) {
            throw std::runtime_error("gps.noise and gps.positionNoise cannot both be configured");
        }
        const auto read_nonnegative = [](const nlohmann::json& object, const char* member,
                                         const std::string& path) {
            if (!object.contains(member)) return 0.0;
            const auto& value = object[member];
            if (!value.is_number()) {
                throw std::runtime_error(path + " must be a number");
            }
            const double result = value.get<double>();
            if (!std::isfinite(result) || result < 0.0) {
                throw std::runtime_error(path + " must be finite and non-negative");
            }
            return result;
        };
        if (gps.contains("noise")) {
            if (!gps["noise"].is_number()) {
                throw std::runtime_error("gps.noise must be a number");
            }
            const double legacy = gps["noise"].get<double>();
            if (!std::isfinite(legacy) || legacy < 0.0) {
                throw std::runtime_error("gps.noise must be finite and non-negative");
            }
            cfg.position_horizontal_m = legacy;
            cfg.position_vertical_m = legacy;
        }
        if (gps.contains("positionNoise")) {
            const auto& value = gps["positionNoise"];
            if (!value.is_object()) throw std::runtime_error("gps.positionNoise must be an object");
            cfg.position_horizontal_m = read_nonnegative(value, "horizontalM", "gps.positionNoise.horizontalM");
            cfg.position_vertical_m = read_nonnegative(value, "verticalM", "gps.positionNoise.verticalM");
        }
        if (gps.contains("velocityNoise")) {
            const auto& value = gps["velocityNoise"];
            if (!value.is_object()) throw std::runtime_error("gps.velocityNoise must be an object");
            cfg.velocity_horizontal_mps = read_nonnegative(value, "horizontalMps", "gps.velocityNoise.horizontalMps");
            cfg.velocity_vertical_mps = read_nonnegative(value, "verticalMps", "gps.velocityNoise.verticalMps");
        }
        return cfg;
    }
    std::optional<GyroDriftConfig> getGyroDrift() const {
        const auto& gyro = configJson["components"]["sensors"]["gyro"];
        if (!gyro.contains("drift")) return std::nullopt;
        const auto& j = gyro["drift"];
        GyroDriftConfig value{};
        value.mode = j.at("mode").get<std::string>();
        value.speed_deg_s_per_min = j.value("speedDegPerSecPerMin", 0.0);
        value.time_min = j.value("timeMin", 0.0);
        value.random_walk_deg_s_sqrt_sec = j.value("randomWalkDegPerSecSqrtSec", 0.0);
        value.seed = j.value("seed", 0U);
        if (value.mode != "ardupilot-sitl" && value.mode != "random-walk")
            throw std::runtime_error("components.sensors.gyro.drift.mode must be ardupilot-sitl or random-walk");
        return value;
    }
#ifdef HAKO_ENABLE_SENSOR_MODEL_V2
    hako::aircraft::impl::GyroModelConfig getGyroModelConfig() const;
    hako::aircraft::impl::AccelerationModelConfig getAccelerationModelConfig() const;
    hako::aircraft::impl::GeomagnetModelConfig getGeomagnetModelConfig() const;
    hako::aircraft::impl::BarometricModelConfig getBarometricModelConfig() const;
    hako::aircraft::impl::GpsModelConfig getGpsModelConfig() const;
    // [SEN-VIB-040] components.propellerVibration; nullopt when absent or enabled is false.
    std::optional<hako::aircraft::impl::RotorVibrationConfig> getRotorVibrationConfig() const;
#endif
    std::optional<RangeSensorConfig> getCompRangeSensorConfig() const;

    // components.sensors.<name>.delayMsec: the sensor's transport delay (0 when absent).
    // The standard sensor path applies it.
    // components.sensors.<name>.softDelayMsec: the flight controller software's own lag before it
    // uses the measurement (e.g. PX4 SITL works one IMU sample behind). Applied where Drone PRO feeds
    // its controller and EKF; an external autopilot (SITL) produces it itself. 0 when absent.
    // controller.stageSkip: {"seed": n, "altitude"|"horizontal"|"attitude"|"rate": probability 0..1}.
    // Seeded skips of the control stages' due runs, as an autopilot on a general-purpose OS misses
    // samples (Control Link only). Absent: never skip.
    std::optional<ControlStageSkip> getControllerStageSkip() const {
        if (!configJson.contains("controller") || !configJson["controller"].contains("stageSkip")) {
            return std::nullopt;
        }
        const auto& j = configJson["controller"]["stageSkip"];
        ControlStageSkip skip{};
        if (j.contains("seed")) {
            skip.seed = j["seed"].get<std::uint64_t>();
        }
        const auto probability = [&j](const char* key, double& value) {
            if (j.contains(key)) {
                value = j[key].get<double>();
                if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
                    throw std::runtime_error(std::string("controller.stageSkip.") + key + " must be 0..1");
                }
            }
        };
        probability("altitude", skip.altitude);
        probability("horizontal", skip.horizontal);
        probability("attitude", skip.attitude);
        probability("rate", skip.rate);
        return skip;
    }
    double getCompSensorSoftDelayMsec(const std::string& sensor_name) const {
        if (!configJson.contains("components") || !configJson["components"].contains("sensors")) {
            return 0.0;
        }
        const auto& sensors = configJson["components"]["sensors"];
        if (!sensors.contains(sensor_name) || !sensors[sensor_name].contains("softDelayMsec")) {
            return 0.0;
        }
        return sensors[sensor_name]["softDelayMsec"].get<double>();
    }
    double getCompSensorDelayMsec(const std::string& sensor_name) const {
        // Every level is optional: a missing one means no delay (never index a missing key).
        if (!configJson.contains("components") || !configJson["components"].contains("sensors")) {
            return 0.0;
        }
        const auto& sensors = configJson["components"]["sensors"];
        if (!sensors.contains(sensor_name) || !sensors[sensor_name].contains("delayMsec")) {
            return 0.0;
        }
        return sensors[sensor_name]["delayMsec"].get<double>();
    }
    // Whole milliseconds only (a fractional period is rejected); the aircraft, the EKF and the SITL periods read
    // getCompSensorUpdatePeriodUsec below, which also takes fractional milliseconds.
    std::optional<std::uint64_t> getCompSensorUpdatePeriodMsec(const std::string& sensor_name) const {
        if (!configJson.contains("components") || !configJson["components"].contains("sensors")) {
            return std::nullopt;
        }
        const auto& sensors = configJson["components"]["sensors"];
        if (!sensors.contains(sensor_name) || !sensors[sensor_name].is_object()
            || !sensors[sensor_name].contains("updatePeriodMsec")) {
            return std::nullopt;
        }
        const auto& value = sensors[sensor_name]["updatePeriodMsec"];
        if (!value.is_number_integer() && !value.is_number_unsigned()) {
            throw std::runtime_error(
                "components.sensors." + sensor_name + ".updatePeriodMsec must be a positive integer");
        }
        std::uint64_t period_msec = 0;
        if (value.is_number_unsigned()) {
            period_msec = value.get<std::uint64_t>();
        }
        else {
            const auto signed_period_msec = value.get<std::int64_t>();
            if (signed_period_msec <= 0) {
                throw std::runtime_error(
                    "components.sensors." + sensor_name + ".updatePeriodMsec must be a positive integer");
            }
            period_msec = static_cast<std::uint64_t>(signed_period_msec);
        }
        constexpr std::uint64_t kMaximumSensorUpdatePeriodMsec = 3600000;
        if (period_msec == 0) {
            throw std::runtime_error(
                "components.sensors." + sensor_name + ".updatePeriodMsec must be a positive integer");
        }
        if (period_msec > std::numeric_limits<std::uint64_t>::max() / 1000
            || period_msec > kMaximumSensorUpdatePeriodMsec) {
            throw std::runtime_error(
                "components.sensors." + sensor_name
                + ".updatePeriodMsec must not exceed 3600000 ms");
        }
        return period_msec;
    }
    // [SEN-COM-177] components.sensors.<name>.updatePeriodMsec in microseconds. The period may be a fraction of a
    // millisecond (e.g. 0.5 for a 2 kHz IMU on a 125 us physics step); it must be positive, finite, at most
    // 3600000 ms and a whole number of microseconds. An integer value gives exactly value * 1000, as before.
    std::optional<std::uint64_t> getCompSensorUpdatePeriodUsec(const std::string& sensor_name) const {
        if (!configJson.contains("components") || !configJson["components"].contains("sensors")) {
            return std::nullopt;
        }
        const auto& sensors = configJson["components"]["sensors"];
        if (!sensors.contains(sensor_name) || !sensors[sensor_name].is_object()
            || !sensors[sensor_name].contains("updatePeriodMsec")) {
            return std::nullopt;
        }
        const auto name = "components.sensors." + sensor_name + ".updatePeriodMsec";
        const auto& value = sensors[sensor_name]["updatePeriodMsec"];
        constexpr std::uint64_t kMaximumSensorUpdatePeriodMsec = 3600000;
        if (value.is_number_unsigned() || value.is_number_integer()) {
            if (value.is_number_integer() && !value.is_number_unsigned() && value.get<std::int64_t>() <= 0) {
                throw std::runtime_error(name + " must be positive");
            }
            const auto period_msec = value.is_number_unsigned()
                ? value.get<std::uint64_t>() : static_cast<std::uint64_t>(value.get<std::int64_t>());
            if (period_msec == 0) {
                throw std::runtime_error(name + " must be positive");
            }
            if (period_msec > kMaximumSensorUpdatePeriodMsec) {
                throw std::runtime_error(name + " must not exceed 3600000 ms");
            }
            return period_msec * 1000;
        }
        if (!value.is_number_float()) {
            throw std::runtime_error(name + " must be a positive number of milliseconds");
        }
        const double period_msec = value.get<double>();
        if (!std::isfinite(period_msec) || period_msec <= 0.0) {
            throw std::runtime_error(name + " must be a positive number of milliseconds");
        }
        if (period_msec > static_cast<double>(kMaximumSensorUpdatePeriodMsec)) {
            throw std::runtime_error(name + " must not exceed 3600000 ms");
        }
        const double period_usec = period_msec * 1000.0;
        const double rounded_usec = std::round(period_usec);
        if (rounded_usec < 1.0 || std::fabs(period_usec - rounded_usec) > 1e-6) {
            throw std::runtime_error(name + " must be a whole number of microseconds");
        }
        return static_cast<std::uint64_t>(rounded_usec);
    }
    hako::config::GpsSensorQualityConfig getCompGpsSensorQualityConfig() const {
        hako::config::GpsSensorQualityConfig cfg{};
        const auto& gps = configJson["components"]["sensors"]["gps"];
        const bool has_legacy = gps.contains("sacc") || gps.contains("eph") || gps.contains("epv");
        if (gps.contains("sacc")) {
            cfg.sacc_mps = gps["sacc"].get<double>();
        }
        if (gps.contains("eph")) {
            cfg.eph_m = gps["eph"].get<double>();
        }
        if (gps.contains("epv")) {
            cfg.epv_m = gps["epv"].get<double>();
        }
        if (gps.contains("satellitesVisible")) {
            cfg.satellites_visible = gps["satellitesVisible"].get<int>();
        }
        if (gps.contains("accuracy")) {
            if (!gps["accuracy"].is_object()) {
                throw std::runtime_error("gps.accuracy must be an object");
            }
            cfg.accuracy.emplace();
            const auto use_accuracy_value = [&](const char* name, double fallback, double& target) {
                if (!gps["accuracy"].contains(name)) {
                    return;
                }
                const auto& value = gps["accuracy"][name];
                if (!value.is_number()) {
                    throw std::runtime_error(std::string("gps.accuracy.") + name + " must be a number");
                }
                if (!std::isfinite(value.get<double>()) || value.get<double>() < 0.0) {
                    if (!gps_quality_warning_emitted_) {
                        std::cerr << "WARNING: gps.accuracy." << name
                                  << " is invalid; using default " << fallback << std::endl;
                    }
                    return;
                }
                target = value.get<double>();
            };
            use_accuracy_value("horizontalM", 0.5, cfg.accuracy->horizontal_m);
            use_accuracy_value("verticalM", 0.75, cfg.accuracy->vertical_m);
            use_accuracy_value("speedMps", 0.5, cfg.accuracy->speed_mps);
            if (!gps_quality_warning_emitted_
                && (cfg.accuracy->horizontal_m * 100.0 >= static_cast<double>(UINT16_MAX)
                    || cfg.accuracy->vertical_m * 100.0 >= static_cast<double>(UINT16_MAX))) {
                std::cerr << "WARNING: gps.accuracy position value exceeds the PX4 HIL_GPS uint16 cm range; "
                             "it will be clamped to 65535"
                          << std::endl;
            }
            if (!gps_quality_warning_emitted_ && has_legacy) {
                std::cerr << "WARNING: gps.eph/gps.epv/gps.sacc are ignored because gps.accuracy is configured"
                          << std::endl;
            }
        }
        else if (!gps_quality_warning_emitted_ && has_legacy) {
            std::cerr << "WARNING: gps.eph/gps.epv/gps.sacc are deprecated; migrate to gps.accuracy (metres). "
                         "Legacy values reach PX4 SITL as 1/100 values because they are interpreted as centimetres"
                      << std::endl;
        }
        else if (!gps_quality_warning_emitted_) {
            std::cerr << "WARNING: GPS accuracy is not configured; set gps.accuracy" << std::endl;
        }
        gps_quality_warning_emitted_ = true;
        return cfg;
    }
    bool isExistController(const std::string& param)
    {
        if (!configJson.contains("controller")) {
            std::cerr << "WARING: can not find controller on drone_config" << std::endl;
            return false;
        }
        if (!configJson["controller"].contains(param)) {
            std::cerr << "WARING: can not find controller[ " << param << " ] on drone_config" << std::endl;
            return false;
        }
        return true;
    }
    double getControllerPid(const std::string& param1, const std::string& param2, const std::string& param3)
    {
        return configJson["controller"]["pid"][param1][param2][param3].get<double>();
    }
    std::string getControllerModuleName() const
    {
        if (configJson["controller"].contains("moduleName")) {
            return configJson["controller"]["moduleName"];
        }
        else {
            return getRoboName();
        }
    }
    std::string getControllerBackendType() const
    {
        if (configJson["controller"].contains("backendType")) {
            return configJson["controller"]["backendType"];
        }
        if (configJson["controller"].contains("context")) {
            if (configJson["controller"]["context"].contains("backend")) {
                return configJson["controller"]["context"]["backend"];
            }
        }
        return "native";
    }
    std::string getControllerContext(const std::string& param) const
    {
        if (configJson["controller"].contains("context")) {
            if (configJson["controller"]["context"].contains(param)) {
                return configJson["controller"]["context"][param];
            }
        }
        return "";
    }
    std::string getControllerBackendConfigPath(const std::string& param) const
    {
        if (configJson["controller"].contains("backendConfig")) {
            if (configJson["controller"]["backendConfig"].contains(param)) {
                return resolvePath(configJson["controller"]["backendConfig"][param].get<std::string>(), true);
            }
        }
        return "";
    }
    std::string getControllerPx4ConfigPath() const
    {
        return getControllerBackendConfigPath("px4ConfigPath");
    }
    // controller.backendConfig.px4ThrustModelFactor (optional, adapter-px4): drive the rotors as
    // PX4 does with THR_MDL_FAC instead of inverting the rotor model (Control Link ⇔ SITL equivalence).
    std::optional<double> getControllerPx4ThrustModelFactor() const
    {
        if (!configJson.contains("controller") || !configJson["controller"].contains("backendConfig")) {
            return std::nullopt;
        }
        const auto& backend = configJson["controller"]["backendConfig"];
        if (!backend.contains("px4ThrustModelFactor")) {
            return std::nullopt;
        }
        const double factor = backend["px4ThrustModelFactor"].get<double>();
        if (!(factor >= 0.0 && factor <= 1.0)) {
            throw std::runtime_error("controller.backendConfig.px4ThrustModelFactor must be within 0..1");
        }
        return factor;
    }
    // backendType adapter-plugin (pro-docs/control-link/adapter-plugin.md):
    // the plugin library and the adapter's own configuration file.
    std::string getControllerPluginPath() const
    {
        return getControllerBackendConfigPath("pluginPath");
    }
    std::string getControllerPluginConfigPath() const
    {
        return getControllerBackendConfigPath("configPath");
    }
    std::string getControllerServiceMode() const;
    std::string getControllerApiServiceMode() const;
    std::string getControllerModuleFilePath() const;
    std::string getControllerParamFilePath() const;
    std::string getControllerParamText() const
    {
        //std::cout << "controllerParamText: " << controllerParamText << std::endl;
        if (!controllerParamText.empty()) {
            return controllerParamText;
        }
        if (configJson["controller"].contains("paramText")) {
            std::string paramText = configJson["controller"]["paramText"].get<std::string>();
            return paramText;
        }
        else {
            return "";
        }
    }
    void setControllerParamText(const std::string& paramText)
    {
        controllerParamText = paramText;
    }
    void setRoboName(const std::string& name);
    void setCompDroneDynamicsPosition(const std::array<double, 3>& position);
    void setCompDroneDynamicsAngle(const std::array<double, 3>& angle);
    void setCompDroneDynamicsMuJoCoOverride(const std::string& model_name, const std::vector<std::string>& prop_names);
    struct MixerInfo {
        bool enable;
        std::string vendor;
        bool enableDebugLog;
        bool enableErrorLog;

        // not config info
        double K;
        double R;
        double Cq;
        double V_bat;
    };

    bool getControllerMixerInfo(MixerInfo& info) const
    {
        if (configJson["controller"].contains("mixer")) {
            info.vendor = configJson["controller"]["mixer"]["vendor"];
            info.enableDebugLog = configJson["controller"]["mixer"].value("enableDebugLog", false);
            info.enableErrorLog = configJson["controller"]["mixer"].value("enableErrorLog", false);
            if (configJson["controller"]["mixer"].contains("enable")) {
                info.enable = configJson["controller"]["mixer"]["enable"].get<bool>();
            }
            else {
                info.enable = true;
            }
            return true;
        }
        else {
            return false;
        }
    }

    bool getControllerEkfEnabled() const
    {
        if (configJson["controller"].contains("ekf")) {
            if (configJson["controller"]["ekf"].contains("enable")) {
                return configJson["controller"]["ekf"]["enable"].get<bool>();
            }
        }
        return false;
    }

    hako::config::ControllerEkfConfig getControllerEkfConfig() const
    {
        hako::config::ControllerEkfConfig info{};
        bool explicit_imu = false;
        bool explicit_mag = false;
        bool explicit_baro = false;
        bool explicit_gps = false;
        if (configJson["controller"].contains("ekf")) {
            const auto& ekf = configJson["controller"]["ekf"];
            if (ekf.contains("enable")) {
                info.enable = ekf["enable"].get<bool>();
            }
            if (ekf.contains("sensorIntervalUsec")) {
                info.imu_interval_usec = ekf["sensorIntervalUsec"].get<std::uint64_t>();
                explicit_imu = true;
            }
            if (ekf.contains("imuIntervalUsec")) {
                info.imu_interval_usec = ekf["imuIntervalUsec"].get<std::uint64_t>();
                explicit_imu = true;
            }
            if (ekf.contains("magIntervalUsec")) {
                info.mag_interval_usec = ekf["magIntervalUsec"].get<std::uint64_t>();
                explicit_mag = true;
            }
            if (ekf.contains("baroIntervalUsec")) {
                info.baro_interval_usec = ekf["baroIntervalUsec"].get<std::uint64_t>();
                explicit_baro = true;
            }
            if (ekf.contains("gpsIntervalUsec")) {
                info.gps_interval_usec = ekf["gpsIntervalUsec"].get<std::uint64_t>();
                explicit_gps = true;
            }
            if (ekf.contains("imuAverage")) {
                info.imu_average = ekf["imuAverage"].get<bool>();
            }
            if (ekf.contains("paramFilePath")) {
                info.param_file_path = resolvePath(ekf["paramFilePath"].get<std::string>(), true);
            }
            if (ekf.contains("altitudeReference")) {
                const auto reference = ekf["altitudeReference"].get<std::string>();
                if (reference != "world" && reference != "takeoff") {
                    throw std::runtime_error("controller.ekf.altitudeReference must be \"world\" or \"takeoff\": " + reference);
                }
                info.altitude_from_takeoff = reference == "takeoff";
            }
        }
        const auto acc_period = getCompSensorUpdatePeriodUsec("acc");
        const auto gyro_period = getCompSensorUpdatePeriodUsec("gyro");
        if (acc_period.has_value() != gyro_period.has_value()) {
            throw std::runtime_error(
                "components.sensors.acc.updatePeriodMsec and gyro.updatePeriodMsec must both be set");
        }
        if (acc_period && *acc_period != *gyro_period) {
            throw std::runtime_error(
                "components.sensors.acc.updatePeriodMsec and gyro.updatePeriodMsec must be equal");
        }
        const auto apply_period = [&](const char* interval_name, const char* sensor_name,
                                      const std::optional<std::uint64_t>& period_usec,
                                      bool explicit_interval, std::uint64_t& interval_usec) {
            if (!period_usec) {
                return;
            }
            const std::uint64_t derived_usec = *period_usec;
            if (explicit_interval) {
                if (interval_usec != derived_usec && !sensor_update_warning_emitted_) {
                    std::cerr << "WARNING: controller.ekf." << interval_name
                              << "IntervalUsec overrides components.sensors." << sensor_name
                              << ".updatePeriodMsec (" << interval_usec << " usec vs "
                              << derived_usec << " usec)" << std::endl;
                }
            }
            else {
                interval_usec = derived_usec;
            }
        };
        const auto baro_period = getCompSensorUpdatePeriodUsec("baro");
        const auto mag_period = getCompSensorUpdatePeriodUsec("mag");
        const auto gps_period = getCompSensorUpdatePeriodUsec("gps");
        apply_period("imu", "acc/gyro", acc_period, explicit_imu, info.imu_interval_usec);
        apply_period("mag", "mag", mag_period, explicit_mag, info.mag_interval_usec);
        apply_period("baro", "baro", baro_period, explicit_baro, info.baro_interval_usec);
        apply_period("gps", "gps", gps_period, explicit_gps, info.gps_interval_usec);
        const bool has_update_period = acc_period || baro_period || mag_period || gps_period;
        const std::uint64_t simulation_step_usec = has_update_period
            ? static_cast<std::uint64_t>(std::llround(getSimTimeStep() * 1000000.0))
            : 1;
        if (simulation_step_usec == 0) {
            throw std::runtime_error("simulation.timeStep must be greater than zero");
        }
        const auto validate_period = [simulation_step_usec](
                                         const char* sensor,
                                         const std::optional<std::uint64_t>& period_usec) {
            if (period_usec && (*period_usec % simulation_step_usec != 0)) {
                throw std::runtime_error(
                    std::string("components.sensors.") + sensor
                    + ".updatePeriodMsec must be a multiple of simulation.timeStep");
            }
        };
        validate_period("acc", acc_period);
        validate_period("gyro", gyro_period);
        validate_period("baro", baro_period);
        validate_period("mag", mag_period);
        validate_period("gps", gps_period);
        sensor_update_warning_emitted_ = true;
        return info;
    }

    bool getControllerDirectRotorControl() const
    {
        if (configJson["controller"].contains("direct_rotor_control")) {
            return configJson["controller"]["direct_rotor_control"];
        }
        else {
            return false;
        }
    }
};

std::string resolveRelativeToFile(
    const std::string& base_filepath,
    const std::string& raw_path,
    bool must_exist);

bool resolveFleetConfigToDroneConfigs(
    const DroneFleetConfig& fleet_config,
    std::vector<DroneConfig>& configs);


class DroneConfigManager {
private:
    std::vector<DroneConfig> configs;
    std::string fleetServiceConfigPath;

public:
    DroneConfigManager() {}

    int loadConfigFromText(const std::string& config_text);

    int loadConfigsFromDirectory(const std::string& directoryPath);
    bool loadConfigFromFile(const std::string& drone_config_path);


    bool getConfig(size_t index, DroneConfig& config);
    DroneConfig& getConfig(size_t index);
    int getConfigCount();
    const std::string& getFleetServiceConfigPath() const;
};

extern class DroneConfigManager drone_config_manager;

}
