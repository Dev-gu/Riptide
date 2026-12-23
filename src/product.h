// Which mod this source is built as. Riptide by default; build.bat in superhuman/ defines SUPERHUMAN_MOD and builds
// Superhuman.asi, the same powers without the rest of the menu.
#pragma once
#ifdef SUPERHUMAN_MOD
#define PRODUCT "Superhuman"
#define PRODUCT_W L"Superhuman"
#define PRODUCT_CAPS "SUPERHUMAN"
#define PRODUCT_LOGO "superhuman-logo.png"
#define PRODUCT_W_LOGO L"superhuman-logo.png"
#else
#define PRODUCT "Riptide"
#define PRODUCT_W L"Riptide"
#define PRODUCT_CAPS "RIPTIDE"
#define PRODUCT_LOGO "riptide-logo.png"
#define PRODUCT_W_LOGO L"riptide-logo.png"
#endif
