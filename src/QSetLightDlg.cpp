#include "QSetLightDlg.h"
#include "ui_QSetLightDlg.h"
#include "AcquisitionControl.h"
#include "ModernWidgets.h"
#include "CameraUiHelper.h"
#include <limits>

#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QSizePolicy>
#include <QTimer>
#include <QVBoxLayout>

namespace {
// 保留旧 setLED 接口的兼容参数，新版标签不使用直径。
constexpr int kLedDiameter = 18;
}

QSetLightDlg::QSetLightDlg(QMilThd *milDetect, QWidget *parent,
                           std::unique_ptr<IDigitalOutput> output)
    : QDialog(parent), m_output(output ? std::move(output) : std::make_unique<CDiDo>()),
      ui(new Ui::QSetLightDlg)
{
    ui->setupUi(this);
    setStyleSheet(ModernStyle::sheet());
    set_milDetect = milDetect;
    for (int i = 0; i < MAXCAMNUM; ++i) label_led[i] = nullptr;
    setWindowTitle(QStringLiteral("照明与防水盖控制"));
    resize(900, 510);
    using ModernWidgets::label;
    using ModernWidgets::stylePair;
    auto *root = ModernWidgets::page(this);
    root->addWidget(label(QStringLiteral("照明与防水盖"), "pageTitle", this));
    root->addWidget(label(QStringLiteral("设备控制  /  照明管理"), "muted", this));
    auto *top = new QHBoxLayout;
    top->setSpacing(14);
    auto panel = [&](QGroupBox *box, const QString &title, const QString &hint, QPushButton *on, QPushButton *off) {
        auto *v = ModernWidgets::panel(box);
        v->addWidget(label(title, "sectionTitle", box));
        if (!hint.isEmpty()) v->addWidget(label(hint, "muted", box));
        auto *r = new QHBoxLayout; r->setSpacing(8);
        stylePair(on, off);
        r->addWidget(on); r->addWidget(off); r->addStretch(); v->addLayout(r);
        top->addWidget(box, 1);
    };
    panel(ui->groupBox_fangshuigai, QStringLiteral("防水盖控制"), QString(), ui->pushButton_openGaizi, ui->pushButton_closeGaizi);
    const bool gdEnabled = g_program_setInfor.onoff1784 != 0;
    panel(ui->groupBox_gdLight, QStringLiteral("无砟轨道小车照明"), gdEnabled ? QStringLiteral("小车照明操作") : QStringLiteral("当前配置未启用"), ui->pushButton_GD_openzhaoming, ui->pushButton_GD_closemingzhao);
    root->addLayout(top);
    ui->pushButton_GD_openzhaoming->setEnabled(gdEnabled);
    ui->pushButton_GD_closemingzhao->setEnabled(gdEnabled);
    connect(ui->pushButton_openGaizi, &QPushButton::clicked, this, &QSetLightDlg::pushButton_openGaizieSlot);
    connect(ui->pushButton_closeGaizi, &QPushButton::clicked, this, &QSetLightDlg::pushButton_closeGaiziSlot);
    connect(ui->pushButton_GD_openzhaoming, &QPushButton::clicked, this, &QSetLightDlg::pushButton_GD_openzhaomingSlot);
    connect(ui->pushButton_GD_closemingzhao, &QPushButton::clicked, this, &QSetLightDlg::pushButton_GD_closemingzhaoSlot);
    auto *cam = ModernWidgets::panel(ui->groupBox_light);
    auto *header = new QHBoxLayout;
    header->addWidget(label(QStringLiteral("相机照明控制"), "sectionTitle", ui->groupBox_light));
    header->addStretch();
    stylePair(ui->pushButton_openAllLights, ui->pushButton_closeAllLights);
    header->addWidget(ui->pushButton_openAllLights); header->addWidget(ui->pushButton_closeAllLights);
    cam->addLayout(header);
    auto *grid = new QGridLayout; grid->setSpacing(10);
    const int count = qBound(0, int(g_program_setInfor.CameraNumber), int(MAXCAMNUM));
    const int columns = count > 4 ? 3 : 2;
    for (int i = 0; i < count; ++i) {
        auto *tile = ModernWidgets::tile(ui->groupBox_light);
        auto *v = new QVBoxLayout(tile); v->setContentsMargins(12, 10, 12, 10); v->setSpacing(9);
        auto *r = new QHBoxLayout;
        QString name = g_cameraInfor[i].Name.trimmed();
        auto *n = label(CameraUiHelper::displayName(name), "sectionTitle", tile);
        n->setToolTip(name); r->addWidget(n); r->addStretch();
        label_led[i] = ModernWidgets::chip(tile);
        const bool supported = AcquisitionControl::lightBit(i) != 0;
        setLED(label_led[i], supported ? 4 : 5, kLedDiameter); r->addWidget(label_led[i]); v->addLayout(r);
        auto *buttons = new QHBoxLayout;
        auto *on = new QPushButton(QStringLiteral("开启照明"), tile);
        auto *off = new QPushButton(QStringLiteral("关闭照明"), tile);
        stylePair(on, off);
        m_lightOn[i] = on; m_lightOff[i] = off;
        on->setObjectName(QString::number(i)); off->setObjectName(QString::number(i));
        on->setEnabled(supported); off->setEnabled(supported);
        connect(on, &QPushButton::clicked, this, &QSetLightDlg::open_zhaoming_Slots);
        connect(off, &QPushButton::clicked, this, &QSetLightDlg::close_zhaoming_Slots);
        buttons->addWidget(on); buttons->addWidget(off); v->addLayout(buttons);
        grid->addWidget(tile, i / columns, i % columns);
    }
    if (count <= 0) cam->addWidget(label(QStringLiteral("当前未配置相机"), "muted", ui->groupBox_light));
    cam->addLayout(grid); root->addWidget(ui->groupBox_light);
    const bool hasLights = AcquisitionControl::lightMask(g_program_setInfor.CameraNumber) != 0;
    ui->pushButton_openAllLights->setEnabled(hasLights); ui->pushButton_closeAllLights->setEnabled(hasLights);
    connect(ui->pushButton_openAllLights, &QPushButton::clicked, this, &QSetLightDlg::open_all_camera_lights);
    connect(ui->pushButton_closeAllLights, &QPushButton::clicked, this, &QSetLightDlg::close_all_camera_lights);
    root->addStretch();
    m_controlStatus = ModernWidgets::feedback(this);
    setControlStatus(QStringLiteral("就绪"), "idle");
    root->addWidget(m_controlStatus);

    m_coverTimer = new QTimer(this);
    m_coverTimer->setObjectName(QStringLiteral("coverActionTimer"));
    m_coverTimer->setSingleShot(true);
    m_coverTimer->setTimerType(Qt::PreciseTimer);
    connect(m_coverTimer, &QTimer::timeout, this, &QSetLightDlg::advanceCover);
    ensureOutputReady();
    freshLedStatus();
}

