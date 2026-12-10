#include "QSetLightDlg.h"
#include "ui_QSetLightDlg.h"
#include "AcquisitionControl.h"
#include <limits>

QSetLightDlg::QSetLightDlg(QMilThd *milDetect, QWidget *parent,
                           std::unique_ptr<IDigitalOutput> output)
    : QDialog(parent), m_output(output ? std::move(output) : std::make_unique<CDiDo>()),
      ui(new Ui::QSetLightDlg)
{
    ui->setupUi(this);

    set_milDetect = milDetect;
    for (int i = 0; i < MAXCAMNUM; i++)
    {
        label_led[i] = NULL;
    }

    // 界面整体是上下结构
    QVBoxLayout *fullLayout = new QVBoxLayout();
    fullLayout->setContentsMargins(20, 20, 20, 20);
    fullLayout->setSpacing(20); // 上下边距

    // 1.上边是Hlayout,防水盖设置
    ui->upLayout->setContentsMargins(20, 20, 20, 20);
    ui->upLayout->setSpacing(20); // 上下边距

    ui->pushButton_openGaizi->setMinimumWidth(260);
    ui->pushButton_openGaizi->setMinimumHeight(80);
    ui->pushButton_openGaizi->setProperty("variant", "primary");
    connect(ui->pushButton_openGaizi, &QPushButton::clicked, this, &QSetLightDlg::pushButton_openGaizieSlot);
    ui->upLayout->addWidget(ui->pushButton_openGaizi);

    ui->pushButton_closeGaizi->setMinimumWidth(260);
    ui->pushButton_closeGaizi->setMinimumHeight(80);
    connect(ui->pushButton_closeGaizi, &QPushButton::clicked, this, &QSetLightDlg::pushButton_closeGaiziSlot);
    ui->upLayout->addWidget(ui->pushButton_closeGaizi);
    ui->upLayout->addStretch(1);

    ui->pushButton_GD_openzhaoming->setMinimumWidth(260);
    ui->pushButton_GD_openzhaoming->setMinimumHeight(80);
    ui->pushButton_GD_openzhaoming->setProperty("variant", "primary");
    connect(ui->pushButton_GD_openzhaoming, &QPushButton::clicked, this, &QSetLightDlg::pushButton_GD_openzhaomingSlot);
    ui->upLayout->addWidget(ui->pushButton_GD_openzhaoming);
    ui->upLayout->addStretch(1);

    ui->pushButton_GD_closemingzhao->setMinimumWidth(260);
    ui->pushButton_GD_closemingzhao->setMinimumHeight(80);
    connect(ui->pushButton_GD_closemingzhao, &QPushButton::clicked, this, &QSetLightDlg::pushButton_GD_closemingzhaoSlot);
    ui->upLayout->addWidget(ui->pushButton_GD_closemingzhao);
    ui->upLayout->addStretch(1);
    if (g_program_setInfor.onoff1784 == 0)
    {
        ui->pushButton_GD_openzhaoming->setEnabled(false);
        ui->pushButton_GD_closemingzhao->setEnabled(false);
    }
    else if (g_program_setInfor.onoff1784 == 1)
    {
        ui->pushButton_GD_openzhaoming->setEnabled(true);
        ui->pushButton_GD_closemingzhao->setEnabled(true);
    }

    ui->groupBox_fangshuigai->setLayout(ui->upLayout);
    fullLayout->addWidget(ui->groupBox_fangshuigai);

    // 2.中间是Hlayout,分4段，看相机数量
    ui->downLayout->setContentsMargins(20, 20, 20, 20);
    ui->downLayout->setSpacing(20); // 上下边距
    for (int i = 0; i < g_program_setInfor.CameraNumber && i < MAXCAMNUM; i++)
    {
        // gridlayout，每个相机的照明控制
        QGridLayout *Layout_cam = new QGridLayout();
        Layout_cam->setContentsMargins(0, 0, 0, 0);
        Layout_cam->setContentsMargins(20, 20, 20, 20);
        Layout_cam->setSpacing(20); // 上下边距

        // 相机名称
        QString strshow = QStringLiteral("相机：");
        int CPos = g_cameraInfor[i].Name.indexOf('C', 0);
        strshow += g_cameraInfor[i].Name.mid(0, CPos);

        QLabel *label_cn = new QLabel(strshow);
        Layout_cam->addWidget(label_cn, 0, 0);
        label_cn->setAlignment(Qt::AlignCenter);

        QPushButton *open_zhaoming = new QPushButton(QStringLiteral("打开照明"));
        open_zhaoming->setObjectName(QString::number(i, 10));
        connect(open_zhaoming, &QPushButton::clicked, this, &QSetLightDlg::open_zhaoming_Slots);
        Layout_cam->addWidget(open_zhaoming, 1, 0, 1, 2);
        open_zhaoming->setMinimumWidth(120);
        open_zhaoming->setMinimumHeight(40);
        open_zhaoming->setProperty("variant", "primary");

        QPushButton *close_zhaoming = new QPushButton(QStringLiteral("关闭照明"));
        close_zhaoming->setObjectName(QString::number(i, 10));
        connect(close_zhaoming, &QPushButton::clicked, this, &QSetLightDlg::close_zhaoming_Slots);
        Layout_cam->addWidget(close_zhaoming, 2, 0, 1, 2);
        close_zhaoming->setMinimumWidth(120);
        close_zhaoming->setMinimumHeight(40);

        if (AcquisitionControl::lightBit(i) == 0)
        {
            open_zhaoming->setEnabled(false);
            close_zhaoming->setEnabled(false);
            open_zhaoming->setToolTip(QStringLiteral("当前 PCI-1761 仅接线支持前 6 路相机照明"));
        }

        // led
        QString strled = strshow;
        strled += ("led");
        label_led[i] = new QLabel(strled);
        Layout_cam->addWidget(label_led[i], 0, 1);
        label_led[i]->setAlignment(Qt::AlignCenter);
        setLED(label_led[i], 0, 40); // 回读成功前不显示为开启。
        ui->downLayout->addLayout(Layout_cam, 1);
    }

    ui->groupBox_light->setLayout(ui->downLayout);
    fullLayout->addWidget(ui->groupBox_light);

    // 3.一键照明控制，两个按钮整体居中，宽度和单通道按钮保持一致。
    QHBoxLayout *allLightLayout = new QHBoxLayout(ui->groupBox_allLight);
    allLightLayout->setContentsMargins(10, 20, 10, 20);
    allLightLayout->setSpacing(0);
    const int columnCount = std::max(2, g_program_setInfor.CameraNumber);
    if (columnCount > 2)
    {
        allLightLayout->addStretch(columnCount - 2);
    }
    for (QPushButton *button : {ui->pushButton_openAllLights, ui->pushButton_closeAllLights})
    {
        QVBoxLayout *buttonLayout = new QVBoxLayout();
        buttonLayout->setContentsMargins(30, 0, 30, 0);
        button->setMinimumSize(120, 40);
        if (button == ui->pushButton_openAllLights)
            button->setProperty("variant", "primary");
        buttonLayout->addWidget(button);
        allLightLayout->addLayout(buttonLayout, 2);
    }
    if (columnCount > 2)
    {
        allLightLayout->addStretch(columnCount - 2);
    }
    connect(ui->pushButton_openAllLights, &QPushButton::clicked,
            this, &QSetLightDlg::open_all_camera_lights);
    connect(ui->pushButton_closeAllLights, &QPushButton::clicked,
            this, &QSetLightDlg::close_all_camera_lights);
    ui->groupBox_allLight->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    fullLayout->addWidget(ui->groupBox_allLight);

    m_controlStatus = new QLabel(this);
    m_controlStatus->setObjectName(QStringLiteral("lightControlStatus"));
    m_controlStatus->setWordWrap(true);
    fullLayout->addWidget(m_controlStatus);
    this->setLayout(fullLayout);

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

void QSetLightDlg::showControlError(const QString& action, const QString& error)
{
    const QString message = QStringLiteral("%1失败（PCI-1761 设备号 %2）：%3")
                                .arg(action).arg(g_program_setInfor.Pci1761Num).arg(error);
    m_controlStatus->setStyleSheet(QStringLiteral("color: red;"));
    m_controlStatus->setText(message);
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
    m_coverDurationMs = seconds * 1000;
    ui->pushButton_openGaizi->setEnabled(false);
    ui->pushButton_closeGaizi->setEnabled(false);
    // 即使前次异常退出留下 R7 上电，也先断电并等待释放后再选方向。
    if (!updateOutput(0, 0x80, QStringLiteral("防水盖断电")))
    {
        finishCover(m_controlStatus->text());
        return;
    }
    m_controlStatus->setStyleSheet(QString());
    m_controlStatus->setText(open ? QStringLiteral("正在打开防水盖…") : QStringLiteral("正在关闭防水盖…"));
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
        m_controlStatus->setStyleSheet(QStringLiteral("color: red;"));
        m_controlStatus->setText(finalError);
        m_coverState = CoverState::Fault;
    }
    else
    {
        m_controlStatus->setStyleSheet(QString());
        m_controlStatus->setText(QStringLiteral("防水盖控制指令执行完成（请确认实际位置）"));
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
            m_controlStatus->setStyleSheet(QString());
            m_controlStatus->setText(action + QStringLiteral("指令执行完成"));
        }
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
}
void QSetLightDlg::pushButton_GD_closemingzhaoSlot()
{
    set_milDetect->DuankaiCmd(QMilThd::A_Camera01_20_21_R3_0x08); // 相机1
    set_milDetect->DuankaiCmd(QMilThd::A_Camera02_23_24_R4_0x10); // 相机2
    set_milDetect->DuankaiCmd(QMilThd::A_Camera03_25_26_R5_0x20); // 相机3
    set_milDetect->DuankaiCmd(QMilThd::A_Camera04_27_28_R6_0x40); // 相机4
}

