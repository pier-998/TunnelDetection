#pragma once
#include <mutex>

// 主线程保存范围、连接线程读取相机配置、显示线程出洞写 XML 共用此锁。
// 持锁时不进行相机 I/O、不显示对话框。
namespace RuntimeConfig {
inline std::mutex& mutex() {
    static std::mutex lock;
    return lock;
}
struct Limits {
    int exposureMin, exposureMax, gainMin, gainMax;
    double brightnessMin, brightnessMax;

    template<class Camera> static Limits from(const Camera& c) {
        return {c.ExposureTimeMin, c.ExposureTimeMax, c.GainMin, c.GainMax,
                c.AutoBrightnessMin, c.AutoBrightnessMax};
    }
    template<class Camera> void apply(Camera& c) const {
        c.ExposureTimeMin = exposureMin;
        c.ExposureTimeMax = exposureMax;
        c.GainMin = gainMin;
        c.GainMax = gainMax;
        c.AutoBrightnessMin = brightnessMin;
        c.AutoBrightnessMax = brightnessMax;
    }
    bool valid() const {
        return exposureMin > 0 && exposureMin <= exposureMax && gainMin <= gainMax &&
               brightnessMin >= 1 && brightnessMax <= 254 && brightnessMax >= brightnessMin + 1.0;
    }
    bool operator==(const Limits& b) const {
        return exposureMin == b.exposureMin && exposureMax == b.exposureMax &&
               gainMin == b.gainMin && gainMax == b.gainMax &&
               brightnessMin == b.brightnessMin && brightnessMax == b.brightnessMax;
    }
};
}
