// Riptide: Drivetrain & Sound's in-car audio without SafetyHook. build.bat compiles this in place of vehicle_audio.cpp
// when build\safetyhook-0.7.0 isn't on the PC (Riptide's build never downloads it by itself: run
// tools\get_safetyhook.cmd once, then build again, for the real one). Drivetrain's handling, gears, launch and HUD
// all work; only the extra engine sound layers, the live wheel and dashboard reads and the turbo spool stay off.
#include "kerosene.h"
#include "drivetrain_wheelbrake.h"
#include "drivetrain_car.h"
#include "drivetrain_routes.h"
#include "drivetrain_lift_routes.h"
#include "drivetrain_wheelread.h"
namespace drive {
bool wheeldata::poll(uintptr_t, uintptr_t, uint32_t, wheeldata::Sample&) { return false; }
void sampleDashboard(uint32_t, probe::Packet&, Ms& now, bool& installed) {
    now = GetTickCount64();
    installed = false;
}
bool emitterReady() { return false; }
unsigned liftGap() { return 0; }
const char* soundState() { return "Off in this build (no SafetyHook)"; }
void effects(const Car&, float, float, float) {}
const char* turboState() { return "Off in this build"; }
void soundTick(uint32_t, bool, bool) {}
bool sound(const Car&, bool, tuning::Note) { return false; }
void shutdownSound() { wheelbrake::channel.cancel(); }
}  // namespace drive
