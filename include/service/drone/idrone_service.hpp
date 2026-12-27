#pragma once

#include "aircraft/iaircraft.hpp"
#include "config/drone_config.hpp"
#include "controller/iaircraft_controller.hpp"
#include "service/iservice_container.hpp"
#include "service/iservice_pdu_types.hpp"
#include <array>
#include <cstdint>
#include <atomic>
#include <memory>

namespace hako::service {

class IDroneServicePort;

struct DroneServiceEkfStatus {
    bool enabled{false};
    bool estimate_ready{false};
    bool in_air{false};
    bool at_rest{true};
    int flight_phase{0};
    std::array<std::uint64_t, 3> acc_clip_pushes{};
    std::int32_t bad_acc_clipping{-1};
    std::int32_t bad_acc_vertical{-1};
};

struct DroneServiceEkfFlightStateOverride {
    bool enabled{false};
    bool in_air{false};
    bool at_rest{true};
};


extern bool drone_pdu_data_deep_copy(const ServicePduDataType& source, ServicePduDataType& dest);
/*
 * Drone service interface
 */
class IDroneService {
public:
    /*
     * Create drone service
     */
    static std::shared_ptr<IDroneService> create(
        std::shared_ptr<aircraft::IAirCraft> aircraft,
        std::shared_ptr<controller::IAircraftController> controller,
        const config::DroneConfig* drone_config = nullptr);
    /*
     * Destructor
     */
    virtual ~IDroneService() = default;
    /*
     * Start service
     */
    virtual bool startService(uint64_t deltaTimeUsec) = 0;

    /*
     * Prepare to advance time step
     */
    virtual void advanceTimeStepPrepare() = 0;
    /*
     * Advance time step
     */
    virtual void advanceTimeStep() = 0;
    /*
     * Post to advance time step
     */
    virtual void advanceTimeStepPost() = 0;
    /*
     * Stop service
     */
    virtual void stopService() = 0;
    /*
     * Check if service is available
     */
    virtual bool isServiceAvailable() = 0;
    /*
     * Reset service
     */
    virtual void resetService() = 0;
    /*
     * Get simulation time in microseconds
     */
    virtual uint64_t getSimulationTimeUsec() = 0;

    /*
     * Write PDU
     */
    virtual bool write_pdu(ServicePduDataType& pdu) = 0;
    /*
     * Read PDU
     */
    virtual bool read_pdu(ServicePduDataType& pdu) = 0;
    /*
     * Peek PDU
     */
    virtual void peek_pdu(ServicePduDataType& pdu) = 0;

    /*
     * Get robot name
     */
    virtual std::string getRobotName() = 0;

    /*
     * Set service port for RPC mode
     */
    virtual void setServicePort(std::shared_ptr<IDroneServicePort> service_port) = 0;

    /*
     * Set PDU syncher
     */
    virtual void setPduSyncher(std::shared_ptr<IServicePduSyncher> pdu_syncher) = 0;

    /*
     * Set extended options for the drone service
     */
    virtual void setExtendedOptions(const DroneServiceExtendedOptions& options) = 0;
    /*
     * Get extended options for the drone service
     */
    virtual DroneServiceExtendedOptions getExtendedOptions() const = 0;

    /*
     * Get flight mode for the drone service
     */
    virtual int get_flight_mode() const = 0;

    /*
     * Get internal state for the drone service
     */
    virtual int get_internal_state() const = 0;

    /*
     * Get EKF runtime status for tuning/runtime gating.
     */
    virtual DroneServiceEkfStatus get_ekf_status() const = 0;
    virtual aircraft::DronePositionType get_estimated_position() const = 0;
    virtual void set_ekf_flight_state_override(
        const DroneServiceEkfFlightStateOverride& override_state) = 0;

    /*
     * Tuning helpers
     */
    virtual void set_position(const aircraft::DronePositionType& pos) = 0;
    virtual void set_velocity(const aircraft::DroneVelocityType& vel) = 0;
    virtual void set_direct_thrust_override(bool enabled, double thrust) = 0;
    virtual void set_target_roll_deg(double roll_deg) = 0;
    virtual void set_target_pitch_deg(double pitch_deg) = 0;
    virtual void set_target_yaw_deg(double yaw_deg) = 0;
    virtual void set_target_altitude_m(double altitude_m) = 0;
    virtual void set_target_position_xy_m(double x_m, double y_m) = 0;
    virtual void set_target_velocity_xy_m_s(double vx_m_s, double vy_m_s) = 0;
    virtual void set_target_vertical_speed_m_s(double vz_m_s) = 0;
    virtual void set_flight_phase(hako::controller::FlightPhase) {}
    virtual void set_target_roll_rate_rad_s(double p_rad_s) = 0;
    virtual void set_target_pitch_rate_rad_s(double q_rad_s) = 0;
    virtual void set_target_yaw_rate_rad_s(double r_rad_s) = 0;
    virtual void clear_all_target() = 0;
};

}