////1761卡每个通道继电器指示灯//////////////////////////////////////////////////////////////////////
// 该函数将label控件变成一个圆形指示灯，需要指定颜色color以及直径size
// color 0:grey 1:red 2:green 3:yellow
// size  单位是像素
void QSetLightDlg::setLED(QLabel *label, int color, int size)
{
    // 将label中的文字清空
    label->setText("");
    // 先设置矩形大小
    // 如果ui界面设置的label大小比最小宽度和高度小，矩形将被设置为最小宽度和最小高度；
    // 如果ui界面设置的label大小比最小宽度和高度大，矩形将被设置为最大宽度和最大高度；
    QString min_width = QString("min-width: %1px;").arg(size);             // 最小宽度：size
    QString min_height = QString("min-height: %1px;").arg(size);           // 最小高度：size
    QString max_width = QString("max-width: %1px;").arg(size);             // 最小宽度：size
    QString max_height = QString("max-height: %1px;").arg(size);           // 最小高度：size
                                                                           // 再设置边界形状及边框
    QString border_radius = QString("border-radius: %1px;").arg(size / 2); // 边框是圆角，半径为size/2
    QString border = QString("border:1px solid black;");                   // 边框为1px黑色
                                                                           // 最后设置背景颜色
    QString background = "background-color:";
    switch (color)
    {
    case 0:
        // 灰色
        background += "rgb(190,190,190)";
        break;
    case 1:
        // 红色
        background += "rgb(255,0,0)";
        break;
    case 2:
        // 绿色
        background += "rgb(0,255,0)";
        break;
    case 3:
        // 黄色
        background += "rgb(255,255,0)";
        break;
    default:
        break;
    }

    const QString SheetStyle = min_width + min_height + max_width + max_height + border_radius + border + background;
    label->setStyleSheet(SheetStyle);
}
void QSetLightDlg::freshLedStatus()
{
    // 读回1761状态，刷新led状态
    unsigned char portData = 0;
    if (!m_outputReady) return;
    if (!m_output->ReadValue(portData))
    {
        showControlError(QStringLiteral("照明状态回读"), m_output->LastError());
        for (int i = 0; i < MAXCAMNUM; ++i)
            if (label_led[i]) setLED(label_led[i], 3, 40);
        return;
    }

    int i0 = portData >> (0) & 1;
    int i1 = portData >> (1) & 1;
    int i2 = portData >> (2) & 1;
    int i3 = portData >> (3) & 1; // 第1个相机
    int i4 = portData >> (4) & 1; // 第2个相机
    int i5 = portData >> (5) & 1; // 第3个相机
    int i6 = portData >> (6) & 1; // 第4个相机
    int i7 = portData >> (7) & 1;

    // 第1个相机,0:grey 1:red 2:green 3:yellow
    if (label_led[0] != NULL)
    {
        if (i3 == 1)
            setLED(label_led[0], 2, 40);
        else if (i3 == 0)
            setLED(label_led[0], 0, 40);
    }

    // 第2个相机,0:grey 1:red 2:green 3:yellow
    if (label_led[1] != NULL)
    {
        if (i4 == 1)
            setLED(label_led[1], 2, 40);
        else if (i4 == 0)
            setLED(label_led[1], 0, 40);
    }

    // 第3个相机,0:grey 1:red 2:green 3:yellow
    if (label_led[2] != NULL)
    {
        if (i5 == 1)
            setLED(label_led[2], 2, 40);
        else if (i5 == 0)
            setLED(label_led[2], 0, 40);
    }

    // 第4个相机,0:grey 1:red 2:green 3:yellow
    if (label_led[3] != NULL)
    {
        if (i6 == 1)
            setLED(label_led[3], 2, 40);
        else if (i6 == 0)
            setLED(label_led[3], 0, 40);
    }

    // 第5、6个相机分别使用R0、R1，与单通道开关的映射一致。
    if (label_led[4] != NULL)
    {
        setLED(label_led[4], i0 ? 2 : 0, 40);
    }
    if (label_led[5] != NULL)
    {
        setLED(label_led[5], i1 ? 2 : 0, 40);
    }
}

//////////////////////////////////////////////////////////////////////////
void QSetLightDlg::get1761xuhao()
{
    if (auto* hardware = dynamic_cast<CDiDo*>(m_output.get())) hardware->get1761xuhao();
}