#pragma once

#include <QString>
#include <windows.h>

// 数字输出接口，照明与防水盖共用同一端口；允许无硬件回归测试。
class IDigitalOutput
{
public:
    virtual ~IDigitalOutput() = default;
    virtual BOOL InitDiDo(int deviceNumber) = 0;
    virtual BOOL UpdateBits(unsigned char setBits, unsigned char clearBits) = 0;
    virtual BOOL ReadValue(unsigned char& value) = 0;
    virtual QString LastError() const = 0;
};
