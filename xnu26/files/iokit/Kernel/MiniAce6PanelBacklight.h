#pragma once

// PLQ110 AA605: the stock slider at 0% reads back 0x0008 from DCS 0x52 while the panel is on.
constexpr unsigned kAce6PanelDbvNormalMin = 0x008;
// AA605 P 7 A0020, OnePlusOSS sm8750 b8d60e4, dsi-panel-AA605-P-7-A0020-dsc-cmd.dtsi.
constexpr unsigned kAce6PanelDbvNormalMax = 0xdbb;
constexpr unsigned kAce6PanelDbvMax = 0xffe;
constexpr unsigned kAce6PanelDbvDefault = 0x666;
