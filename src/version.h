// Riptide - version information. Bump these for every build you hand out, and add a CHANGELOG.md entry.
// Riptide is an all-in-one GTA VI story-mode menu, built on Kerosene 0.13.0-alpha (ACDevkit, MIT): everything in
// Kerosene, plus Superhuman, Hulk Mode, Builder Mode, the Fun tab, Auto Drive's own driver and more.
// The KEROSENE_* macro names are kept so the code that came from Kerosene reads the same.
// src/Kerosene.rc includes this file too: the version info Windows shows for Riptide.asi comes from here.
#ifndef RC_INVOKED  // the resource compiler reads only the #defines
#pragma once
#endif

#define KEROSENE_NAME           "Riptide"
#define KEROSENE_VERSION_MAJOR  1
#define KEROSENE_VERSION_MINOR  11
#define KEROSENE_VERSION_PATCH  0
#define KEROSENE_VERSION_TAG    ""
#define KEROSENE_VERSION_STRING "1.12.1"
#define RIPTIDE_BASED_ON        "Kerosene 0.13.0-alpha"

// The one game build every address-free native id in this plugin was checked against.
#define KEROSENE_GAME_BUILD     1794606036u      // Xbox Series 1.0.2.1 (game_scarlett_master.exe PE timestamp)
#define KEROSENE_GAME_BUILD_STR "Xbox Series 1.0.2.1"
