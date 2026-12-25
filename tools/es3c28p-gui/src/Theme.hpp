#pragma once

#include <QString>

// Dark theme colors and stylesheet, matching the ES3C28P web page.
namespace Theme {

// Colors used in code as well as in the stylesheet.
inline constexpr const char* kAccent = "#ff7a45";
inline constexpr const char* kLine = "#272b37";

// Stylesheet for the whole window. Apply it once to QApplication.
QString styleSheet();

} // namespace Theme
