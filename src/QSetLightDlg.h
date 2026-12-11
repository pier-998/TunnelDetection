#ifndef QSETLIGHTDLG_H
#define QSETLIGHTDLG_H

#include <QDialog>
#include "Globals.h"
#include "CDiDo.h"
#include "QMilThd.h"
#include <memory>

class QPushButton;

namespace Ui {
class QSetLightDlg;
}

class QSetLightDlg : public QDialog
{
    Q_OBJECT

public:
    explicit QSetLightDlg(QMilThd *milDetect, QWidget *parent = nullptr,
                         std::unique_ptr<IDigitalOutput> output = nullptr);
    ~QSetLightDlg();

    QMilThd *set_milDetect;

    //////防水盖动作////////////////////////////////////////////////////////////////////
    //////开闭照明动作////////////////////////////////////////////////////////////////////
    void open_camera_light(int icamNum);
    void close_camera_light(int icamNum);

    //////1761卡每个通道继电器指示灯////////////////////////////////////////////////////////////////////
    void setLED(QLabel *label, int color, int size);
    QLabel *label_led[MAXCAMNUM];
    void freshLedStatus();

    void get1761xuhao();

public slots:
    void pushButton_openGaizieSlot();
    void pushButton_closeGaiziSlot();
    void pushButton_GD_openzhaomingSlot();
    void pushButton_GD_closemingzhaoSlot();

    void open_zhaoming_Slots();
    void close_zhaoming_Slots();

    void open_all_camera_lights();
    void close_all_camera_lights();


private:
    std::unique_ptr<IDigitalOutput> m_output;
    bool m_outputReady = false;
    enum class CoverState { Idle, Preparing, Moving, Settling, Fault };
    CoverState m_coverState = CoverState::Idle;
    bool m_coverOpen = false;
    int m_coverDurationMs = 0;
    QTimer* m_coverTimer = nullptr;
    QLabel* m_controlStatus = nullptr;
    QPushButton *m_lightOn[MAXCAMNUM] = {};
    QPushButton *m_lightOff[MAXCAMNUM] = {};
    bool ensureOutputReady();
    bool updateOutput(unsigned char setBits, unsigned char clearBits, const QString& action);
    void setCameraLights(unsigned char mask, bool on);
    void startCover(bool open);
    void advanceCover();
    void finishCover(const QString& error = QString());
    void showControlError(const QString& action, const QString& error);
    void setControlStatus(const QString& text, const char* state);
    Ui::QSetLightDlg *ui;
};

#endif // QSETLIGHTDLG_H
