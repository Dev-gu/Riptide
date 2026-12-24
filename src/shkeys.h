// The buttons of Superhuman's flight and fighting (shkeys.cpp, 1.21.2).
#pragma once
#include <cstdint>
#include <string>

namespace shkeys {
enum Act { Fly, Speed, Boost, Up, Down, Grab, Swing, Through, Hammer, LetGo, Laser, Attack, Smash, Clap, Dash, StrengthSwitch, FlightSwitch, LockSwitch, Count };
void poll(double now);    // every frame, right after the menu had its look at the buttons
bool down(int a);
bool pressed(int a);      // it went down since the last time this was asked: one caller for each
float keyDown(int a);     // 0 or 1
float padDown(int a);     // 0 to 1 on a trigger
int key(int a);
int pad(int a);
bool own(int a);          // the controller button is one you picked, not the default
bool ownKey(int a);
uint32_t padBit(int a);   // its XInput bit (0: none, or a trigger)
std::string text(int a);  // "E / A twice"
void defaults();
void tick(bool blocked);  // every frame: the on / off switches
int menu();               // the Hotkeys page (made the first time)
}  // namespace shkeys