QSetLightDlg::~QSetLightDlg()
{
    m_coverTimer->stop();
    if (m_coverState != CoverState::Idle)
    {
        // 先断电，待继电器释放后再恢复方向。
        if (m_output->UpdateBits(0, 0x80))
        {
            Sleep(1000);
            if (!m_output->UpdateBits(0, 0x04))
                qCritical() << "Cover direction reset failed:" << m_output->LastError();
        }
        else qCritical() << "Cover power-off failed:" << m_output->LastError();
    }
    delete ui;
}

bool QSetLightDlg::ensureOutputReady()
{
    if (m_outputReady) return true;
    m_outputReady = m_output->InitDiDo(g_program_setInfor.Pci1761Num);
    if (!m_outputReady) showControlError(QStringLiteral("初始化照明/防水盖控制卡"), m_output->LastError());
    return m_outputReady;
}

void QSetLightDlg::setControlStatus(const QString& text, const char* state)
{
    if (!m_controlStatus) return;
    ModernStyle::setChip(m_controlStatus, text, state);
}

void QSetLightDlg::showControlError(const QString& action, const QString& error)
{
    const QString message = QStringLiteral("%1失败（PCI-1761 设备号 %2）：%3")
                                .arg(action).arg(g_program_setInfor.Pci1761Num).arg(error);
    setControlStatus(message, "error");
    qWarning().noquote() << message;
}

bool QSetLightDlg::updateOutput(unsigned char setBits, unsigned char clearBits, const QString& action)
{
    if (!ensureOutputReady()) return false;
    if (m_output->UpdateBits(setBits, clearBits)) return true;
    showControlError(action, m_output->LastError());
    return false;
}

//////防水盖动作：同一事件线程顺序执行，禁止多个开/关动作交叠。/////////////
void QSetLightDlg::pushButton_openGaizieSlot() { startCover(true); }
void QSetLightDlg::pushButton_closeGaiziSlot() { startCover(false); }

