#include "QShowThd.h"
#include <QCoreApplication>
#include <iostream>

// 使用真实 QShowThd 控制流程和假相机；无需相机、采集卡或触发信号。
program_set_struct g_program_setInfor;
std::atomic<bool> g_autoBrightnessEnabled{false};

class FakeCamera : public ICamera
{
public:
    double exposure = 40.0, gain = 2.0;
    int writes = 0, reads = 0, begins = 0, ends = 0;
    bool failWrite = false, failRead = false, ignoreWrite = false;
    bool ConnectCamera() override { return true; }
    void StopCamera() override {}
    BOOL DestroyObjects() override { return TRUE; }
    void StartAcquisition() override {}
    void StopAcquisition() override {}
    BOOL IsSave() override { return FALSE; }
    BOOL GetSaveDeqData(pPICTUREIMAGESTRUCT) override { return FALSE; }
    BOOL IsShowII() override { return FALSE; }
    BOOL GetShowDeqDataII(unsigned char*, int) override { return FALSE; }
    BOOL SetExpTime(double value) override { ++writes; if (failWrite) return FALSE; if (!ignoreWrite) exposure = value; return TRUE; }
    BOOL SetCamGain(double value) override { ++writes; if (failWrite) return FALSE; if (!ignoreWrite) gain = value; return TRUE; }
    BOOL GetExpTime(double& value) override { ++reads; value = exposure; return !failRead; }
    BOOL GetCamGain(double& value) override { ++reads; value = gain; return !failRead; }
    BOOL GetCamFreg(double& value) override { value = 10000.0; return TRUE; }
    BOOL SetCamFreg(double) override { return TRUE; }
    BOOL BeginSoftwareAutoBrightness() override { ++begins; return TRUE; }
    void EndSoftwareAutoBrightness() override { ++ends; }
    _int64 get_ImgDeqShow_Size() override { return 0; }
    _int64 get_ImgDeqSave_Size() override { return 0; }
};

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    int failures = 0;
    auto check = [&](bool ok, const char* message) {
        if (!ok) { ++failures; std::cerr << "FAIL: " << message << '\n'; }
    };
    g_program_setInfor.CameraNumber = 2;
    FakeCamera first, second;
    ICamera* cameras[MAXCAMNUM]{};
    cameras[0] = &first; cameras[1] = &second;
    CAMERAINFORSTRUCT info[MAXCAMNUM];
    for (int i = 0; i < 2; ++i)
    {
        info[i].Name = QString("test%1").arg(i);
        info[i].ExposureTimeMin = 5; info[i].ExposureTimeMax = 200;
        info[i].GainMin = 0; info[i].GainMax = 6;
        info[i].ImageWidth = 8; info[i].ImageHeight = 1;
        info[i].PictureHeight = MAXFRAME; info[i].iSizeFrame = 8;
    }
    QShowThd show(nullptr);
    show.setCamera(cameras, info);
    for (int sample = 0; sample < 3; ++sample)
    {
        show.m_tunnelExposure[0].observe(true, 20.0, 0.0);
        show.m_tunnelExposure[1].observe(true, 30.0, 1.0);
    }
    show.enterAutoBrightnessMode();
    auto scene = [&](TunnelExposurePhase phase, unsigned mask, unsigned session) {
        show.setAutoExposureContext({phase, mask, session});
        show.syncAutoExposureContext();
    };
    scene(TunnelExposurePhase::Hold, 0, 0);
    check(first.exposure == 20.0 && first.gain == 0.0 && second.exposure == 30.0 && second.gain == 1.0,
          "outside must apply each camera's tunnel exposure and gain");
    const int outsideWrites = first.writes, outsideReads = first.reads;
    for (int i = 0; i < 20; ++i) show.updateAutoBrightness();
    check(first.writes == outsideWrites && first.reads == outsideReads,
          "outside dark images must not trigger any AE parameter I/O");

    scene(TunnelExposurePhase::Adjust, 1, 1);
    show.updateAutoBrightness(); show.updateAutoBrightness();
    check(first.exposure == 20.0, "first two queued/cross-portal packets must not change the preset");
    show.updateAutoBrightness();
    check(first.exposure > 20.0 && second.exposure == 30.0,
          "only the active camera should resume adjustment inside");
    const double adjustedExposure = first.exposure;
    scene(TunnelExposurePhase::Learn, 1, 1);
    check(first.exposure == adjustedExposure, "entering the learning zone must not reapply an older preset");
    scene(TunnelExposurePhase::Adjust, 1, 1);
    check(first.exposure == adjustedExposure, "exit guard must disable learning without jumping exposure");
    scene(TunnelExposurePhase::Hold, 0, 1);
    check(first.exposure == 20.0 && first.gain == 0.0,
          "outside must restore the learned pair rather than the last exit pair");

    scene(TunnelExposurePhase::Learn, 1, 2);
    for (int i = 0; i < 5; ++i) show.updateAutoBrightness();
    scene(TunnelExposurePhase::Hold, 0, 2);
    check(first.exposure == 20.0 && show.m_tunnelExposure[0].exposure(0) == 20.0,
          "a short unsettled tunnel must not replace the previous stable preset");
    scene(TunnelExposurePhase::Learn, 1, 3);
    check(first.exposure == 20.0, "the next tunnel must start with the preserved preset");

    show.leaveAutoBrightnessMode();
    check(first.exposure == 40.0 && first.gain == 2.0 && second.exposure == 40.0 && second.gain == 2.0,
          "manual mode must restore the values captured before auto mode");
    check(first.ends == 1 && second.ends == 1, "manual mode must restore hardware auto overrides");
    show.enterAutoBrightnessMode();
    scene(TunnelExposurePhase::Hold, 0, 3);
    check(first.exposure == 20.0, "tunnel memory must survive a manual/auto toggle");

    first.failRead = true;
    scene(TunnelExposurePhase::Learn, 3, 4);
    check(!show.m_autoReady[0] && show.m_autoReady[1] && show.m_tunnelExposure[0].exposure(0) == 20.0,
          "preset read failure must disable only that camera and preserve its memory");
    first.failRead = false;
    show.leaveAutoBrightnessMode();

    first.ignoreWrite = true;
    show.enterAutoBrightnessMode();
    scene(TunnelExposurePhase::Hold, 0, 4);
    check(!show.m_autoReady[0] && show.m_autoReady[1],
          "a successful SDK call with unchanged readback must not be accepted as a restored preset");
    first.ignoreWrite = false;
    show.leaveAutoBrightnessMode();

    scene(TunnelExposurePhase::Continuous, 3, 5);
    show.enterAutoBrightnessMode();
    show.syncAutoExposureContext();
    show.updateAutoBrightness();
    check(first.exposure > 40.0, "non-tunnel continuous AE must keep its original behavior");
    show.leaveAutoBrightnessMode();

    first.failRead = true;
    const int endsBefore = first.ends;
    show.enterAutoBrightnessMode();
    check(!show.m_autoReady[0] && first.ends == endsBefore + 1,
          "failed initialization must immediately restore the hardware auto override");
    first.failRead = false;
    show.leaveAutoBrightnessMode();

    show.setCamera(cameras, info);
    check(show.m_tunnelExposure[0].hasValue(), "reconnecting the same camera must preserve its learned preset");
    info[0].Name = QStringLiteral("replacement");
    show.setCamera(cameras, info);
    check(!show.m_tunnelExposure[0].hasValue() && show.m_tunnelExposure[1].hasValue(),
          "a replacement camera must not inherit another camera's preset");
    show.startThd();
    show.stopThd();
    check(!show.genOrgThreads.joinable(), "stopping display must join its worker before camera teardown");

    if (failures == 0) std::cout << "TunnelAutoExposureSelfTest: PASS\n";
    return failures == 0 ? 0 : 1;
}
