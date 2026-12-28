#pragma once
#include "aircraft/iaircraft.hpp"

#ifdef MUJOCO_ENABLED
#include "mujoco/mujoco.h"
#include <mutex>
namespace hako::aircraft::mujoco {
    extern mjModel* getMuJoCoModel(int index);
    extern mjData* getMuJoCoData(int index);
    // Guards the mjData above. The physics step holds it; another thread (the viewer) must hold it for every
    // MuJoCo call that takes the mjData: even mjv_updateScene writes to its work area.
    extern std::mutex& getMuJoCoDataMutex();
}
#endif
