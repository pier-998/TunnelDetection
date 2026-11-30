#include "AutoExposureController.h"
#include "TunnelExposureMemory.h"

#include <cmath>
#include <iostream>
#include <vector>

namespace
{
bool near(double actual, double expected, double tolerance)
{
    return std::abs(actual - expected) <= tolerance;
}

int require(bool condition, const char* message)
{
    if (condition) return 0;
    std::cerr << "FAIL: " << message << '\n';
    return 1;
}
}

int main()
{
    int failures = 0;
    constexpr int width = 200;
    constexpr int height = 200;

    AutoExposureController controller;
    controller.configure(92.0, 108.0, 0.08, 5.0);

    std::vector<unsigned char> image(width * height, 50);
    auto result = controller.adjust(image.data(), height, width, 1,
                                    10.0, 1.0, 5.0, 30.0, 1.0, 3.0);
    failures += require(result.valid && result.changed, "dark image must request an adjustment");
    failures += require(near(result.brightness, 50.0, 0.01), "uniform brightness measurement");
    failures += require(result.exposure > 10.0 && near(result.gain, 1.0, 0.001),
                        "dark image must increase exposure before gain");

    controller.reset();
    std::fill(image.begin(), image.end(), 200);
    result = controller.adjust(image.data(), height, width, 1,
                               20.0, 3.0, 5.0, 30.0, 1.0, 3.0);
    failures += require(result.gain < 3.0 && near(result.exposure, 20.0, 0.001),
                        "bright image must remove gain before reducing exposure");

    controller.reset();
    result = controller.adjust(image.data(), height, width, 1,
                               20.0, 1.0, 5.0, 30.0, 1.0, 3.0);
    failures += require(near(result.gain, 1.0, 0.001) && result.exposure < 20.0,
                        "bright image at minimum gain must reduce exposure");

    controller.reset();
    std::fill(image.begin(), image.end(), 100);
    // 采样栅格上的5%纯黑和5%纯白应被截尾统计剔除。
    for (int y = 0; y < height; y += 4)
    {
        for (int x = 0; x < width; x += 4)
        {
            const int sampleNumber = (y / 4) * (width / 4) + x / 4;
            if (sampleNumber < 125) image[y * width + x] = 0;
            else if (sampleNumber < 250) image[y * width + x] = 255;
        }
    }
    result = controller.adjust(image.data(), height, width, 1,
                               15.0, 1.0, 5.0, 30.0, 1.0, 3.0);
    failures += require(near(result.brightness, 100.0, 0.01) && !result.changed,
                        "trimmed mean must ignore outliers and hold inside the allowed range");

    AutoExposureController defaultRange;
    for (unsigned char accepted : {static_cast<unsigned char>(78), static_cast<unsigned char>(91),
                                   static_cast<unsigned char>(123), static_cast<unsigned char>(169)})
    {
        std::fill(image.begin(), image.end(), accepted);
        result = defaultRange.adjust(image.data(), height, width, 1,
                                     15.0, 1.0, 5.0, 30.0, 1.0, 3.0);
        failures += require(!result.changed, "all four reference brightness values must be accepted");
    }

    defaultRange.reset();
    std::fill(image.begin(), image.end(), 74);
    result = defaultRange.adjust(image.data(), height, width, 1,
                                 15.0, 1.0, 5.0, 30.0, 1.0, 3.0);
    failures += require(result.changed && result.exposure > 15.0,
                        "brightness below the default range must increase exposure");

    defaultRange.reset();
    std::fill(image.begin(), image.end(), 176);
    result = defaultRange.adjust(image.data(), height, width, 1,
                                 15.0, 1.0, 5.0, 30.0, 1.0, 3.0);
    failures += require(result.changed && result.exposure < 15.0,
                        "brightness above the default range must reduce exposure at minimum gain");

    using Phase = TunnelExposurePhase;
    failures += require(tunnelExposurePhase(9.98, 10.0, 10.1, true) == Phase::Hold,
                        "pre-roll storage before the actual portal must not enable AE");
    failures += require(tunnelExposurePhase(10.002, 10.0, 10.1, true) == Phase::Adjust &&
                        tunnelExposurePhase(10.098, 10.0, 10.1, true) == Phase::Adjust,
                        "portal images may adjust but must not replace tunnel memory");
    failures += require(tunnelExposurePhase(10.05, 10.0, 10.1, true) == Phase::Learn &&
                        tunnelExposurePhase(10.05, 10.1, 10.0, false) == Phase::Learn,
                        "interior learning must work in both travel directions");
    failures += require(tunnelExposurePhase(10.12, 10.0, 10.1, false) == Phase::Hold &&
                        tunnelExposurePhase(9.99, 10.0, 10.1, false) == Phase::Hold,
                        "reverse pre-roll and post-roll must both hold exposure");
    failures += require(tunnelExposurePhase(10.004, 10.0, 10.008, true) == Phase::Adjust &&
                        tunnelExposurePhase(10.004, 10.0, 10.008, false) == Phase::Adjust,
                        "a short tunnel consisting of portal zones must preserve previous memory");
    failures += require(tunnelExposurePhase(NAN, 10.0, 10.1, true) == Phase::Hold &&
                        tunnelExposurePhase(10.0, 10.0, 10.0, true) == Phase::Hold,
                        "invalid mileage and zero-length tunnels must not enable AE");

    TunnelExposureMemory memory, otherCamera;
    failures += require(!memory.hasValue() && memory.exposure(12.0) == 12.0,
                        "first tunnel must fall back to the manual baseline");
    memory.observe(true, 20.0, 1.0);
    memory.observe(true, 20.0, 1.0);
    failures += require(!memory.hasValue(), "two samples are not a stable tunnel preset");
    failures += require(memory.observe(true, 20.0, 1.0) && memory.hasValue(),
                        "three stable readbacks must learn exposure and gain together");
    for (int i = 0; i < 20; ++i) memory.observe(false, 150.0, 6.0);
    failures += require(memory.exposure(0) == 20.0 && memory.gain(0) == 1.0,
                        "outside, unsettled, or failed samples must not overwrite memory");
    memory.observe(true, 30.0, 2.0);
    memory.observe(true, 30.0, 2.0);
    memory.resetCandidate();
    memory.observe(true, 30.0, 2.0);
    failures += require(memory.exposure(0) == 20.0,
                        "candidate stability cannot carry across tunnel sessions");
    memory.observe(true, 30.0, 2.0);
    memory.observe(true, 30.0, 2.0);
    failures += require(memory.exposure(0) == 30.0 && !otherCamera.hasValue(),
                        "a new stable tunnel updates only its own camera memory");
    memory.observe(true, NAN, 1.0);
    memory.observe(true, 0.0, 1.0);
    failures += require(memory.exposure(0) == 30.0, "invalid readbacks must preserve memory");

    if (failures == 0)
        std::cout << "AutoExposureControllerSelfTest: PASS\n";
    return failures == 0 ? 0 : 1;
}
