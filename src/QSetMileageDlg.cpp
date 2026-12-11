#include "QSetMileageDlg.h"
#include "ui_QSetMileageDlg.h"
#include "ModernWidgets.h"
#include <QButtonGroup>
#include <QTimer>
#include <QLineEdit>
#include <QGridLayout>

QSetMileageDlg::QSetMileageDlg(QMilThd *milDetect, QWidget *parent)
    : QDialog(parent), ui(new Ui::QSetMileageDlg)
{
    ui->setupUi(this);

    set_milDetect = milDetect;

    // 去掉标题栏的“?”帮助按钮，保留右上角“X”关闭按钮（所有对象类型都可退出对话框）
    Qt::WindowFlags flags = windowFlags();
    flags &= ~Qt::WindowContextHelpButtonHint;
    flags |= Qt::WindowCloseButtonHint;
    setWindowFlags(flags);

    setStyleSheet(ModernStyle::sheet() + QStringLiteral(R"QSS(
        QFrame#mileageReadout { background: #EAF1F7; border: none; border-radius: 8px; }
        QLabel[mileageValue="true"] { font-size: 26px; font-weight: bold; color: #0F172A; background: transparent; }
    )QSS"));
    buildMileageLayout();

    connect(ui->pushButton_set, &QPushButton::clicked, this, &QSetMileageDlg::on_pushButton_set);
    connect(ui->pushButton_QingLing, &QPushButton::clicked, this, &QSetMileageDlg::on_pushButton_QingLing);
    ui->pushButton_QingLing->hide();
    m_pButtonGroup = new QButtonGroup(this);
    m_pButtonGroup->setExclusive(true);
    ui->radioButton_gyk->setCheckable(true);
    ui->radioButton_pulse->setCheckable(true);
    m_pButtonGroup->addButton(ui->radioButton_gyk, 0);
    m_pButtonGroup->addButton(ui->radioButton_pulse, 1);
    applyObjectType();
    connect(m_pButtonGroup, SIGNAL(buttonClicked(QAbstractButton *)), this, SLOT(onpButtonGroupClicked(QAbstractButton *)));
    ui->lineEdit_pulse_width->setText(QString::number(g_program_setInfor.PulseWidth, 'f', 8)); // mm
    timerprogress = nullptr;
    initStart();
    adjustSize();
}

void QSetMileageDlg::buildMileageLayout()
{
    using namespace ModernWidgets;
    auto *root = page(this);
    root->addWidget(label(QStringLiteral("里程信息设置"), "pageTitle", this));
    root->addWidget(label(QStringLiteral("设备控制 / 里程设置"), "muted", this));
    auto *mode = panel(ui->groupBox);
    auto *modeRow = new QHBoxLayout;
    modeRow->addWidget(label(QStringLiteral("定位方式"), "sectionTitle", ui->groupBox));
    modeRow->addStretch();
    stylePair(ui->radioButton_pulse, ui->radioButton_gyk);
    modeRow->addWidget(ui->radioButton_gyk);
    modeRow->addWidget(ui->radioButton_pulse);
    mode->addLayout(modeRow);
    root->addWidget(ui->groupBox);

    auto addReadout = [](QVBoxLayout *layout, QLabel *caption, QLabel *value, QLabel *unit) {
        auto *frame = new QFrame;
        frame->setObjectName(QStringLiteral("mileageReadout"));
        auto *v = new QVBoxLayout(frame);
        v->setContentsMargins(12, 8, 12, 10);
        v->setSpacing(4);
        ModernWidgets::role(caption, "muted");
        ModernWidgets::role(unit, "muted");
        value->setProperty("mileageValue", true);
        value->setText(QStringLiteral("—"));
        v->addWidget(caption);
        auto *r = new QHBoxLayout;
        r->addWidget(value); r->addWidget(unit); r->addStretch();
        v->addLayout(r); layout->addWidget(frame);
    };
    auto addData = [](QGridLayout *grid, int row, QLabel *caption, QLabel *value, QLabel *unit) {
        ModernWidgets::role(caption, "muted");
        ModernWidgets::role(unit, "muted");
        value->setText(QStringLiteral("—"));
        value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        grid->addWidget(caption, row, 0);
        grid->addWidget(value, row, 1);
        grid->addWidget(unit, row, 2);
        grid->setColumnStretch(1, 1);
    };
    auto *pulse = panel(ui->groupBox_pulse);
    pulse->addWidget(label(QStringLiteral("脉冲计数里程"), "sectionTitle", ui->groupBox_pulse));
    ui->label_milUnit->setText(QStringLiteral("km"));
    ui->label_speedUnit->setText(QStringLiteral("km/h"));
    ui->label_pulseUnit_2->setText(QStringLiteral("mm"));
    addReadout(pulse, ui->label_mil, ui->lineEdit_mil, ui->label_milUnit);
    auto *pg = new QGridLayout;
    pg->setVerticalSpacing(10);
    addData(pg, 0, ui->label_speed, ui->lineEdit_speed, ui->label_speedUnit);
    addData(pg, 1, ui->label_pulse, ui->lineEdit_pulse, ui->label_pulseUnit);
    addData(pg, 2, ui->label_pulse_2, ui->lineEdit_pulse_width, ui->label_pulseUnit_2);
    pulse->addLayout(pg);
    auto *gyk = panel(ui->groupBox_2);
    gyk->addWidget(label(QStringLiteral("车载定位系统里程"), "sectionTitle", ui->groupBox_2));
    ui->label_mil_2->setText(QStringLiteral("实时里程 · GYK 等"));
    ui->label_milUnit_2->setText(QStringLiteral("km"));
    ui->label_milUnit_7->setText(QStringLiteral("km/h"));
    ui->label_milUnit_3->setText(QStringLiteral("km"));
    addReadout(gyk, ui->label_mil_2, ui->lineEdit_mil_gyk, ui->label_milUnit_2);
    auto *gg = new QGridLayout;
    gg->setVerticalSpacing(10);
    addData(gg, 0, ui->label_mil_7, ui->lineEdit_speed_gyk, ui->label_milUnit_7);
    addData(gg, 1, ui->label_mil_3, ui->lineEdit_mil_acc, ui->label_milUnit_3);
    gyk->addLayout(gg); gyk->addStretch();
    auto *cards = new QHBoxLayout;
    cards->setSpacing(14);
    cards->addWidget(ui->groupBox_pulse, 1);
    cards->addWidget(ui->groupBox_2, 1);
    root->addLayout(cards);

    auto *settings = panel(ui->groupBox_set);
    settings->addWidget(label(QStringLiteral("起止里程设置"), "sectionTitle", ui->groupBox_set));
    auto *fields = new QHBoxLayout;
    auto addField = [fields](QLabel *caption, QLineEdit *edit, QLabel *unit, const QString &placeholder) {
        auto *v = new QVBoxLayout;
        v->addWidget(caption);
        auto *r = new QHBoxLayout;
        edit->setMinimumHeight(40);
        edit->setPlaceholderText(placeholder);
        unit->setText(QStringLiteral("km"));
        ModernWidgets::role(unit, "muted");
        r->addWidget(edit, 1); r->addWidget(unit);
        v->addLayout(r); fields->addLayout(v, 1);
    };
    ui->lineEdit_smil->setStyleSheet(QStringLiteral("QLineEdit { background: white; font-size: 18px; }"));
    ui->lineEdit_emil->setStyleSheet(QStringLiteral("QLineEdit { background: white; font-size: 18px; }"));
    addField(ui->label_smil, ui->lineEdit_smil, ui->label_smil_unit, QStringLiteral("请输入起始里程"));
    addField(ui->label_emil, ui->lineEdit_emil, ui->label_mil_emil_unit, QStringLiteral("请输入终止里程"));
    settings->addLayout(fields);
    styleButton(ui->pushButton_set, true);
    ui->pushButton_set->setMinimumWidth(120);
    auto *actions = new QHBoxLayout;
    actions->addStretch(); actions->addWidget(ui->pushButton_set);
    settings->addLayout(actions);
    root->addWidget(ui->groupBox_set);
    setMinimumWidth(760);
    setTabOrder(ui->radioButton_gyk, ui->radioButton_pulse);
    setTabOrder(ui->radioButton_pulse, ui->lineEdit_smil);
    setTabOrder(ui->lineEdit_smil, ui->lineEdit_emil);
    setTabOrder(ui->lineEdit_emil, ui->pushButton_set);
}

QSetMileageDlg::~QSetMileageDlg()
{
    delete ui;
}

// 根据 g_program_setInfor.ObjectType 设置默认里程模式（只改默认选中项，其他控件显示/可用状态与其他类型一致）
// 无砟轨道：默认选中“使用脉冲计数里程”；其他类型：默认选中“使用车载定位系统里程”
void QSetMileageDlg::applyObjectType()
{
    const bool isGD = (g_program_setInfor.ObjectType == QStringLiteral("无砟轨道"));
    if (isGD)
    {
        ui->radioButton_pulse->setChecked(true);
        m_milMode = 1;
    }
    else
    {
        ui->radioButton_gyk->setChecked(true);
        m_milMode = 0;
    }
    ModernWidgets::setPairSelection(ui->radioButton_pulse, ui->radioButton_gyk, m_milMode);
}

void QSetMileageDlg::initStart()
{
    set_milDetect->SetDevNum(g_program_setInfor.Pci1784Num, g_program_setInfor.PulseWidth);
    set_milDetect->InitMil();
    set_milDetect->InitDiDo(g_program_setInfor.Pci1784Num);
    timerprogress = new QTimer(this); // 新建定时器
    connect(timerprogress, SIGNAL(timeout()), this, SLOT(timerUpDateprogress()));
    timerprogress->setInterval(100);
    timerprogress->start();

    set_milDetect->StartCount();
}
void QSetMileageDlg::setMilDir(QString strMilDir)
{
    m_setMilDir = strMilDir.trimmed() == QStringLiteral("减小")
                      ? QStringLiteral("减小") : QStringLiteral("增加");
}
void QSetMileageDlg::timerUpDateprogress()
{
    MILEAGEINFORSTRUCT ms = set_milDetect->GetMileageInfor();
    double dtmp = ms.fMileage / 1000;
    ui->lineEdit_mil->setText(QString::number(dtmp, 'f', 6));           // 里程，单位是公里
    ui->lineEdit_speed->setText(QString::number(ms.fSpeed, 'f', 2));    // 速度,公里/小时
    ui->lineEdit_pulse->setText(QString::number(ms.iPulseCount, 10));   //
    ui->lineEdit_mil_gyk->setText(QString::number(m_dmil_GYK, 'f', 3)); //
    ui->lineEdit_speed_gyk->setText(QString::number(m_dspeed_GYK, 10)); //
    if (m_setMilDir == QStringLiteral("减小"))
    {
        m_dmil_GYK_Cor = m_dmil_GYK - ms.fMileage / 1000;
    }
    else
    {
        m_dmil_GYK_Cor = m_dmil_GYK + ms.fMileage / 1000;
    }

    ui->lineEdit_mil_acc->setText(QString::number(m_dmil_GYK_Cor, 'f', 3)); //

    emit Mil_time_signals(ms.fMileage, ms.fSpeed);
    //	ui->lineEdit_inc_dec->setText(QString::number(ms.uiIncOrDec, 10));
    // 	if (ms.uiIncOrDec == 0)
    // 	{
    // 		ui->lineEdit_inc_dec->setText(QStringLiteral("增加、正转"));
    // 	}
    // 	else if (ms.uiIncOrDec == 1)
    // 	{
    // 		ui.lineEdit_inc_dec->setText(QStringLiteral("减小、反转"));
    // 	}

    //	ui.lineEdit_P_N->setText(QString::number(ms.uiPositiveOrNegative, 10));

    // 	if (ms.uiPositiveOrNegative == 0)
    // 	{
    // 		ui.uiPositiveOrNegative->setText(QStringLiteral("正数"));
    // 	}
    // 	else if (ms.uiPositiveOrNegative == 1)
    // 	{
    // 		ui.uiPositiveOrNegative->setText(QStringLiteral("负数"));
    // 	}
}
void QSetMileageDlg::onpButtonGroupClicked(QAbstractButton *button)
{
    const int id = m_pButtonGroup->id(button);
    if (id != 0 && id != 1) return;
    m_milMode = id;
    ModernWidgets::setPairSelection(ui->radioButton_pulse, ui->radioButton_gyk, m_milMode);
}

void QSetMileageDlg::on_pushButton_set()
{
    QString ss = ui->lineEdit_smil->text();
    QString ee = ui->lineEdit_emil->text();
    // 无砟轨道：起止里程未填写时只关闭对话框，避免空值被当成0写入
    if (g_program_setInfor.ObjectType == QStringLiteral("无砟轨道") &&
        (ss.trimmed().isEmpty() || ee.trimmed().isEmpty()))
    {
        this->hide();
        return;
    }
    emit Mil_over_signals(ss, ee);
    this->hide();
}

void QSetMileageDlg::on_pushButton_QingLing()
{
    set_milDetect->SetZero();
}