void QSetLightDlg::startCover(bool open)
{
    if (m_coverState == CoverState::Preparing || m_coverState == CoverState::Moving ||
        m_coverState == CoverState::Settling) return;
    const int seconds = g_program_setInfor.UncoverTime;
    if (seconds <= 0 || seconds > std::numeric_limits<int>::max() / 1000)
    {
        showControlError(QStringLiteral("防水盖动作"), QStringLiteral("Config.xml 的 UncoverTime 必须为有效正整数（秒）"));
        return;
    }
    if (!ensureOutputReady()) return;
    m_coverState = CoverState::Preparing;
    m_coverOpen = open;
    ModernWidgets::setPairSelection(ui->pushButton_openGaizi, ui->pushButton_closeGaizi, open ? 1 : 0);
    m_coverDurationMs = seconds * 1000;
    ui->pushButton_openGaizi->setEnabled(false);
    ui->pushButton_closeGaizi->setEnabled(false);
    // 即使前次异常退出留下 R7 上电，也先断电并等待释放后再选方向。
    if (!updateOutput(0, 0x80, QStringLiteral("防水盖断电")))
    {
        finishCover(m_controlStatus->text());
        return;
    }
    setControlStatus(open ? QStringLiteral("正在打开防水盖…") : QStringLiteral("正在关闭防水盖…"), "busy");
    m_coverTimer->start(1000);
}

void QSetLightDlg::advanceCover()
{
    if (m_coverState == CoverState::Preparing)
    {
        // 开盖接通 R2，关盖明确断开 R2，然后才允许接通 R7。
        if (!updateOutput(m_coverOpen ? 0x04 : 0, m_coverOpen ? 0 : 0x04,
                          QStringLiteral("防水盖方向设置")) ||
            !updateOutput(0x80, 0, QStringLiteral("防水盖上电")))
        {
            finishCover(m_controlStatus->text());
            return;
        }
        m_coverState = CoverState::Moving;
        m_coverTimer->start(m_coverDurationMs);
    }
    else if (m_coverState == CoverState::Moving)
    {
        if (!updateOutput(0, 0x80, QStringLiteral("防水盖动作结束断电")))
        {
            finishCover(m_controlStatus->text());
            return;
        }
        m_coverState = CoverState::Settling;
        m_coverTimer->start(1000);
    }
    else if (m_coverState == CoverState::Settling)
    {
        if (!updateOutput(0, 0x04, QStringLiteral("防水盖方向恢复")))
            finishCover(m_controlStatus->text());
        else finishCover();
    }
}

void QSetLightDlg::finishCover(const QString& error)
{
    m_coverTimer->stop();
    QString finalError = error;
    if (!error.isEmpty())
    {
        // 出错仍尝试断电；未确认断电时不能切换电机极性。
        if (!m_output->UpdateBits(0, 0x80))
            finalError += QStringLiteral("；防水盖断电失败，请检查控制卡和电源：%1").arg(m_output->LastError());
    }
    m_coverState = CoverState::Idle;
    if (!finalError.isEmpty())
    {
        // 方向保持原状；下次请求必须先确认 R7 断电后再设置 R2。
        setControlStatus(finalError, "error");
        m_coverState = CoverState::Fault;
        ModernWidgets::setPairSelection(ui->pushButton_openGaizi, ui->pushButton_closeGaizi, -1);
    }
    else
    {
        setControlStatus(QStringLiteral("防水盖控制指令执行完成"), "ok");
    }
    ui->pushButton_openGaizi->setEnabled(true);
    ui->pushButton_closeGaizi->setEnabled(true);
}

//////开闭照明动作：一次掩码更新，仅修改配置范围内的照明位。/////////////
void QSetLightDlg::setCameraLights(unsigned char mask, bool on)
{
    if (!mask) return;
    const QString action = on ? QStringLiteral("打开相机照明") : QStringLiteral("关闭相机照明");
    if (updateOutput(on ? mask : 0, on ? 0 : mask, action))
    {
        if (m_coverState == CoverState::Idle)
        {
            setControlStatus(action + QStringLiteral("指令执行完成"), "ok");
        }
        freshLedStatus();
    }
    else {
        freshLedStatus();
    }
}
void QSetLightDlg::open_all_camera_lights()
{
    setCameraLights(AcquisitionControl::lightMask(g_program_setInfor.CameraNumber), true);
}
void QSetLightDlg::close_all_camera_lights()
{
    setCameraLights(AcquisitionControl::lightMask(g_program_setInfor.CameraNumber), false);
}

