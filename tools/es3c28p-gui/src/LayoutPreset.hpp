#pragma once

// Toolbar layout presets (WRAPPER-PLAN.md M3 item 1).
// Each preset says which docks are visible. Dock placement stays as it is.

enum class LayoutPreset {
    DeviceOnly,
    Demo,
    All,
};

struct DockVisibility {
    bool log = false;
    bool battery = false;
    bool sd = false;
    bool led = false;
    bool audio = false;
    bool radio = false;
};

inline DockVisibility layoutPresetDocks(LayoutPreset preset) {
    DockVisibility visible;
    switch (preset) {
    case LayoutPreset::DeviceOnly:
        break;
    case LayoutPreset::Demo:
        visible.log = true;
        visible.battery = true;
        break;
    case LayoutPreset::All:
        visible.log = true;
        visible.battery = true;
        visible.sd = true;
        visible.led = true;
        visible.audio = true;
        visible.radio = true;
        break;
    }
    return visible;
}
