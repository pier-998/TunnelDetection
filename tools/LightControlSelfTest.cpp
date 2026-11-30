#include "QSetLightDlg.h"
#include "AcquisitionControl.h"
#include <QApplication>
#include <QElapsedTimer>
#include <functional>
#include <iostream>
#include <limits>

class FakeOutput : public IDigitalOutput
{
public:
    struct Write { unsigned char before, after, set, clear; };
    unsigned char value = 0;
    bool initOk = true, failNext = false;
    int deviceNumber = -1, attempts = 0, failAtAttempt = -1;
    bool applyBeforeFailure = false;
    std::vector<Write> writes;
    BOOL InitDiDo(int number) override { deviceNumber = number; return initOk; }
    BOOL ReadValue(unsigned char& data) override { data = value; return TRUE; }
    QString LastError() const override { return QStringLiteral("simulated device failure"); }
    BOOL UpdateBits(unsigned char set, unsigned char clear) override
    {
        ++attempts;
        const bool failure = failNext || attempts == failAtAttempt;
        failNext = false;
        if (failure && !applyBeforeFailure) return FALSE;
        const auto after = static_cast<unsigned char>((value & ~clear) | set);
        writes.push_back({value, after, set, clear});
        value = after;
        return !failure;
    }
};

static bool waitUntil(const std::function<bool()>& done, int timeoutMs = 4500)
{
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < timeoutMs)
    {
        QCoreApplication::processEvents();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return done();
}

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    int failures = 0;
    auto check = [&](bool passed, const char* message) {
        if (!passed) { ++failures; std::cerr << "FAIL: " << message << '\n'; }
    };
    g_program_setInfor.onoff1784 = 0;
    g_program_setInfor.Pci1761Num = 3;

    // 穷举端口初值：实际对话框只允许修改配置槽位，额外连接的相机不在控制范围内。
    const unsigned char expectedMasks[] = {0, 0x08, 0x18, 0x38, 0x78, 0x79, 0x7b};
    for (int count = 0; count <= 6; ++count)
    {
        g_program_setInfor.CameraNumber = count;
        auto output = std::make_unique<FakeOutput>();
        auto* port = output.get();
        QSetLightDlg dialog(nullptr, nullptr, std::move(output));
        check(port->deviceNumber == 3, "must use configured PCI-1761 device number");
        for (int initial = 0; initial <= 255; ++initial)
        {
            port->value = static_cast<unsigned char>(initial);
            dialog.open_all_camera_lights();
            check(port->value == (initial | expectedMasks[count]), "one-click open modified an unrelated relay");
            port->value = static_cast<unsigned char>(initial);
            dialog.close_all_camera_lights();
            check(port->value == (initial & ~expectedMasks[count]), "one-click close modified an unrelated relay");
        }
        const int attempts = port->attempts;
        dialog.open_camera_light(count);
        dialog.close_camera_light(count);
        dialog.open_camera_light(-1);
        check(port->attempts == attempts, "single-channel calls must reject unconfigured slots");
    }
    check(AcquisitionControl::lightMask(10) == 0x7b, "unsupported slots must never include cover relays");

    g_program_setInfor.CameraNumber = 4;
    g_program_setInfor.UncoverTime = 1;
    auto output = std::make_unique<FakeOutput>();
    auto* port = output.get();
    QSetLightDlg dialog(nullptr, nullptr, std::move(output));
    auto* openButton = dialog.findChild<QPushButton*>(QStringLiteral("pushButton_openGaizi"));
    auto* closeButton = dialog.findChild<QPushButton*>(QStringLiteral("pushButton_closeGaizi"));
    auto* status = dialog.findChild<QLabel*>(QStringLiteral("lightControlStatus"));
    check(openButton && closeButton && status, "control widgets must exist");
    if (!openButton || !closeButton || !status) return 1;
    port->value = 0x03; // 额外两路照明已打开；所有防水盖操作必须保留它们。
    port->writes.clear();
    dialog.pushButton_openGaizieSlot();
    check(!openButton->isEnabled() && !closeButton->isEnabled(), "cover buttons must be disabled during movement");
    const int attempts = port->attempts;
    dialog.pushButton_closeGaiziSlot();
    dialog.pushButton_openGaizieSlot();
    check(port->attempts == attempts, "overlapping cover actions must be ignored");
    dialog.open_all_camera_lights();
    check(port->value == 0x7b, "lights must preserve cover direction/power during preparation");
    check(waitUntil([&] { return (port->value & 0x84) == 0x84; }), "opening must select R2 then energize R7");
    dialog.close_all_camera_lights();
    check(port->value == 0x87, "one-click close must preserve powered cover and extra channels");
    check(waitUntil([&] { return openButton->isEnabled(); }), "opening must finish after configured duration");
    check(port->value == 0x03, "opening completion must release R7/R2 and preserve lights");

    port->value = 0xff; // 模拟上次异常遗留方向/电源，关闭必须先断电再明确设置关闭方向。
    port->writes.clear();
    dialog.pushButton_closeGaiziSlot();
    check(port->value == 0x7f, "closing must cut power before changing direction");
    check(waitUntil([&] { return (port->value & 0x80) != 0; }), "closing must energize motor");
    check((port->value & 0x04) == 0, "closing must explicitly select close polarity");
    check(waitUntil([&] { return closeButton->isEnabled(); }), "closing must finish");
    check(port->value == 0x7b, "closing must preserve all light relays");
    for (const auto& write : port->writes)
    {
        check((write.set & 0x7b) == 0 && (write.clear & 0x7b) == 0,
              "cover operations must never write light bits");
        if ((write.before ^ write.after) & 0x04)
            check(((write.before | write.after) & 0x80) == 0,
                  "direction must never switch while power is on");
    }

    for (int invalidDuration : {0, -1, std::numeric_limits<int>::max()})
    {
        g_program_setInfor.UncoverTime = invalidDuration;
        const int before = port->attempts;
        dialog.pushButton_openGaizieSlot();
        check(before == port->attempts && status->text().contains(QStringLiteral("UncoverTime")),
              "invalid cover duration must be rejected without relay writes");
    }
    g_program_setInfor.UncoverTime = 1;
    port->failNext = true;
    const auto before = port->value;
    dialog.open_all_camera_lights();
    check(port->value == before && status->text().contains(QStringLiteral("失败")),
          "light output failure must be reported");
    port->failNext = true;
    dialog.pushButton_openGaizieSlot();
    check(status->text().contains(QStringLiteral("失败")) && openButton->isEnabled() && !(port->value & 0x80),
          "cover failure must report the error and attempt power off");

    // 初始化失败不得静默操作；修好设备后允许再次初始化。
    auto failedOutput = std::make_unique<FakeOutput>();
    auto* failedPort = failedOutput.get();
    failedPort->initOk = false;
    QSetLightDlg failedDialog(nullptr, nullptr, std::move(failedOutput));
    failedDialog.open_all_camera_lights();
    check(failedPort->attempts == 0, "failed initialization must prevent output writes");
    failedPort->initOk = true;
    failedDialog.open_all_camera_lights();
    check(failedPort->value == 0x78, "manual retry must recover after initialization failure");

    // 覆盖每一个动作阶段的失败，包括写入已生效、回读却失败的情况。
    for (int step = 1; step <= 5; ++step)
    {
        auto stageOutput = std::make_unique<FakeOutput>();
        auto* stagePort = stageOutput.get();
        stagePort->value = 0x79;
        stagePort->failAtAttempt = step;
        stagePort->applyBeforeFailure = true;
        QSetLightDlg stageDialog(nullptr, nullptr, std::move(stageOutput));
        auto* stageButton = stageDialog.findChild<QPushButton*>(QStringLiteral("pushButton_openGaizi"));
        auto* stageStatus = stageDialog.findChild<QLabel*>(QStringLiteral("lightControlStatus"));
        stageDialog.pushButton_openGaizieSlot();
        check(waitUntil([&] { return stageButton->isEnabled(); }), "failed cover action must finish");
        check(stageStatus->text().contains(QStringLiteral("失败")), "stage failure must remain visible");
        check((stagePort->value & 0x80) == 0, "stage failure must attempt to cut cover power");
        check((stagePort->value & 0x7b) == 0x79, "stage failure must preserve camera lights");
    }

    if (!failures) std::cout << "PASS: configured light isolation, cover sequencing, overlap and failure handling\n";
    return failures ? 1 : 0;
}