void QSetLightDlg::open_zhaoming_Slots()
{
    // 取得相机序号
    QObject *object = QObject::sender();
    QPushButton *push_button = qobject_cast<QPushButton *>(object);
    QString object_name = push_button->objectName();
    int iChl_num = object_name.toInt();
    open_camera_light(iChl_num);
}
void QSetLightDlg::open_camera_light(int icamNum)
{
    if (icamNum < 0 || icamNum >= g_program_setInfor.CameraNumber || icamNum >= MAXCAMNUM) return;
    setCameraLights(AcquisitionControl::lightBit(icamNum), true);
}
void QSetLightDlg::close_zhaoming_Slots()
{
    // 取得相机序号
    QObject *object = QObject::sender();
    QPushButton *push_button = qobject_cast<QPushButton *>(object);
    QString object_name = push_button->objectName();
    int iChl_num = object_name.toInt();
    close_camera_light(iChl_num);
}
void QSetLightDlg::close_camera_light(int icamNum)
{
    if (icamNum < 0 || icamNum >= g_program_setInfor.CameraNumber || icamNum >= MAXCAMNUM) return;
    setCameraLights(AcquisitionControl::lightBit(icamNum), false);
}

//////无砟轨道小车开闭照明动作////////////////////////////////////////////////////////////////////
void QSetLightDlg::pushButton_GD_openzhaomingSlot()
{
    set_milDetect->JieTongCmd(QMilThd::A_Camera01_20_21_R3_0x08); // 相机1
    set_milDetect->JieTongCmd(QMilThd::A_Camera02_23_24_R4_0x10); // 相机2
    set_milDetect->JieTongCmd(QMilThd::A_Camera03_25_26_R5_0x20); // 相机3
    set_milDetect->JieTongCmd(QMilThd::A_Camera04_27_28_R6_0x40); // 相机4
    ModernWidgets::setPairSelection(ui->pushButton_GD_openzhaoming, ui->pushButton_GD_closemingzhao, 1);
}
void QSetLightDlg::pushButton_GD_closemingzhaoSlot()
{
    set_milDetect->DuankaiCmd(QMilThd::A_Camera01_20_21_R3_0x08); // 相机1
    set_milDetect->DuankaiCmd(QMilThd::A_Camera02_23_24_R4_0x10); // 相机2
    set_milDetect->DuankaiCmd(QMilThd::A_Camera03_25_26_R5_0x20); // 相机3
    set_milDetect->DuankaiCmd(QMilThd::A_Camera04_27_28_R6_0x40); // 相机4
    ModernWidgets::setPairSelection(ui->pushButton_GD_openzhaoming, ui->pushButton_GD_closemingzhao, 0);
}

////1761卡每个通道继电器指示灯//////////////////////////////////////////////////////////////////////
// 该函数将label控件变成一个圆形指示灯，需要指定颜色color以及直径size
// color 0:grey 1:red 2:green 3:yellow
// size  单位是像素
void QSetLightDlg::setLED(QLabel *label, int color, int size)
{
    if (!label) return;
    Q_UNUSED(size);
    ModernWidgets::role(label, "chip");
    switch (color) {
    case 0: ModernWidgets::lightChip(label, false); break;
    case 1: ModernStyle::setChip(label, QStringLiteral("故障"), "error"); break;
    case 2: ModernWidgets::lightChip(label, true); break;
    case 3: ModernStyle::setChip(label, QStringLiteral("回读失败"), "warn"); break;
    case 5: ModernStyle::setChip(label, QStringLiteral("未接线"), "idle"); break;
    default: ModernStyle::setChip(label, QStringLiteral("未知"), "idle"); break;
    }
}

void QSetLightDlg::freshLedStatus()
{
    unsigned char portData = 0;
    const bool ok = m_outputReady && m_output->ReadValue(portData);
    if (m_outputReady && !ok) showControlError(QStringLiteral("照明状态回读"), m_output->LastError());
    int supported = 0, enabled = 0;
    for (int i = 0; i < MAXCAMNUM; ++i) {
        if (!label_led[i]) continue;
        const auto bit = AcquisitionControl::lightBit(i);
        if (bit) { ++supported; if (ok && (portData & bit)) ++enabled; }
        ModernWidgets::setPairSelection(m_lightOn[i], m_lightOff[i], ok && bit ? ((portData & bit) ? 1 : 0) : -1);
        setLED(label_led[i], !bit ? 5 : !m_outputReady ? 4 : !ok ? 3 : (portData & bit) ? 2 : 0, kLedDiameter);
    }
    ModernWidgets::setPairSelection(ui->pushButton_openAllLights, ui->pushButton_closeAllLights,
        !ok || !supported ? -1 : enabled == supported ? 1 : enabled == 0 ? 0 : -1);
}

//////////////////////////////////////////////////////////////////////////
void QSetLightDlg::get1761xuhao()
{
    if (auto* hardware = dynamic_cast<CDiDo*>(m_output.get())) hardware->get1761xuhao();
}

