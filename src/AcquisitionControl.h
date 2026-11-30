#pragma once

// PCI-1761 的相机照明通道按 Config.xml 中 camera01... 的槽位排列。
// R2/R7 专用于防水盖，任何照明操作都不能修改这两位。
namespace AcquisitionControl {
constexpr unsigned char lightBit(int slot)
{
    constexpr unsigned char bits[] = {0x08, 0x10, 0x20, 0x40, 0x01, 0x02};
    return slot >= 0 && slot < 6 ? bits[slot] : 0;
}
constexpr unsigned char lightMask(int configuredCount)
{
    unsigned char mask = 0;
    for (int i = 0; i < configuredCount && i < 6; ++i) mask |= lightBit(i);
    return mask;
}
} // namespace AcquisitionControl
