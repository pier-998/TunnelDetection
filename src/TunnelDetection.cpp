#include "TunnelDetection.h"
#include "HikCamera.h"
#include "RuntimeConfigDlg.h"
#include "EquipmentPlan.h"
#include "LedgerCsv.h"
#include <QFileInfo>
#include <QSet>
#include <QCoreApplication>
#include <limits>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <QEventLoop>
#include <QScopedValueRollback>

#include <QApplication>
#include <QCloseEvent>
#include <QIcon>
#include <QToolButton>
#include "ModernStyle.h"
#include "CameraUiHelper.h"
#include <QPalette>
#include <QScrollArea>
#include <QResizeEvent>
#include <QWindow>
#include <QScreen>
#include <QFontMetrics>
#include <QTimer>
#include <functional>
#include <QKeyEvent>
#include <QApplication>
#include <QPixmap>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <vector>

namespace {
bool isTunnelRow(const tunnel_data_struct& row)
{
    return row.object_type.trimmed() == QStringLiteral("隧道");
}

const QStringList& ledgerTypes()
{
    static const QStringList names{QStringLiteral("隧道"), QStringLiteral("边坡"), QStringLiteral("声屏障")};
    return names;
}

// Recalculate after Qt has assigned the actual central viewport geometry.
class MainViewport : public QScrollArea
{
public:
    using QScrollArea::QScrollArea;
    std::function<void()> fit;
    void watchContent(QWidget *content) { content->installEventFilter(this); }
protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() == QEvent::LayoutRequest || event->type() == QEvent::FontChange ||
            event->type() == QEvent::StyleChange)
            scheduleFit();
        return QScrollArea::eventFilter(object, event);
    }
public:
    void scheduleFit()
    {
        if (pending) return;
        pending = true;
        QTimer::singleShot(0, this, [this]() {
            pending = false;
            if (fit) fit();
        });
    }
protected:
    bool viewportEvent(QEvent *event) override
    {
        const bool result = QScrollArea::viewportEvent(event);
        if (event->type() == QEvent::Resize || event->type() == QEvent::Show)
            scheduleFit();
        return result;
    }
private:
    bool pending = false;
};
}

TunnelDetection::TunnelDetection(QWidget* parent)
    : QMainWindow(parent)
    , ui(new Ui::TunnelDetection)
{
    ui->setupUi(this);

    QCoreApplication::setApplicationVersion(QStringLiteral("2.14"));
    setWindowTitle(QStringLiteral("隧道图像采集程序V2.14"));
    setWindowIcon(QIcon(":/images/app.png"));
    setStyleSheet(ModernStyle::sheet() + QStringLiteral(R"QSS(
QMainWindow#TunnelDetection QToolBar {
    background: #F8FAFC;
    spacing: 4px;
    padding: 2px 6px;
    border: none;
}
QMainWindow#TunnelDetection QToolBar QToolButton {
    min-width: 88px;
    max-width: 88px;
    min-height: 84px;
    max-height: 84px;
    padding: 2px 3px 1px 3px;
    margin: 0px;
    border: 1px solid transparent;
    border-radius: 8px;
}
QMainWindow#TunnelDetection QToolButton:hover { background: #EAF1F7; border-color: #CBD5E1; }
QMainWindow#TunnelDetection QToolButton:pressed { background: #CBD5E1; }
QWidget#cameraStatusBox {
    background: #F8FAFC;
    border: 1px solid #DCE4EE;
    border-radius: 7px;
}
QLabel#camTitle {
    color: #1E293B;
    font-weight: 600;
    padding: 0px 3px;
}
QGroupBox#mainInfoCard { background: #FFFFFF; border: 1px solid #E2E8F0; border-radius: 10px; margin-top: 0px; padding-top: 0px; }
QLabel#mainInfoTitle { color: #0F172A; background: #F1F5F9; border-radius: 6px; padding: 3px 10px; font-weight: bold; }
QPushButton[mainChoice="true"] { background: #FFFFFF; border: 1px solid #CBD5E1; border-radius: 8px; padding: 3px 8px; text-align: center; color: #334155; }
QPushButton[mainChoice="true"]:checked { background: #CBD5E1; color: #0F172A; }
QPushButton[mainChoice="true"]:hover { border-color: #94A3B8; }
QPushButton[mainChoice="true"]:disabled { color: #94A3B8; }
QLabel[mainMetric="true"] { background: #EAF1F7; color: #0F172A; border: 1px solid #E2E8F0; border-radius: 6px; font-size: 19px; font-weight: bold; padding: 1px 5px; }
QTableWidget#tableWidget { selection-background-color: #DBEAFE; selection-color: #0F172A; }
QTableWidget#tableWidget::item:selected { background-color: #DBEAFE; color: #0F172A; }
)QSS")); // 现代浅色主题（放在创建控件之前，后面按工具栏高度计算显示区域时才准确）

    m_bureau_name = QStringLiteral("路局名称");
    m_strLineName = QStringLiteral("线路名称");

    m_isBreakThd = false;
    select_tunnel_flag = true;
    save_start_flag = true;
    save_stop_flag = true;
    m_count = 0;
    myflg = true;

    icow_table_interval = 9;
    icow_table_result = 10;
    icow_table_smil = 11;
    icow_table_emil = 12;

    ReadDefaultPara();
    LineEdit_GD_smil = NULL;
    LineEdit_GD_emil = NULL;

    for (int i = 0; i < MAXCAMNUM; i++)
    {
        // 相机初始状态
        g_isConnect[i] = false; // 未连接
        g_isShow[i] = true;     // 只显示
        g_isSave[i].store(false); // 先不存储

        m_pSaveImg[i] = NULL;
        m_pCamera[i] = NULL;
    }

    createActions();   // 动作
    createMenus();     // 菜单
    createToolbars();  // 工具栏
    createStatusBar(); // 状态栏

    // 查找配置文件
    if (!FindIniFile())
    {
        // 生成，读入
        DefaultIniFile();
    }
    if (!LoadIniFile()) {
        g_program_setInfor.CoverControlMode = -1;
        QMessageBox::warning(this, QStringLiteral("配置读取失败"),
            QStringLiteral("无法完整读取 Config.xml，已禁用防水盖输出。请检查配置后重启。"));
    }
    if (g_program_setInfor.ObjectType == QStringLiteral("无砟轨道"))
    {
        m_idx = 0;
    }
    else
    {
        m_idx = -1;
    }

    QRect mRect;
    mRect = QGuiApplication::primaryScreen()->geometry();
    qDebug() << "width:" << mRect.width() << "  height:" << mRect.height();

    // 主界面整体是上中下结构
    QVBoxLayout *fullLayout = new QVBoxLayout();
    fullLayout->setContentsMargins(2, 2, 2, 2);
    fullLayout->setSizeConstraint(QLayout::SetMinimumSize);  // 对话框左右边距10
    fullLayout->setSpacing(8); // 上下边距

    // 最上边是Hlayout,大按钮
    QHBoxLayout *upupLayout = new QHBoxLayout();
    upupLayout->setContentsMargins(1, 1, 1, 1);  // 对话框左右边距10
    upupLayout->setSpacing(1); // 上下边距

    // 顶部相机状态：每台相机的名称、连接状态、存储状态放在同一个卡片内。
    // 卡片等比例分配宽度，避免各状态标签彼此粘连。
    QHBoxLayout *upLayout = new QHBoxLayout();
    upLayout->setContentsMargins(4, 2, 4, 2);
    upLayout->setSpacing(8);

    for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
    {
        QWidget *cameraStatusBox = new QWidget(this);
        cameraStatusBox->setObjectName("cameraStatusBox");
        cameraStatusBox->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        cameraStatusBox->setMinimumHeight(32);

        QHBoxLayout *cameraStatusLayout = new QHBoxLayout(cameraStatusBox);
        cameraStatusLayout->setContentsMargins(7, 3, 7, 3);
        cameraStatusLayout->setSpacing(6);

        QLabel *label_cn = new QLabel(CameraUiHelper::displayName(g_cameraInfor[i].Name), cameraStatusBox);
        label_cn->setToolTip(g_cameraInfor[i].Name);
        label_cn->setObjectName("camTitle");
        label_cn->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        label_cn->setMinimumWidth(82);
        label_cn->setMaximumHeight(22);

        Label_camName[i] = label_cn;

        // 连接状态
        label_isConnect[i] = new QLabel(QStringLiteral("未连接"), cameraStatusBox);
        label_isConnect[i]->setAlignment(Qt::AlignCenter);
        label_isConnect[i]->setObjectName("statusChip");
        label_isConnect[i]->setMinimumWidth(72);
        label_isConnect[i]->setMaximumHeight(22);
        ModernStyle::setChip(label_isConnect[i], QStringLiteral("未连接"), "warn");

        // 存储状态
        label_isSave[i] = new QLabel(QStringLiteral("未存储"), cameraStatusBox);
        label_isSave[i]->setAlignment(Qt::AlignCenter);
        label_isSave[i]->setObjectName("statusChip");
        label_isSave[i]->setMinimumWidth(72);
        label_isSave[i]->setMaximumHeight(22);
        ModernStyle::setChip(label_isSave[i], QStringLiteral("未存储"), "idle");

        cameraStatusLayout->addWidget(label_cn, 2);
        cameraStatusLayout->addWidget(label_isConnect[i], 1);
        cameraStatusLayout->addWidget(label_isSave[i], 1);
        upLayout->addWidget(cameraStatusBox, 1);
    }

    fullLayout->addLayout(upLayout, 0);     // stretch=0，不拉伸

    std::vector<QSize> nominalCameraSizes;
    // 中间是Hlayout,分4段，看相机数量
    QHBoxLayout *midLayout = new QHBoxLayout();
    midLayout->setContentsMargins(1, 1, 1, 1); // 对话框左右边距10
    midLayout->setSpacing(1); // 上下边距

    for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
    {
        QString strXH = QString(QStringLiteral("显示区域%1")).arg(i + 1, 0, 10);
        labelShowImg[i] = new QLabel(strXH);
        labelShowImg[i]->setObjectName("imgView");
        labelShowImg[i]->setAttribute(Qt::WA_LayoutUsesWidgetRect);
        labelShowImg[i]->setAlignment(Qt::AlignCenter);

        // 显示区域尺寸：所有对象类型共用同一套逻辑，保证一定会设置固定宽高
        // 通用规则：宽 = 屏宽/相机数 - 1，高 = 宽（2048宽的相机高 = 2倍宽）
        int iwidth = mRect.width() / g_program_setInfor.CameraNumber - 1;
        int iheigth = iwidth;
        if (g_program_setInfor.Set_show_WH == 0) // 1代表手动设置，0代表自动设置
        {
            if (g_cameraInfor[i].ImageWidth == 4096)
            {
                iheigth = iwidth;
            }
            if (g_cameraInfor[i].ImageWidth == 2048)
            {
                iheigth = iwidth * 2;
            }

            // 无砟轨道：已知的相机宽度沿用原来的比例（屏幕宽度按118份，肥东站调整过）；
            // 其他宽度不在此列，沿用上面的通用规则
            if (g_program_setInfor.ObjectType == QStringLiteral("无砟轨道"))
            {
                const int unit = mRect.width() / 118;
                if (g_cameraInfor[i].ImageWidth == 4096)
                {
                    iwidth = unit * 32;
                    iheigth = unit * 32;
                }
                else if (g_cameraInfor[i].ImageWidth == 2048)
                {
                    iwidth = unit * 16;
                    iheigth = unit * 32;
                }
                else if (g_cameraInfor[i].ImageWidth == 2688)
                {
                    iwidth = unit * 21;
                    iheigth = unit * 32;
                }
            }
        }
        else if (g_program_setInfor.Set_show_WH == 1) // 手动设置：所有对象类型都生效
        {
            iheigth = g_program_setInfor.Set_show_H;
            iwidth = g_program_setInfor.Set_show_W;
        }
        nominalCameraSizes.emplace_back(qMax(1, iwidth), qMax(1, iheigth));
        labelShowImg[i]->setFixedHeight(iheigth);
        labelShowImg[i]->setFixedWidth(iwidth);
        midLayout->addWidget(labelShowImg[i]);
    }

    fullLayout->addLayout(midLayout, 0);    // stretch=0，不拉伸

    // 下边是Hlayout,分多段
    QHBoxLayout *downLayout = new QHBoxLayout();
    downLayout->setContentsMargins(1, 1, 1, 1);  // 对话框左右边距10
    downLayout->setSpacing(1); // 上下边距

    // 下.1是行车信息设置
    // 放到QGridLayout
    QGridLayout *CamLayout1 = new QGridLayout();
    CamLayout1->setContentsMargins(0, 0, 0, 0);
    CamLayout1->setHorizontalSpacing(10);
    CamLayout1->setContentsMargins(10, 10, 10, 10);  // 对话框左右边距10
    CamLayout1->setSpacing(10); // 上下边距

    // 下.x是铁科院标识
#if 0
 	QLabel *tky_label = new QLabel();
	tky_label->setAlignment(Qt::AlignHCenter | Qt::AlignVCenter);
	QImage img("images/tky.jpg");
	tky_label->setPixmap(QPixmap::fromImage(img).scaled(tky_label->size()));//setPixelmap(QPixmap::fromImage(img));  
	tky_label->resize(tky_label->pixmap()->size());//resize(ui->label->pixmap()->size());  
	tky_label->adjustSize();
	tky_label->setScaledContents(true);
	tky_label->setMaximumHeight(70);
//	tky_label->setMaximumWidth(iwidth);
 	CamLayout1->addWidget(tky_label, 0, 0, 1, 3);
#endif

    CamLayout1->addWidget(ui->label_lineName, 0, 0);
    CamLayout1->setAlignment(Qt::AlignCenter);
    CamLayout1->addWidget(ui->lineEdit_lineName, 0, 1, 1, 2);
    CamLayout1->addWidget(ui->label_decTime, 1, 0);
    CamLayout1->addWidget(ui->lineEdit_decTime, 1, 1, 1, 2);

    CamLayout1->addWidget(ui->label_lineXB, 2, 0);
    CamLayout1->addWidget(ui->radioButton_shang, 2, 1);
    CamLayout1->addWidget(ui->radioButton_xia, 2, 2);
    connect(ui->radioButton_shang, SIGNAL(clicked()), this, SLOT(onRadioClickSlot()));
    connect(ui->radioButton_xia, SIGNAL(clicked()), this, SLOT(onRadioClickSlot()));
    ui->radioButton_shang->setCheckable(true);
    ui->radioButton_shang->setProperty("mainChoice", true);
    ui->radioButton_shang->setChecked(false);
    ui->radioButton_xia->setCheckable(true);
    ui->radioButton_xia->setProperty("mainChoice", true);
    ui->radioButton_xia->setChecked(true);
    if (m_strXB == QStringLiteral("上行"))
    {
        ui->radioButton_shang->setChecked(true);
        ui->radioButton_xia->setChecked(false);
    }
    else if (m_strXB == QStringLiteral("下行"))
    {
        ui->radioButton_shang->setChecked(false);
        ui->radioButton_xia->setChecked(true);
    }
    QButtonGroup *group1 = new QButtonGroup();
    group1->addButton(ui->radioButton_shang, 0);
    group1->addButton(ui->radioButton_xia, 1);

    CamLayout1->addWidget(ui->label_milDir, 3, 0);
    CamLayout1->addWidget(ui->radioButton_milInc, 3, 1);
    CamLayout1->addWidget(ui->radioButton_milDec, 3, 2);
    connect(ui->radioButton_milInc, SIGNAL(clicked()), this, SLOT(onmilRadioClickSlot()));
    connect(ui->radioButton_milDec, SIGNAL(clicked()), this, SLOT(onmilRadioClickSlot()));
    ui->radioButton_milInc->setCheckable(true);
    ui->radioButton_milInc->setProperty("mainChoice", true);
    ui->radioButton_milInc->setChecked(true);
    ui->radioButton_milDec->setCheckable(true);
    ui->radioButton_milDec->setProperty("mainChoice", true);
    ui->radioButton_milDec->setChecked(false);
    if (m_strMilDir == QStringLiteral("增加"))
    {
        ui->radioButton_milInc->setChecked(true);
        ui->radioButton_milDec->setChecked(false);
    }
    else if (m_strMilDir == QStringLiteral("减小"))
    {
        ui->radioButton_milInc->setChecked(false);
        ui->radioButton_milDec->setChecked(true);
    }
    QButtonGroup *group2 = new QButtonGroup();
    group2->addButton(ui->radioButton_milInc, 0);
    group2->addButton(ui->radioButton_milDec, 1);

    CamLayout1->addWidget(ui->label_chetouDir, 4, 0);
    CamLayout1->addWidget(ui->radioButton_chetouBig, 4, 1);
    CamLayout1->addWidget(ui->radioButton_chetouSmall, 4, 2);
    connect(ui->radioButton_chetouBig, SIGNAL(clicked()), this, SLOT(onchetouRadioClickSlot()));
    connect(ui->radioButton_chetouSmall, SIGNAL(clicked()), this, SLOT(onchetouRadioClickSlot()));
    ui->radioButton_chetouBig->setCheckable(true);
    ui->radioButton_chetouBig->setProperty("mainChoice", true);
    ui->radioButton_chetouBig->setChecked(true);
    ui->radioButton_chetouSmall->setCheckable(true);
    ui->radioButton_chetouSmall->setProperty("mainChoice", true);
    ui->radioButton_chetouSmall->setChecked(false);
    if (m_strChetou == QStringLiteral("大里程"))
    {
        ui->radioButton_chetouBig->setChecked(true);
        ui->radioButton_chetouSmall->setChecked(false);
    }
    else if (m_strChetou == QStringLiteral("小里程"))
    {
        ui->radioButton_chetouBig->setChecked(false);
        ui->radioButton_chetouSmall->setChecked(true);
    }
    QButtonGroup *group5 = new QButtonGroup();
    group5->addButton(ui->radioButton_chetouBig, 0);
    group5->addButton(ui->radioButton_chetouSmall, 1);

    ui->label_lineName->setMinimumWidth(70);
    ui->label_decTime->setMinimumWidth(70);
    ui->label_lineXB->setMinimumWidth(70);
    ui->label_milDir->setMinimumWidth(70);
    ui->label_chetouDir->setMinimumWidth(70);
    ui->lineEdit_lineName->setMinimumWidth(170);
    ui->lineEdit_decTime->setMinimumWidth(170);

    const int screenWidth = mRect.width();
    int CamLayout_width = qBound(300, screenWidth * 16 / 100, 360); // 下限300，保证行车信息内容显示完整
    if (g_program_setInfor.ObjectType == QStringLiteral("无砟轨道"))
    {
        CamLayout_width = qBound(300, screenWidth * 23 / 100, 330);
    }
    const int positionWidth = CamLayout_width + 20;
    const int infoCardsWidth = CamLayout_width + positionWidth;
    m_tableWidget_width = qMax(760, screenWidth - infoCardsWidth - 20);
    init_tableWidget();

    QGroupBox *CamLayout1_groupBox = new QGroupBox();
    CamLayout1_groupBox->setAlignment(Qt::AlignCenter);
    CamLayout1_groupBox->setObjectName("mainInfoCard");
    CamLayout1_groupBox->setMinimumWidth(CamLayout_width);
    // Let the actual font/DPI minimum size take precedence over nominal width.
    // 用外层布局上下加 stretch 使内部控件整体上下居中
    QVBoxLayout *wrapper1 = new QVBoxLayout();
    wrapper1->addStretch(1);
    wrapper1->addLayout(CamLayout1);
    wrapper1->addStretch(1);
    CamLayout1_groupBox->setAccessibleName(QStringLiteral("行车信息"));
    auto *CamLayout1_groupBox_title = new QLabel(QStringLiteral("行车信息"));
    CamLayout1_groupBox_title->setObjectName("mainInfoTitle");
    CamLayout1_groupBox_title->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    wrapper1->insertWidget(0, CamLayout1_groupBox_title, 0, Qt::AlignLeft);
    CamLayout1_groupBox->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    CamLayout1_groupBox->setLayout(wrapper1);

    // 下.2是位置信息设置
    QGridLayout *CamLayout2 = new QGridLayout();
    CamLayout2->setContentsMargins(15, 10, 15, 10);
    CamLayout2->setHorizontalSpacing(0);
    // 仅数值列接收剩余宽度，标签、冒号和单位按内容排布。
    CamLayout2->setColumnStretch(2, 1);
    for (QLabel *unit : {ui->label_nmilk, ui->label_spekh}) {
        unit->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        unit->setIndent(8);
    }
    CamLayout2->setVerticalSpacing(8);
    CamLayout2->setAlignment(Qt::AlignVCenter);

    // 字段名称随模式更新，冒号独立占列，保持五行对齐。
    auto addPositionLabel = [CamLayout2](QLabel *label, int row) {
        label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        auto *colon = new QLabel(QStringLiteral("："));
        colon->setContentsMargins(0, 0, 5, 0);
        colon->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        CamLayout2->addWidget(label, row, 0);
        CamLayout2->addWidget(colon, row, 1);
    };

    for (QLabel *metric : {ui->lcdNumber_nmil, ui->lcdNumber_spe})
    {
        metric->setProperty("mainMetric", true);
        metric->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        metric->setMinimumWidth(90);
        metric->setText(QStringLiteral("0"));
    }

    addPositionLabel(ui->label_nmil, 0);
    CamLayout2->addWidget(ui->lcdNumber_nmil, 0, 2);
    CamLayout2->addWidget(ui->label_nmilk, 0, 3);
    addPositionLabel(ui->label_spe, 1);
    CamLayout2->addWidget(ui->lcdNumber_spe, 1, 2);
    CamLayout2->addWidget(ui->label_spekh, 1, 3);

    // 起止里程
    QLabel *label_smil = new QLabel(QStringLiteral("起始里程"));
    LineEdit_smil = new QLineEdit;
    LineEdit_smil->setReadOnly(true);
    addPositionLabel(label_smil, 2);
    CamLayout2->addWidget(LineEdit_smil, 2, 2, 1, 2);
    QLabel *label_emil = new QLabel(QStringLiteral("终止里程"));
    LineEdit_emil = new QLineEdit;
    LineEdit_emil->setReadOnly(true);
    addPositionLabel(label_emil, 3);
    CamLayout2->addWidget(LineEdit_emil, 3, 2, 1, 2);
    Mil_over_slots(m_strStartMil, m_strEndMil);

    QLabel *label_cunchu = new QLabel(QStringLiteral("剩余/总量"));
    LineEdit_cunchu = new QLineEdit;
    LineEdit_cunchu->setReadOnly(true);
    addPositionLabel(label_cunchu, 4);
    CamLayout2->addWidget(LineEdit_cunchu, 4, 2, 1, 2);

    // 让布局按字体和样式计算行高，五行均分可用高度。
    for (int row = 0; row < 5; ++row)
        CamLayout2->setRowStretch(row, 1);

    QWidget *actWidget = new QWidget();

    actWidget->setLayout(CamLayout2);

    QHBoxLayout *myLayout = new QHBoxLayout();
    myLayout->setContentsMargins(1, 1, 1, 1);  // 对话框左右边距10
    myLayout->setSpacing(1); // 上下边距
    myLayout->addWidget(actWidget);

    QGroupBox *CamLayout2_groupBox = new QGroupBox();
    CamLayout2_groupBox->setAlignment(Qt::AlignCenter);
    CamLayout2_groupBox->setObjectName("mainInfoCard");
    CamLayout2_groupBox->setMinimumWidth(positionWidth);

    // 用外层布局上下加 stretch 使内部控件整体上下居中
    QVBoxLayout *wrapper2 = new QVBoxLayout();
    wrapper2->addStretch(1);
    wrapper2->addLayout(myLayout);
    wrapper2->addStretch(1);
    CamLayout2_groupBox->setAccessibleName(QStringLiteral("位置信息"));
    auto *CamLayout2_groupBox_title = new QLabel(QStringLiteral("位置信息"));
    CamLayout2_groupBox_title->setObjectName("mainInfoTitle");
    CamLayout2_groupBox_title->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    wrapper2->insertWidget(0, CamLayout2_groupBox_title, 0, Qt::AlignLeft);
    CamLayout2_groupBox->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    CamLayout2_groupBox->setLayout(wrapper2);

    // 将两个 GroupBox 包在同一个水平容器中，并排横放后整体居中
    QHBoxLayout *leftPanelLayout = new QHBoxLayout();
    leftPanelLayout->setContentsMargins(0, 0, 0, 0);
    leftPanelLayout->setSpacing(6);
    leftPanelLayout->addWidget(CamLayout1_groupBox, 1);
    leftPanelLayout->addWidget(CamLayout2_groupBox, 1);

    QWidget *leftPanelWidget = new QWidget();
    leftPanelWidget->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    leftPanelWidget->setLayout(leftPanelLayout);

    downLayout->addWidget(leftPanelWidget);

    // 下.3是正在检测的隧道列表
    ui->tableWidget->setMinimumWidth(360); //
    ui->tableWidget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    ui->tableWidget->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    ui->tableWidget->verticalHeader()->setVisible(false);
    ui->tableWidget->verticalHeader()->setDefaultSectionSize(30);
    ui->tableWidget->setSelectionBehavior(QAbstractItemView::SelectRows);
    ui->tableWidget->setSortingEnabled(false);
    ui->tableWidget->setEditTriggers(QAbstractItemView::NoEditTriggers);
    ui->tableWidget->setAlternatingRowColors(false);
    QPalette tablePalette = ui->tableWidget->palette();
    for (QPalette::ColorGroup group : {QPalette::Active, QPalette::Inactive})
    {
        tablePalette.setColor(group, QPalette::Highlight, QColor("#DBEAFE"));
        tablePalette.setColor(group, QPalette::HighlightedText, QColor("#0F172A"));
    }
    ui->tableWidget->setPalette(tablePalette);
    // 添加表格右键菜单
    ui->tableWidget->setContextMenuPolicy(Qt::CustomContextMenu);
    originDataTableContextMenu = new QMenu(this);
    originDataTableActionDel = new QAction(this);
    originDataTableActionDel->setText(QStringLiteral("选中该设备，进行手动采集"));
    originDataTableContextMenu->addAction(originDataTableActionDel);

    // 表格右键菜单项的信号槽连接
    connect(originDataTableContextMenu, SIGNAL(triggered(QAction *)), this, SLOT(slotMenuClicked(QAction *)));
    connect(ui->tableWidget, SIGNAL(customContextMenuRequested(const QPoint &)), this, SLOT(tableContexMenuRequested(const QPoint &)));
    downLayout->addWidget(ui->tableWidget, 1);
    if (g_program_setInfor.ObjectType == QStringLiteral("无砟轨道"))
    {
        ui->tableWidget->hide();

        QGridLayout *gdMileageLayout = new QGridLayout();
        gdMileageLayout->setContentsMargins(10, 5, 10, 5);
        gdMileageLayout->setHorizontalSpacing(8);
        gdMileageLayout->setVerticalSpacing(8);

        QLabel *label_GD_smil = new QLabel(QStringLiteral("起始里程："));
        QLabel *label_GD_emil = new QLabel(QStringLiteral("终止里程："));
        QLabel *label_GD_smil_unit = new QLabel(QStringLiteral("公里"));
        QLabel *label_GD_emil_unit = new QLabel(QStringLiteral("公里"));
        LineEdit_GD_smil = new QLineEdit(m_strStartMil);
        LineEdit_GD_emil = new QLineEdit(m_strEndMil);
        QPushButton *pushButton_GD_setStartMileage = new QPushButton(QStringLiteral("设置"));
        QPushButton *pushButton_GD_setEndMileage = new QPushButton(QStringLiteral("设置"));

        label_GD_smil->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        label_GD_emil->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        LineEdit_GD_smil->setMinimumWidth(120);
        LineEdit_GD_emil->setMinimumWidth(120);
        LineEdit_GD_smil->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        LineEdit_GD_emil->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        pushButton_GD_setStartMileage->setMinimumWidth(70);
        pushButton_GD_setEndMileage->setMinimumWidth(70);

        gdMileageLayout->addWidget(label_GD_smil, 0, 0);
        gdMileageLayout->addWidget(LineEdit_GD_smil, 0, 1);
        gdMileageLayout->addWidget(label_GD_smil_unit, 0, 2);
        gdMileageLayout->addWidget(pushButton_GD_setStartMileage, 0, 3);
        gdMileageLayout->addWidget(label_GD_emil, 1, 0);
        gdMileageLayout->addWidget(LineEdit_GD_emil, 1, 1);
        gdMileageLayout->addWidget(label_GD_emil_unit, 1, 2);
        gdMileageLayout->addWidget(pushButton_GD_setEndMileage, 1, 3);
        connect(pushButton_GD_setStartMileage, &QPushButton::clicked, this, [this]() {
            Mil_over_slots(LineEdit_GD_smil->text(), m_strEndMil);
        });
        connect(pushButton_GD_setEndMileage, &QPushButton::clicked, this, [this]() {
            Mil_over_slots(m_strStartMil, LineEdit_GD_emil->text());
        });

        QHBoxLayout *gdLayout = new QHBoxLayout();
        gdLayout->setContentsMargins(10, 0, 10, 0);
        gdLayout->setSpacing(0);

        ui->pushButton_GD_openzhaoming->setText(QStringLiteral("打开光源"));
        ui->pushButton_GD_openzhaoming->setMinimumWidth(130);
        ui->pushButton_GD_openzhaoming->setMaximumWidth(200);
        ui->pushButton_GD_openzhaoming->setMinimumHeight(56);
        ui->pushButton_GD_openzhaoming->setProperty("variant", "primary");
        ui->pushButton_GD_openzhaoming->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(ui->pushButton_GD_openzhaoming, &QPushButton::clicked, this, &TunnelDetection::pushButton_GD_openzhaomingSlot);
        gdLayout->addStretch(1);
        gdLayout->addWidget(ui->pushButton_GD_openzhaoming);
        gdLayout->addSpacing(qBound(20, screenWidth / 50, 40));

        ui->pushButton_GD_closemingzhao->setText(QStringLiteral("关闭光源"));
        ui->pushButton_GD_closemingzhao->setMinimumWidth(130);
        ui->pushButton_GD_closemingzhao->setMaximumWidth(200);
        ui->pushButton_GD_closemingzhao->setMinimumHeight(56);
        ui->pushButton_GD_closemingzhao->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(ui->pushButton_GD_closemingzhao, &QPushButton::clicked, this, &TunnelDetection::pushButton_GD_closemingzhaoSlot);
        gdLayout->addWidget(ui->pushButton_GD_closemingzhao);
        gdLayout->addStretch(1);

        QVBoxLayout *gd2Layout = new QVBoxLayout();
        gd2Layout->setContentsMargins(8, 8, 8, 8);
        gd2Layout->setSpacing(14);
        gd2Layout->addStretch(6);
        gd2Layout->addLayout(gdMileageLayout);
        gd2Layout->addLayout(gdLayout);
        gd2Layout->addStretch(4);

        QGroupBox *gd_groupBox = new QGroupBox();
        gd_groupBox->setAlignment(Qt::AlignCenter);
        gd_groupBox->setObjectName("mainInfoCard");
        const int gdPanelWidth = qBound(400, screenWidth - infoCardsWidth - 36, 650);
        gd_groupBox->setMaximumWidth(gdPanelWidth);
        gd_groupBox->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        gd_groupBox->setAccessibleName(QStringLiteral("无砟轨道小车检测控制"));
        auto *gd_groupBox_title = new QLabel(QStringLiteral("无砟轨道小车检测控制"));
        gd_groupBox_title->setObjectName("mainInfoTitle");
        gd_groupBox_title->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        gd2Layout->insertWidget(0, gd_groupBox_title, 0, Qt::AlignLeft);
        gd_groupBox->setAttribute(Qt::WA_LayoutUsesWidgetRect);
        gd_groupBox->setLayout(gd2Layout);
        downLayout->addWidget(gd_groupBox, 1);
    }

    // 下.3是限界区域
    //  	ui->graphicsView->setFixedWidth(iwidth);
    ui->graphicsView->setFixedWidth(500); // 1200是个固定数
    //	ui->graphicsView->setMinimumWidth(1200);//
    //	downLayout->addWidget(ui->graphicsView);

    // Preserve the original three rows; enforce their actual minimum sizes.
    // Isolate the bottom row in a real widget so style layout margins cannot
    // move its children into the camera row.
    QWidget *bottomPanel = new QWidget();
    bottomPanel->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    bottomPanel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    bottomPanel->setLayout(downLayout);
    ui->tableWidget->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    fullLayout->addWidget(bottomPanel, 1);
    QWidget *widget = new QWidget();
    widget->setLayout(fullLayout);
    auto *viewport = new MainViewport(this);
    viewport->setFrameShape(QFrame::NoFrame);
    viewport->setWidgetResizable(true);
    viewport->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    viewport->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    viewport->setWidget(widget);
    setCentralWidget(viewport);
    viewport->watchContent(widget);

    const bool manualSize = g_program_setInfor.Set_show_WH == 1;
    viewport->fit = [this, viewport, widget, fullLayout, upLayout, midLayout,
                     downLayout, bottomPanel, nominalCameraSizes, manualSize]() {
        if (nominalCameraSizes.empty()) return;
        widget->ensurePolished();
        for (QWidget *child : bottomPanel->findChildren<QWidget *>())
            child->ensurePolished();
        downLayout->invalidate();
        fullLayout->invalidate();
        const QMargins outer = fullLayout->contentsMargins();
        const QMargins middle = midLayout->contentsMargins();
        const int gaps = qMax(0, int(nominalCameraSizes.size()) - 1) * midLayout->spacing();
        int totalW = 0, maxH = 1;
        for (const QSize &size : nominalCameraSizes) {
            totalW += size.width();
            maxH = qMax(maxH, size.height());
        }
        // Use the real viewport, not primary-screen height or estimated toolbar height.
        const QSize available = viewport->viewport()->size();
        const int reservedH = outer.top() + outer.bottom() + middle.top() + middle.bottom()
                            + 2 * fullLayout->spacing() + upLayout->minimumSize().height()
                            + qMax(downLayout->minimumSize().height(), bottomPanel->minimumSizeHint().height())
                            + qMax(8, widget->fontMetrics().height() / 2);
        const int availableW = available.width() - outer.left() - outer.right()
                             - middle.left() - middle.right() - gaps;
        const int availableH = available.height() - reservedH;
        const double scale = manualSize ? 1.0 : qMax(0.01, qMin(
            double(qMax(1, availableW)) / qMax(1, totalW),
            double(qMax(1, availableH)) / maxH));
        for (int i = 0; i < int(nominalCameraSizes.size()); ++i) {
            const QSize base = nominalCameraSizes[i];
            const QSize target(qMax(1, int(base.width() * scale)),
                               qMax(1, int(base.height() * scale)));
            if (labelShowImg[i]->minimumSize() != target || labelShowImg[i]->maximumSize() != target)
                labelShowImg[i]->setFixedSize(target);
        }
        fullLayout->invalidate();
        fullLayout->activate();
        // Explicitly enforce the complete layout minimum, including manual
        // camera dimensions. If the viewport is smaller, scroll instead of overlap.
        const QSize required = fullLayout->minimumSize();
        if (widget->minimumSize() != required)
            widget->setMinimumSize(required);
    };
    // A DPI/screen transition may occur without a viewport resize.
    QTimer::singleShot(0, viewport, [this, viewport]() {
        if (QWindow *window = windowHandle()) {
            connect(window, &QWindow::screenChanged, viewport, [viewport](QScreen *) {
                viewport->scheduleFit();
            });
        }
        viewport->scheduleFit();
    });
    viewport->scheduleFit();

    // 定时器，系统时间
    timerprogress = new QTimer(this);
    connect(timerprogress, SIGNAL(timeout()), this, SLOT(timerUpDateprogress()));
    timerprogress->setInterval(100);
    timerprogress->start();

    // 定时器，调试状态下，模拟GYK发数
    timerprogress_gykMil = new QTimer(this);
    connect(timerprogress_gykMil, SIGNAL(timeout()), this, SLOT(timerUpDateGYKMilprogress()));
    timerprogress_gykMil->setInterval(3000); // 模拟GYK给数，1秒走20m，3秒走60m
    if (g_program_setInfor.DebugTimmerSwitch == 1)
    {
        m_dmil_GYK = g_program_setInfor.DebugStartMil; // 模拟的gyk初始里程值
        m_dmil_GYK_Cor = m_dmil_GYK;
        timerprogress_gykMil->start();
    }
    // 定时器，自动模式判断里程
    timerprogress_auto = new QTimer(this);
    connect(timerprogress_auto, SIGNAL(timeout()), this, SLOT(timerUpDateAutoModeprogress()));
    timerprogress_auto->setInterval(100);
    QApplication::instance()->installEventFilter(this);

    // 定时器，用于优化GYK里程，每10ms一次
    timerprogress_gykMil_accuracy = new QTimer(this);
    connect(timerprogress_gykMil_accuracy, SIGNAL(timeout()), this, SLOT(timerprogress_gykMil_accuracyprogress()));
    timerprogress_gykMil_accuracy->setInterval(10);
    timerprogress_gykMil_accuracy->start();

    // 定时器，硬盘容量实时更新
    timerprogress_diskcapacity = new QTimer(this);
    connect(timerprogress_diskcapacity, SIGNAL(timeout()), this, SLOT(timer_diskcapacity_progress()));
    timerprogress_diskcapacity->setInterval(1000);
    timerprogress_diskcapacity->start();

    //脉冲计数线程
    m_milDirect = NULL;
    m_milDirect = new QMilThd(this);

    //里程信息展示对话框
    pSetMileageDlg = NULL;
    pSetMileageDlg = new QSetMileageDlg(m_milDirect, this);
    pSetMileageDlg->setWindowTitle(QStringLiteral("设置里程信息对话框"));
    QObject::connect(pSetMileageDlg, SIGNAL(Mil_over_signals(QString, QString)), this, SLOT(Mil_over_slots(QString, QString)));
    QObject::connect(pSetMileageDlg, SIGNAL(Mil_time_signals(double, double)), this, SLOT(Mil_time_slots(double, double)));
    pSetMileageDlg->setMilDir(m_strMilDir);

    // 设置相机参数对话框
    pSetCameraDlg = NULL;
    pSetCameraDlg = new QSetCameraDlg(this);
    pSetCameraDlg->setWindowTitle(QStringLiteral("设置相机参数对话框"));

    // 设置照明（防水盖）开闭
    pSetLightDlg = NULL;
    pSetLightDlg = new QSetLightDlg(m_milDirect, this);
    connect(pSetLightDlg, &QSetLightDlg::equipmentMessage, this,
            [this](const QString& message, bool error) {
                statusbar->showMessage(message, error ? 0 : 12000);
                if (error) qWarning().noquote() << message;
            });
    pSetLightDlg->setWindowTitle(QStringLiteral("设置照明-防水盖开闭"));
    if (g_program_setInfor.CoverControlMode == 1)
        statusbar->showMessage(QStringLiteral("防水盖使用 ED1 双脉冲，实际位置需现场确认。"), 12000);

    // 设置程序参数对话框
    pSetParaDlg = NULL;
    pSetParaDlg = new QSetParaDlg(this);
    pSetParaDlg->setWindowTitle(QStringLiteral("设置程序参数"));
    pSetParaDlg->showInitPara();

    pRrealTimeState = NULL;

    m_QShowThd = NULL;
    m_QShowThd = new QShowThd(this);
    updateAutoExposureContext();
    // 与存储定时器独立：提前开始/延后停止存储时，仍按物理洞口控制曝光。
    QTimer* exposureContextTimer = new QTimer(this);
    connect(exposureContextTimer, &QTimer::timeout, this, &TunnelDetection::updateAutoExposureContext);
    exposureContextTimer->start(100);
    // 菜单/工具栏按钮状态联动：定时兜底刷新，保证任何路径结束采集/自动模式后按钮状态都正确
    connect(exposureContextTimer, &QTimer::timeout, this, &TunnelDetection::updateAcqActionStates);
    updateAcqActionStates();

    // 程序启动时就自动执行的功能模块
    // GYK里程获取，串口接收
    sp_gyk();

    // 连接相机
    startThd();

    if (!m_lastLedgers.isEmpty()) {
        QStringList names;
        for (const auto& file : m_lastLedgers) names << QFileInfo(file).fileName();
        if (QMessageBox::question(this, QStringLiteral("恢复设备简表"),
            QStringLiteral("是否加载上次使用的简表？\n%1").arg(names.join(QStringLiteral("\n"))),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) == QMessageBox::Yes) {
            const QStringList files = m_lastLedgers;
            loadLedgers(files, QString());
        }
    }
}

TunnelDetection::~TunnelDetection()
{
    delete ui; 
}

/////获取本地参数文件/////////////////////////////////////////////////////////////////////
void TunnelDetection::ReadDefaultPara()
{
    // 读配置文件
    QString curPath = QCoreApplication::applicationDirPath();
    QString filePath = curPath + "/setting/config.ini";
    QSettings setting(filePath, QSettings::IniFormat);
    setting.beginGroup("config");
    gprogram_tempInfor.tmp_path_file = setting.value("openPath").toString();
    m_csvPathFileName = setting.value("openPathFile").toString();
    m_lastLedgers = setting.value("openLedgerFiles").toStringList();
    m_lastLedgers.removeAll(QString());
    if (m_lastLedgers.isEmpty() && !m_csvPathFileName.isEmpty()) m_lastLedgers << m_csvPathFileName;
    m_strXB = setting.value("runxingbie").toString().trimmed();
    if (m_strXB != QStringLiteral("上行") && m_strXB != QStringLiteral("下行"))
    {
        m_strXB = QStringLiteral("下行");
    }
    m_strMilDir = setting.value("milIncDec").toString().trimmed();
    // 空配置也要与主界面默认勾选的“增加”一致，修正里程依赖此方向。
    if (m_strMilDir != QStringLiteral("增加") && m_strMilDir != QStringLiteral("减小"))
    {
        m_strMilDir = QStringLiteral("增加");
    }
    m_strChetou = setting.value("chetouDir").toString().trimmed();
    if (m_strChetou != QStringLiteral("大里程") && m_strChetou != QStringLiteral("小里程"))
    {
        m_strChetou = QStringLiteral("大里程");
    }
    // 起止里程属于本次作业数据，每次启动时都由操作人员重新设置，
    // 不恢复上一次运行保存的值。
    m_strStartMil.clear();
    m_strEndMil.clear();

    setting.endGroup();
}
void TunnelDetection::WriteDefaultPara()
{
    QString curPath = QCoreApplication::applicationDirPath();
    QString filePath = curPath + "/setting/config.ini";
    QSettings setting(filePath, QSettings::IniFormat);                             // 生成配置文件
    setting.beginGroup("config");                                                  // beginGroup与下面endGroup 相对应，“config”是标记
    setting.setValue("openPath", gprogram_tempInfor.tmp_path_file);
    setting.setValue("openPathFile", m_csvPathFileName);
    setting.setValue("openLedgerFiles", m_lastLedgers);
    setting.setValue("runxingbie", m_strXB);
    setting.setValue("milIncDec", m_strMilDir);
    setting.setValue("chetouDir", m_strChetou);
    setting.setValue("StartMil", m_strStartMil);
    setting.setValue("EndMil", m_strEndMil);
    setting.endGroup();
}
bool TunnelDetection::FindIniFile()
{
    QString  curPath = QCoreApplication::applicationDirPath();
    QString filePath = curPath + "/Config.xml";
    QFile file(filePath);
    if (!file.exists())
    {
        ///在此弹出消息框
        // QMessageBox::warning(this, QStringLiteral("提示"),
        //     QStringLiteral("未找到配置文件 Config.xml！\n路径：%1").arg(filePath));
        return false;
    }

    // QMessageBox::warning(this, QStringLiteral("提示"),
    //                      QStringLiteral("已找到配置文件 Config.xml！\n路径：%1").arg(filePath));
    return true;

    
}
void TunnelDetection::DefaultIniFile()
{
    QString filePath = QCoreApplication::applicationDirPath() + "/Config.xml";
    char xmlPath[RouteInfoSize];
    strcpy(xmlPath, filePath.toLocal8Bit().data());

    TiXmlDocument *doc = new TiXmlDocument(); // 创建xml文档对象
    TiXmlDeclaration *pDeclaration = new TiXmlDeclaration("1.0", "UTF-8", "");
    doc->LinkEndChild(pDeclaration);

    TiXmlElement *RootElement = new TiXmlElement("body"); // 创建一个根结点
    doc->LinkEndChild(RootElement);

    ////程序配置信息PROINFOR///////program_set_struct/////////////////////////////
    TiXmlElement *ProInforElement = new TiXmlElement("program_infor");
    RootElement->LinkEndChild(ProInforElement);

    writeToXmlElement(ProInforElement, "ObjectType", g_program_setInfor.ObjectType.toStdString().c_str());
    writeToXmlElement(ProInforElement, "ZhuCong", QString::number(g_program_setInfor.ZhuCong, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "ZhuServerIp", g_program_setInfor.ZhuServerIp.toStdString().c_str());

    writeToXmlElement(ProInforElement, "Pci1710Num", QString::number(g_program_setInfor.Pci1710Num, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "Pci1761Num", QString::number(g_program_setInfor.Pci1761Num, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "Pci1784Num", QString::number(g_program_setInfor.Pci1784Num, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "onoff1784", QString::number(g_program_setInfor.onoff1784, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "PulseWidth", QString::number(g_program_setInfor.PulseWidth, 'f', 8).toStdString().c_str());

    writeToXmlElement(ProInforElement, "DataDestPath", g_program_setInfor.DataDestPath.toStdString().c_str());
    writeToXmlElement(ProInforElement, "MilType", QString::number(g_program_setInfor.MilType, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "MilComPort", QString::number(g_program_setInfor.MilComPort, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "MilComBaud", QString::number(g_program_setInfor.MilComBaud, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "CameraTotalNumber", QString::number(g_program_setInfor.CameraTotalNumber, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "ViewTotalNumber", QString::number(g_program_setInfor.ViewTotalNumber, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "CameraNumber", QString::number(g_program_setInfor.CameraNumber, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "CameraType", QString::number(g_program_setInfor.CameraType, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "CoverControlMode", "0");
    writeToXmlElement(ProInforElement, "UncoverTime", QString::number(g_program_setInfor.UncoverTime, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "ShowThdTime", QString::number(g_program_setInfor.ShowThdTime, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "rukouThreshold", QString::number(g_program_setInfor.rukouThreshold, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "chukouThreshold", QString::number(g_program_setInfor.chukouThreshold, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "TunnelMergeGapM",
        QByteArray::number(RuntimeConfig::legacyMergeGap(g_program_setInfor.rukouThreshold, g_program_setInfor.chukouThreshold)).constData());
    writeToXmlElement(ProInforElement, "AutoCoverGapM", QString::number(g_program_setInfor.AutoCoverGapM).toLatin1().constData());
    writeToXmlElement(ProInforElement, "AutoExposureEnterM", QString::number(g_program_setInfor.AutoExposureEnterM, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "AutoExposureExitM", QString::number(g_program_setInfor.AutoExposureExitM, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "ChannelSizeRatioLowPercent", QString::number(g_program_setInfor.ChannelSizeRatioLowPercent, 'f', 2).toStdString().c_str());
    writeToXmlElement(ProInforElement, "ChannelSizeRatioHighPercent", QString::number(g_program_setInfor.ChannelSizeRatioHighPercent, 'f', 2).toStdString().c_str());
    writeToXmlElement(ProInforElement, "GYKPosValue", QString::number(g_program_setInfor.GYKPosValue, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "GYK0_or_COR1", QString::number(g_program_setInfor.GYK0_or_COR1, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "DebugTimmerSwitch", QString::number(g_program_setInfor.DebugTimmerSwitch, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "DebugStartMil", QString::number(g_program_setInfor.DebugStartMil, 'f', 3).toStdString().c_str());
    writeToXmlElement(ProInforElement, "DebugMilInc1Dec0", QString::number(g_program_setInfor.DebugMilInc1Dec0, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "DebugMilStepLength", QString::number(g_program_setInfor.DebugMilStepLength, 10).toStdString().c_str());

    writeToXmlElement(ProInforElement, "danxian", g_program_setInfor.danxian.toLatin1().constData());
    writeToXmlElement(ProInforElement, "shuang_xia_da", g_program_setInfor.shuang_xia_da.toLatin1().constData());
    writeToXmlElement(ProInforElement, "shuang_xia_xiao", g_program_setInfor.shuang_xia_xiao.toLatin1().constData());
    writeToXmlElement(ProInforElement, "shuang_shang_da", g_program_setInfor.shuang_shang_da.toLatin1().constData());
    writeToXmlElement(ProInforElement, "shuang_shang_xiao", g_program_setInfor.shuang_shang_xiao.toLatin1().constData());
    writeToXmlElement(ProInforElement, "sheng_danxian", g_program_setInfor.sheng_danxian.toLatin1().constData());
    writeToXmlElement(ProInforElement, "sheng_xia_da", g_program_setInfor.sheng_xia_da.toLatin1().constData());
    writeToXmlElement(ProInforElement, "sheng_xia_xiao", g_program_setInfor.sheng_xia_xiao.toLatin1().constData());
    writeToXmlElement(ProInforElement, "sheng_shang_da", g_program_setInfor.sheng_shang_da.toLatin1().constData());
    writeToXmlElement(ProInforElement, "sheng_shang_xiao", g_program_setInfor.sheng_shang_xiao.toLatin1().constData());
    writeToXmlElement(ProInforElement, "biaopo_danxian", g_program_setInfor.biaopo_danxian.toLatin1().constData());
    writeToXmlElement(ProInforElement, "biaopo_xia_da", g_program_setInfor.biaopo_xia_da.toLatin1().constData());
    writeToXmlElement(ProInforElement, "biaopo_xia_xiao", g_program_setInfor.biaopo_xia_xiao.toLatin1().constData());
    writeToXmlElement(ProInforElement, "biaopo_shang_da", g_program_setInfor.biaopo_shang_da.toLatin1().constData());
    writeToXmlElement(ProInforElement, "biaopo_shang_xiao", g_program_setInfor.biaopo_shang_xiao.toLatin1().constData());
    writeToXmlElement(ProInforElement, "pictureWH", g_program_setInfor.pictureWH.toStdString().c_str());

    writeToXmlElement(ProInforElement, "Set_show_WH", QString::number(g_program_setInfor.Set_show_WH, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "Set_show_W", QString::number(g_program_setInfor.Set_show_W, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "Set_show_H", QString::number(g_program_setInfor.Set_show_H, 10).toStdString().c_str());

    writeToXmlElement(ProInforElement, "Table_rows", QString::number(g_program_setInfor.Table_rows, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "big_mil_onoff", QString::number(g_program_setInfor.big_mil_onoff, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "mil_threshold", QString::number(g_program_setInfor.mil_threshold, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "SaveZarr", QString::number(g_program_setInfor.SaveZarr, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "ZarrVerifyOnClose", QString::number(g_program_setInfor.ZarrVerifyOnClose, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "ZarrMinFreeGB", QString::number(g_program_setInfor.ZarrMinFreeGB, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "ZarrNormalize", QString::number(g_program_setInfor.ZarrNormalize, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "ZarrMachineId", g_program_setInfor.ZarrMachineId.toStdString().c_str());

    ////相机信息CameraInfor///////preprocess_data_struct/////////////////////////////
    TiXmlElement *camera_dataElement = new TiXmlElement("camera_data");
    RootElement->LinkEndChild(camera_dataElement);

    for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
    {
        QString strItem = "camera";
        QString cam_xh = QString("%1").arg(i + 1, 2, 10, QChar('0'));
        strItem += cam_xh;
        char cPath[RouteInfoSize];
        strcpy(cPath, strItem.toLocal8Bit().data());

        TiXmlElement *Camera_ITEM = new TiXmlElement(cPath);
        camera_dataElement->LinkEndChild(Camera_ITEM);
        writeToXmlElement(Camera_ITEM, "Name", g_cameraInfor[i].Name.toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "CamLinkName", g_cameraInfor[i].CamLinkName.toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "ExposureMode", QString::number(g_cameraInfor[i].ExposureMode, 10).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "ExposureTime", QString::number(g_cameraInfor[i].ExposureTime, 'f', 2).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "PictureHeight", QString::number(g_cameraInfor[i].PictureHeight, 10).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "ImageHeight", QString::number(g_cameraInfor[i].ImageHeight, 10).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "ImageWidth", QString::number(g_cameraInfor[i].ImageWidth, 10).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "TriggerMode", QString::number(g_cameraInfor[i].TriggerMode, 10).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "LineFormat", QString::number(g_cameraInfor[i].LineFormat, 10).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "LineFreq", QString::number(g_cameraInfor[i].LineFreq, 10).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "IsFlip", QString::number(g_cameraInfor[i].IsFlip, 10).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "FlipMode", QString::number(g_cameraInfor[i].FlipMode, 10).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "SaveTransform", QString::number(g_cameraInfor[i].SaveTransform, 10).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "Gain", QString::number(g_cameraInfor[i].Gain, 'f', 2).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "isSingle", QString::number(g_cameraInfor[i].isSingle, 10).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "isDouble", QString::number(g_cameraInfor[i].isDouble, 10).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "isColorCamera", QString::number(g_cameraInfor[i].isColorCamera, 10).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "ExposureTimeMin", QString::number(g_cameraInfor[i].ExposureTimeMin, 10).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "ExposureTimeMax", QString::number(g_cameraInfor[i].ExposureTimeMax, 10).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "GainMin", QString::number(g_cameraInfor[i].GainMin, 10).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "GainMax", QString::number(g_cameraInfor[i].GainMax, 10).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "AutoBrightnessMin", QString::number(g_cameraInfor[i].AutoBrightnessMin, 'f', 2).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "AutoBrightnessMax", QString::number(g_cameraInfor[i].AutoBrightnessMax, 'f', 2).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "AutoBrightnessMaxStepRatio", QString::number(g_cameraInfor[i].AutoBrightnessMaxStepRatio, 'f', 3).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "AutoBrightnessTrimPercent", QString::number(g_cameraInfor[i].AutoBrightnessTrimPercent, 'f', 2).toStdString().c_str());
        writeToXmlElement(Camera_ITEM, "AutoBrightnessInterval", QString::number(g_cameraInfor[i].AutoBrightnessInterval, 10).toStdString().c_str());
    }

    doc->SaveFile(xmlPath);
    return;
}
bool TunnelDetection::LoadIniFile()
{
    TiXmlDocument document(RuntimeConfig::path().toLocal8Bit().constData());
    if (!document.LoadFile() || !document.RootElement()) return false;
    TiXmlElement* rootElement = document.RootElement();
    TiXmlElement* genElement = rootElement->FirstChildElement("program_infor");
    if (!genElement) return false;
    RuntimeConfig::loadGap(document, genElement, this);
    // 硬件模式只在启动时读取，禁止运行中切换接线方式。缺项兼容未改造的旧机器。
    auto* modeNode = genElement->FirstChildElement("CoverControlMode");
    if (!modeNode) {
        g_program_setInfor.CoverControlMode = 0;
        writeToXmlElement(genElement, "CoverControlMode", "0");
        if (!RuntimeConfig::commitXml(document))
            QMessageBox::warning(this, QStringLiteral("防水盖配置"),
                QStringLiteral("无法补写 CoverControlMode，本次按旧接线运行。请核对接线和写入权限。"));
    } else {
        const QString mode = modeNode->GetText() ? QString::fromUtf8(modeNode->GetText()).trimmed() : QString();
        const bool duplicate = modeNode->NextSiblingElement("CoverControlMode") != nullptr;
        g_program_setInfor.CoverControlMode = duplicate ? -1 :
            mode == QStringLiteral("0") ? 0 : mode == QStringLiteral("1") ? 1 : -1;
        if (g_program_setInfor.CoverControlMode < 0)
            QMessageBox::warning(this, QStringLiteral("防水盖控制已禁用"),
                QStringLiteral("CoverControlMode 只允许一个节点，0 为原接线，1 为 ED1。请修正并重启。"));
    }
    if ((genElement->FirstChildElement("ObjectType") != NULL) && (genElement->FirstChildElement("ObjectType")->FirstChild() != NULL))
        g_program_setInfor.ObjectType = QString(genElement->FirstChildElement("ObjectType")->FirstChild()->Value());
    if ((genElement->FirstChildElement("ZhuCong") != NULL) && (genElement->FirstChildElement("ZhuCong")->FirstChild() != NULL))
        g_program_setInfor.ZhuCong = QString(genElement->FirstChildElement("ZhuCong")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("Pci1710Num") != NULL) && (genElement->FirstChildElement("Pci1710Num")->FirstChild() != NULL))
        g_program_setInfor.Pci1710Num = QString(genElement->FirstChildElement("Pci1710Num")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("Pci1761Num") != NULL) && (genElement->FirstChildElement("Pci1761Num")->FirstChild() != NULL))
        g_program_setInfor.Pci1761Num = QString(genElement->FirstChildElement("Pci1761Num")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("Pci1784Num") != NULL) && (genElement->FirstChildElement("Pci1784Num")->FirstChild() != NULL))
        g_program_setInfor.Pci1784Num = QString(genElement->FirstChildElement("Pci1784Num")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("onoff1784") != NULL) && (genElement->FirstChildElement("onoff1784")->FirstChild() != NULL))
        g_program_setInfor.onoff1784 = QString(genElement->FirstChildElement("onoff1784")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("PulseWidth") != NULL) && (genElement->FirstChildElement("PulseWidth")->FirstChild() != NULL))
        g_program_setInfor.PulseWidth = QString(genElement->FirstChildElement("PulseWidth")->FirstChild()->Value()).toDouble();
    if ((genElement->FirstChildElement("DataDestPath") != NULL) && (genElement->FirstChildElement("DataDestPath")->FirstChild() != NULL))
        g_program_setInfor.DataDestPath = QString(genElement->FirstChildElement("DataDestPath")->FirstChild()->Value());
    if ((genElement->FirstChildElement("MilType") != NULL) && (genElement->FirstChildElement("MilType")->FirstChild() != NULL))
        g_program_setInfor.MilType = QString(genElement->FirstChildElement("MilType")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("MilComPort") != NULL) && (genElement->FirstChildElement("MilComPort")->FirstChild() != NULL))
        g_program_setInfor.MilComPort = QString(genElement->FirstChildElement("MilComPort")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("MilComBaud") != NULL) && (genElement->FirstChildElement("MilComBaud")->FirstChild() != NULL))
        g_program_setInfor.MilComBaud = QString(genElement->FirstChildElement("MilComBaud")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("CameraTotalNumber") != NULL) && (genElement->FirstChildElement("CameraTotalNumber")->FirstChild() != NULL))
        g_program_setInfor.CameraTotalNumber = QString(genElement->FirstChildElement("CameraTotalNumber")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("ViewTotalNumber") != NULL) && (genElement->FirstChildElement("ViewTotalNumber")->FirstChild() != NULL))
        g_program_setInfor.ViewTotalNumber = QString(genElement->FirstChildElement("ViewTotalNumber")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("CameraNumber") != NULL) && (genElement->FirstChildElement("CameraNumber")->FirstChild() != NULL))
        g_program_setInfor.CameraNumber = QString(genElement->FirstChildElement("CameraNumber")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("CameraType") != NULL) && (genElement->FirstChildElement("CameraType")->FirstChild() != NULL))
        g_program_setInfor.CameraType = QString(genElement->FirstChildElement("CameraType")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("UncoverTime") != NULL) && (genElement->FirstChildElement("UncoverTime")->FirstChild() != NULL))
        g_program_setInfor.UncoverTime = QString(genElement->FirstChildElement("UncoverTime")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("ShowThdTime") != NULL) && (genElement->FirstChildElement("ShowThdTime")->FirstChild() != NULL))
        g_program_setInfor.ShowThdTime = QString(genElement->FirstChildElement("ShowThdTime")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("rukouThreshold") != NULL) && (genElement->FirstChildElement("rukouThreshold")->FirstChild() != NULL))
        g_program_setInfor.rukouThreshold = QString(genElement->FirstChildElement("rukouThreshold")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("chukouThreshold") != NULL) && (genElement->FirstChildElement("chukouThreshold")->FirstChild() != NULL))
        g_program_setInfor.chukouThreshold = QString(genElement->FirstChildElement("chukouThreshold")->FirstChild()->Value()).toInt();
    RuntimeConfig::loadMergeGap(document, genElement, this);
    if ((genElement->FirstChildElement("AutoExposureEnterM") != NULL) && (genElement->FirstChildElement("AutoExposureEnterM")->FirstChild() != NULL))
        g_program_setInfor.AutoExposureEnterM = QString(genElement->FirstChildElement("AutoExposureEnterM")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("AutoExposureExitM") != NULL) && (genElement->FirstChildElement("AutoExposureExitM")->FirstChild() != NULL))
        g_program_setInfor.AutoExposureExitM = QString(genElement->FirstChildElement("AutoExposureExitM")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("ChannelSizeRatioLowPercent") != NULL) && (genElement->FirstChildElement("ChannelSizeRatioLowPercent")->FirstChild() != NULL))
        g_program_setInfor.ChannelSizeRatioLowPercent = QString(genElement->FirstChildElement("ChannelSizeRatioLowPercent")->FirstChild()->Value()).toDouble();
    if ((genElement->FirstChildElement("ChannelSizeRatioHighPercent") != NULL) && (genElement->FirstChildElement("ChannelSizeRatioHighPercent")->FirstChild() != NULL))
        g_program_setInfor.ChannelSizeRatioHighPercent = QString(genElement->FirstChildElement("ChannelSizeRatioHighPercent")->FirstChild()->Value()).toDouble();
    if ((genElement->FirstChildElement("GYKPosValue") != NULL) && (genElement->FirstChildElement("GYKPosValue")->FirstChild() != NULL))
        g_program_setInfor.GYKPosValue = QString(genElement->FirstChildElement("GYKPosValue")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("GYK0_or_COR1") != NULL) && (genElement->FirstChildElement("GYK0_or_COR1")->FirstChild() != NULL))
        g_program_setInfor.GYK0_or_COR1 = QString(genElement->FirstChildElement("GYK0_or_COR1")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("DebugTimmerSwitch") != NULL) && (genElement->FirstChildElement("DebugTimmerSwitch")->FirstChild() != NULL))
        g_program_setInfor.DebugTimmerSwitch = QString(genElement->FirstChildElement("DebugTimmerSwitch")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("DebugStartMil") != NULL) && (genElement->FirstChildElement("DebugStartMil")->FirstChild() != NULL))
        g_program_setInfor.DebugStartMil = QString(genElement->FirstChildElement("DebugStartMil")->FirstChild()->Value()).toDouble();
    if ((genElement->FirstChildElement("DebugMilInc1Dec0") != NULL) && (genElement->FirstChildElement("DebugMilInc1Dec0")->FirstChild() != NULL))
        g_program_setInfor.DebugMilInc1Dec0 = QString(genElement->FirstChildElement("DebugMilInc1Dec0")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("DebugMilStepLength") != NULL) && (genElement->FirstChildElement("DebugMilStepLength")->FirstChild() != NULL))
        g_program_setInfor.DebugMilStepLength = QString(genElement->FirstChildElement("DebugMilStepLength")->FirstChild()->Value()).toInt();

    // 兼容已有文件，只补齐缺失的映射，现场已经设置的值原样保留。
    bool missingMap = false;
    auto loadMap = [&](const char* key, QString& value) {
        auto* node = genElement->FirstChildElement(key);
        if (!node) {
            writeToXmlElement(genElement, key, value.toLatin1().constData());
            missingMap = true;
        } else {
            value = node->GetText() ? QString::fromUtf8(node->GetText()).trimmed() : QString();
        }
    };
    loadMap("danxian", g_program_setInfor.danxian);
    loadMap("shuang_xia_da", g_program_setInfor.shuang_xia_da);
    loadMap("shuang_xia_xiao", g_program_setInfor.shuang_xia_xiao);
    loadMap("shuang_shang_da", g_program_setInfor.shuang_shang_da);
    loadMap("shuang_shang_xiao", g_program_setInfor.shuang_shang_xiao);
    loadMap("sheng_danxian", g_program_setInfor.sheng_danxian);
    loadMap("sheng_xia_da", g_program_setInfor.sheng_xia_da);
    loadMap("sheng_xia_xiao", g_program_setInfor.sheng_xia_xiao);
    loadMap("sheng_shang_da", g_program_setInfor.sheng_shang_da);
    loadMap("sheng_shang_xiao", g_program_setInfor.sheng_shang_xiao);
    loadMap("biaopo_danxian", g_program_setInfor.biaopo_danxian);
    loadMap("biaopo_xia_da", g_program_setInfor.biaopo_xia_da);
    loadMap("biaopo_xia_xiao", g_program_setInfor.biaopo_xia_xiao);
    loadMap("biaopo_shang_da", g_program_setInfor.biaopo_shang_da);
    loadMap("biaopo_shang_xiao", g_program_setInfor.biaopo_shang_xiao);
    if (missingMap && !RuntimeConfig::commitXml(document))
        QMessageBox::warning(this, QStringLiteral("设备相机配置"),
            QStringLiteral("无法补写 Config.xml 的相机映射。本次缺失项使用默认值，请检查目录权限。"));

    if ((genElement->FirstChildElement("pictureWH") != NULL) && (genElement->FirstChildElement("pictureWH")->FirstChild() != NULL))
        g_program_setInfor.pictureWH = QString(genElement->FirstChildElement("pictureWH")->FirstChild()->Value());
    if ((genElement->FirstChildElement("Set_show_WH") != NULL) && (genElement->FirstChildElement("Set_show_WH")->FirstChild() != NULL))
        g_program_setInfor.Set_show_WH = QString(genElement->FirstChildElement("Set_show_WH")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("Set_show_W") != NULL) && (genElement->FirstChildElement("Set_show_W")->FirstChild() != NULL))
        g_program_setInfor.Set_show_W = QString(genElement->FirstChildElement("Set_show_W")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("Set_show_H") != NULL) && (genElement->FirstChildElement("Set_show_H")->FirstChild() != NULL))
        g_program_setInfor.Set_show_H = QString(genElement->FirstChildElement("Set_show_H")->FirstChild()->Value()).toInt();

    if ((genElement->FirstChildElement("Table_rows") != NULL) && (genElement->FirstChildElement("Table_rows")->FirstChild() != NULL))
        g_program_setInfor.Table_rows = QString(genElement->FirstChildElement("Table_rows")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("big_mil_onoff") != NULL) && (genElement->FirstChildElement("big_mil_onoff")->FirstChild() != NULL))
        g_program_setInfor.big_mil_onoff = QString(genElement->FirstChildElement("big_mil_onoff")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("mil_threshold") != NULL) && (genElement->FirstChildElement("mil_threshold")->FirstChild() != NULL))
        g_program_setInfor.mil_threshold = QString(genElement->FirstChildElement("mil_threshold")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("SaveZarr") != NULL) && (genElement->FirstChildElement("SaveZarr")->FirstChild() != NULL))
        g_program_setInfor.SaveZarr = QString(genElement->FirstChildElement("SaveZarr")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("ZarrVerifyOnClose") != NULL) && (genElement->FirstChildElement("ZarrVerifyOnClose")->FirstChild() != NULL))
        g_program_setInfor.ZarrVerifyOnClose = QString(genElement->FirstChildElement("ZarrVerifyOnClose")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("ZarrMinFreeGB") != NULL) && (genElement->FirstChildElement("ZarrMinFreeGB")->FirstChild() != NULL))
        g_program_setInfor.ZarrMinFreeGB = QString(genElement->FirstChildElement("ZarrMinFreeGB")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("ZarrNormalize") != NULL) && (genElement->FirstChildElement("ZarrNormalize")->FirstChild() != NULL))
        g_program_setInfor.ZarrNormalize = QString(genElement->FirstChildElement("ZarrNormalize")->FirstChild()->Value()).toInt();
    if ((genElement->FirstChildElement("ZarrMachineId") != NULL) && (genElement->FirstChildElement("ZarrMachineId")->FirstChild() != NULL))
        g_program_setInfor.ZarrMachineId = QString(genElement->FirstChildElement("ZarrMachineId")->FirstChild()->Value()).trimmed().toUpper();

    ////相机信息CAMERAINFORSTRUCT//////////////////////////////////////////////////////////////
    TiXmlElement *preprocess_mark_dataElement = rootElement->FirstChildElement("camera_data");
    if (preprocess_mark_dataElement == NULL)
        return false;
    for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
    {
        QString strItem = "camera";
        QString cam_xh = QString("%1").arg(i + 1, 2, 10, QChar('0'));
        strItem += cam_xh;
        char cPath[RouteInfoSize];
        strcpy(cPath, strItem.toLocal8Bit().data());

        if (preprocess_mark_dataElement->FirstChildElement(cPath) != NULL)
        {
            TiXmlElement *preprocess_ITEM = preprocess_mark_dataElement->FirstChildElement(cPath);
            if ((preprocess_ITEM->FirstChildElement("Name") != NULL) && (preprocess_ITEM->FirstChildElement("Name")->FirstChild() != NULL))
                g_cameraInfor[i].Name = QString(preprocess_ITEM->FirstChildElement("Name")->FirstChild()->Value());
            if ((preprocess_ITEM->FirstChildElement("CamLinkName") != NULL) && (preprocess_ITEM->FirstChildElement("CamLinkName")->FirstChild() != NULL))
                g_cameraInfor[i].CamLinkName = QString(preprocess_ITEM->FirstChildElement("CamLinkName")->FirstChild()->Value());
            if ((preprocess_ITEM->FirstChildElement("ExposureMode") != NULL) && (preprocess_ITEM->FirstChildElement("ExposureMode")->FirstChild() != NULL))
                g_cameraInfor[i].ExposureMode = QString(preprocess_ITEM->FirstChildElement("ExposureMode")->FirstChild()->Value()).toInt();
            if ((preprocess_ITEM->FirstChildElement("ExposureTime") != NULL) && (preprocess_ITEM->FirstChildElement("ExposureTime")->FirstChild() != NULL))
                g_cameraInfor[i].ExposureTime = QString(preprocess_ITEM->FirstChildElement("ExposureTime")->FirstChild()->Value()).toDouble();

            if ((preprocess_ITEM->FirstChildElement("PictureHeight") != NULL) && (preprocess_ITEM->FirstChildElement("PictureHeight")->FirstChild() != NULL))
                g_cameraInfor[i].PictureHeight = QString(preprocess_ITEM->FirstChildElement("PictureHeight")->FirstChild()->Value()).toInt();
            if ((preprocess_ITEM->FirstChildElement("ImageHeight") != NULL) && (preprocess_ITEM->FirstChildElement("ImageHeight")->FirstChild() != NULL))
                g_cameraInfor[i].ImageHeight = QString(preprocess_ITEM->FirstChildElement("ImageHeight")->FirstChild()->Value()).toInt();
            if ((preprocess_ITEM->FirstChildElement("ImageWidth") != NULL) && (preprocess_ITEM->FirstChildElement("ImageWidth")->FirstChild() != NULL))
                g_cameraInfor[i].ImageWidth = QString(preprocess_ITEM->FirstChildElement("ImageWidth")->FirstChild()->Value()).toInt();
            if ((preprocess_ITEM->FirstChildElement("TriggerMode") != NULL) && (preprocess_ITEM->FirstChildElement("TriggerMode")->FirstChild() != NULL))
                g_cameraInfor[i].TriggerMode = QString(preprocess_ITEM->FirstChildElement("TriggerMode")->FirstChild()->Value()).toInt();
            if ((preprocess_ITEM->FirstChildElement("LineFormat") != NULL) && (preprocess_ITEM->FirstChildElement("LineFormat")->FirstChild() != NULL))
                g_cameraInfor[i].LineFormat = QString(preprocess_ITEM->FirstChildElement("LineFormat")->FirstChild()->Value()).toInt();
            if ((preprocess_ITEM->FirstChildElement("LineFreq") != NULL) && (preprocess_ITEM->FirstChildElement("LineFreq")->FirstChild() != NULL))
                g_cameraInfor[i].LineFreq = QString(preprocess_ITEM->FirstChildElement("LineFreq")->FirstChild()->Value()).toInt();
            if ((preprocess_ITEM->FirstChildElement("IsFlip") != NULL) && (preprocess_ITEM->FirstChildElement("IsFlip")->FirstChild() != NULL))
                g_cameraInfor[i].IsFlip = QString(preprocess_ITEM->FirstChildElement("IsFlip")->FirstChild()->Value()).toInt();
            if ((preprocess_ITEM->FirstChildElement("FlipMode") != NULL) && (preprocess_ITEM->FirstChildElement("FlipMode")->FirstChild() != NULL))
                g_cameraInfor[i].FlipMode = QString(preprocess_ITEM->FirstChildElement("FlipMode")->FirstChild()->Value()).toInt();
            if ((preprocess_ITEM->FirstChildElement("SaveTransform") != NULL) && (preprocess_ITEM->FirstChildElement("SaveTransform")->FirstChild() != NULL))
                g_cameraInfor[i].SaveTransform = QString(preprocess_ITEM->FirstChildElement("SaveTransform")->FirstChild()->Value()).toInt();
            if ((preprocess_ITEM->FirstChildElement("Gain") != NULL) && (preprocess_ITEM->FirstChildElement("Gain")->FirstChild() != NULL))
                g_cameraInfor[i].Gain = QString(preprocess_ITEM->FirstChildElement("Gain")->FirstChild()->Value()).toDouble();
            if ((preprocess_ITEM->FirstChildElement("isSingle") != NULL) && (preprocess_ITEM->FirstChildElement("isSingle")->FirstChild() != NULL))
                g_cameraInfor[i].isSingle = QString(preprocess_ITEM->FirstChildElement("isSingle")->FirstChild()->Value()).toInt();
            if ((preprocess_ITEM->FirstChildElement("isDouble") != NULL) && (preprocess_ITEM->FirstChildElement("isDouble")->FirstChild() != NULL))
                g_cameraInfor[i].isDouble = QString(preprocess_ITEM->FirstChildElement("isDouble")->FirstChild()->Value()).toInt();
            if ((preprocess_ITEM->FirstChildElement("isColorCamera") != NULL) && (preprocess_ITEM->FirstChildElement("isColorCamera")->FirstChild() != NULL))
                g_cameraInfor[i].isColorCamera = QString(preprocess_ITEM->FirstChildElement("isColorCamera")->FirstChild()->Value()).toInt();
            if ((preprocess_ITEM->FirstChildElement("ExposureTimeMin") != NULL) && (preprocess_ITEM->FirstChildElement("ExposureTimeMin")->FirstChild() != NULL))
                g_cameraInfor[i].ExposureTimeMin = QString(preprocess_ITEM->FirstChildElement("ExposureTimeMin")->FirstChild()->Value()).toInt();
            if ((preprocess_ITEM->FirstChildElement("ExposureTimeMax") != NULL) && (preprocess_ITEM->FirstChildElement("ExposureTimeMax")->FirstChild() != NULL))
                g_cameraInfor[i].ExposureTimeMax = QString(preprocess_ITEM->FirstChildElement("ExposureTimeMax")->FirstChild()->Value()).toInt();
            if ((preprocess_ITEM->FirstChildElement("GainMin") != NULL) && (preprocess_ITEM->FirstChildElement("GainMin")->FirstChild() != NULL))
                g_cameraInfor[i].GainMin = QString(preprocess_ITEM->FirstChildElement("GainMin")->FirstChild()->Value()).toInt();
            if ((preprocess_ITEM->FirstChildElement("GainMax") != NULL) && (preprocess_ITEM->FirstChildElement("GainMax")->FirstChild() != NULL))
                g_cameraInfor[i].GainMax = QString(preprocess_ITEM->FirstChildElement("GainMax")->FirstChild()->Value()).toInt();
            if ((preprocess_ITEM->FirstChildElement("AutoBrightnessMin") != NULL) && (preprocess_ITEM->FirstChildElement("AutoBrightnessMin")->FirstChild() != NULL))
                g_cameraInfor[i].AutoBrightnessMin = QString(preprocess_ITEM->FirstChildElement("AutoBrightnessMin")->FirstChild()->Value()).toDouble();
            if ((preprocess_ITEM->FirstChildElement("AutoBrightnessMax") != NULL) && (preprocess_ITEM->FirstChildElement("AutoBrightnessMax")->FirstChild() != NULL))
                g_cameraInfor[i].AutoBrightnessMax = QString(preprocess_ITEM->FirstChildElement("AutoBrightnessMax")->FirstChild()->Value()).toDouble();
            if ((preprocess_ITEM->FirstChildElement("AutoBrightnessMaxStepRatio") != NULL) && (preprocess_ITEM->FirstChildElement("AutoBrightnessMaxStepRatio")->FirstChild() != NULL))
                g_cameraInfor[i].AutoBrightnessMaxStepRatio = QString(preprocess_ITEM->FirstChildElement("AutoBrightnessMaxStepRatio")->FirstChild()->Value()).toDouble();
            if ((preprocess_ITEM->FirstChildElement("AutoBrightnessTrimPercent") != NULL) && (preprocess_ITEM->FirstChildElement("AutoBrightnessTrimPercent")->FirstChild() != NULL))
                g_cameraInfor[i].AutoBrightnessTrimPercent = QString(preprocess_ITEM->FirstChildElement("AutoBrightnessTrimPercent")->FirstChild()->Value()).toDouble();
            if ((preprocess_ITEM->FirstChildElement("AutoBrightnessInterval") != NULL) && (preprocess_ITEM->FirstChildElement("AutoBrightnessInterval")->FirstChild() != NULL))
                g_cameraInfor[i].AutoBrightnessInterval = QString(preprocess_ITEM->FirstChildElement("AutoBrightnessInterval")->FirstChild()->Value()).toInt();
        }
    }
    return true;
}
/////动作&菜单栏&工具栏/////////////////////////////////////////////////////////////////////
void TunnelDetection::createActions()
{
    // 1加载菜单
    // 1.1加载隧道简表
    loadTunnelAction = new QAction(QIcon(":/images/loadtunnel.png"), QStringLiteral("&隧道简表"), this);
    loadTunnelAction->setStatusTip(QStringLiteral("加载隧道简表，可同时选择边坡和声屏障文件"));
    m_slopeAction = new QAction(QStringLiteral("边坡简表"), this);
    m_barrierAction = new QAction(QStringLiteral("声屏障简表"), this);
    connect(m_slopeAction, &QAction::triggered, this, [this] { chooseLedgers(QStringLiteral("边坡")); });
    connect(m_barrierAction, &QAction::triggered, this, [this] { chooseLedgers(QStringLiteral("声屏障")); });
    connect(loadTunnelAction, SIGNAL(triggered()), this, SLOT(loadTunnelActionSlot()));

    // 2设置菜单
    // 1.2设置里程信息
    setMileageAction = new QAction(QIcon(":/images/mil.png"), QStringLiteral("&里程信息"), this);
    setMileageAction->setStatusTip(QStringLiteral("设置里程信息"));
    connect(setMileageAction, SIGNAL(triggered()), this, SLOT(setMileageActionSlot()));

    // 2.1相机配置
    cameraAction = new QAction(QIcon(":/images/camera.png"), QStringLiteral("&相机"), this);
    connect(cameraAction, SIGNAL(triggered()), this, SLOT(cameraActionSlot()));

    // 2.2照明配置
    lightAction = new QAction(QIcon(":/images/zhaoming.png"), QStringLiteral("&照明-防水盖"), this);
    connect(lightAction, SIGNAL(triggered()), this, SLOT(lightActionSlot()));

    // 2.3限界配置
    limitAction = new QAction(QStringLiteral("&限界"), this);
    connect(limitAction, SIGNAL(triggered()), this, SLOT(limitActionSlot()));

    // 2.4补偿配置
    compensationAction = new QAction(QStringLiteral("&补偿"), this);
    connect(compensationAction, SIGNAL(triggered()), this, SLOT(compensationActionSlot()));

    // 2.5监控相机配置
    monitorAction = new QAction(QStringLiteral("&监控相机"), this);
    connect(monitorAction, SIGNAL(triggered()), this, SLOT(monitorActionSlot()));

    // 2.6数据实时状态
    dataRealTimeAction = new QAction(QStringLiteral("&数据实时状态"), this);
    connect(dataRealTimeAction, SIGNAL(triggered()), this, SLOT(dataRealTimeActionSlot()));

    // 2.7设置程序参数
    paraAction = new QAction(QIcon(""), QStringLiteral("&程序参数"), this);
    connect(paraAction, SIGNAL(triggered()), this, SLOT(paraActionSlot()));

    // 3系统菜单
    m_runtimeAction = new QAction(QStringLiteral("修改配置"), this);
    connect(m_runtimeAction, &QAction::triggered, this, &TunnelDetection::editRuntimeConfig);
    // 3.1自动模式
    autoModelAction = new QAction(QIcon(":/images/auto.png"), QStringLiteral("&自动模式"), this);
    autoModelAction->setStatusTip(QStringLiteral("自动模式"));
    connect(autoModelAction, SIGNAL(triggered()), this, SLOT(autoModelActionSlot()));

    // 3.1.1停止自动模式：使用独立 Qt 资源图标，避免运行时绘制
    stopAutoModelAction = new QAction(QIcon(":/images/stop_auto.png"),
                                      QStringLiteral("&停止自动模式"), this);
    stopAutoModelAction->setStatusTip(QStringLiteral("停止自动模式（可重新启动；手动采集不受影响）"));
    stopAutoModelAction->setEnabled(false);
    connect(stopAutoModelAction, SIGNAL(triggered()), this, SLOT(stopAutoModelActionSlot()));

    // 3.2初始化
    connectAction = new QAction(QIcon(":/images/connect.ico"), QStringLiteral("&连接"), this);
    connectAction->setStatusTip(QStringLiteral("连接"));
    connect(connectAction, SIGNAL(triggered()), this, SLOT(connectActionSlot()));

    // 3.3断开连接
    disConnectAction = new QAction(QIcon(":/images/disconnect.png"), QStringLiteral("&断开连接"), this);
    disConnectAction->setStatusTip(QStringLiteral("断开连接"));
    connect(disConnectAction, SIGNAL(triggered()), this, SLOT(disConnectActionSlot()));

    // 3.4开始采集
    startAcqAction = new QAction(QIcon(":/images/start.png"), QStringLiteral("&开始采集"), this);
    startAcqAction->setStatusTip(QStringLiteral("开始采集"));
    connect(startAcqAction, SIGNAL(triggered()), this, SLOT(startAcqActionSlot()));

    // 3.5停止采集
    stopAcqAction = new QAction(QIcon(":/images/stop.png"), QStringLiteral("&停止采集"), this);
    stopAcqAction->setStatusTip(QStringLiteral("停止采集"));
    connect(stopAcqAction, SIGNAL(triggered()), this, SLOT(stopAcqActionSlot()));

    // 4帮助菜单
    // 4.1查看帮助
    viewHelpAction = new QAction(QStringLiteral("&查看帮助"), this);
    viewHelpAction->setStatusTip(QStringLiteral("查看帮助"));
    connect(viewHelpAction, SIGNAL(triggered()), this, SLOT(viewHelpActionSlot()));
}
void TunnelDetection::createMenus()
{
    // 加载菜单
    myLoadMenu = menuBar()->addMenu(QStringLiteral("&加载"));
    myLoadMenu->addAction(loadTunnelAction);
    myLoadMenu->addAction(m_slopeAction);
    myLoadMenu->addAction(m_barrierAction);
    myLoadMenu->addSeparator();
    auto* remove = myLoadMenu->addMenu(QStringLiteral("移除简表"));
    for (const auto& type : ledgerTypes()) {
        auto* action = remove->addAction(type + QStringLiteral("简表"));
        action->setEnabled(false);
        m_removeActions.insert(type, action);
        connect(action, &QAction::triggered, this, [this, type] { removeLedger(type); });
    }

    // 设置菜单
    moduleMenu = menuBar()->addMenu(QStringLiteral("&设置"));
    moduleMenu->addAction(setMileageAction);
    moduleMenu->addAction(cameraAction);
    moduleMenu->addAction(lightAction);
    // 	moduleMenu->addAction(limitAction);
    // 	moduleMenu->addAction(compensationAction);
    moduleMenu->addAction(monitorAction);
    //	moduleMenu->addAction(dataRealTimeAction);
    moduleMenu->addAction(paraAction);

    // 系统菜单
    mysystemMenu = menuBar()->addMenu(QStringLiteral("&系统"));
    mysystemMenu->addAction(autoModelAction);
    mysystemMenu->addAction(stopAutoModelAction);
    mysystemMenu->addSeparator();
    // 	mysystemMenu->addAction(connectAction);
    // 	mysystemMenu->addAction(disConnectAction);
    // 	mysystemMenu->addSeparator();
    mysystemMenu->addAction(startAcqAction);
    mysystemMenu->addAction(stopAcqAction);
    mysystemMenu->addSeparator();
    mysystemMenu->addAction(m_runtimeAction);

    // 帮助菜单
    myhelpMenu = menuBar()->addMenu(QStringLiteral("&帮助"));
    myhelpMenu->addAction(viewHelpAction);
}
void TunnelDetection::editRuntimeConfig()
{
    if (timerprogress_auto->isActive() || m_manualAcqActive || m_autoSaving) return;
    RuntimeConfig::Dialog dialog(this);
    if (dialog.exec() != QDialog::Accepted) return;
    if (dialog.limitsChanged) {
        m_QShowThd->reloadCameraLimits();
        pSetCameraDlg->refreshLimitLabels();
    }
    updateAutoExposureContext();
    statusbar->showMessage(QStringLiteral("运行配置已保存，参数范围已应用到所有相机。"), 8000);
}

void TunnelDetection::createToolbars()
{
    // 使用一个统一工具栏，避免多个工具栏之间出现不一致的空白间隔。
    // 保留原有成员指针别名，兼容工程中可能存在的其他引用。
    loadToolBar = addToolBar(QStringLiteral("主工具栏"));
    moduleToolBar = loadToolBar;
    systemToolBar = loadToolBar;

    loadToolBar->setMovable(false);
    loadToolBar->setFloatable(false);
    loadToolBar->setIconSize(QSize(56, 56));
    loadToolBar->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);

    loadToolBar->addAction(loadTunnelAction);
    loadToolBar->addAction(setMileageAction);
    loadToolBar->addAction(cameraAction);
    loadToolBar->addAction(lightAction);
    loadToolBar->addAction(autoModelAction);
    loadToolBar->addAction(stopAutoModelAction);
    loadToolBar->addAction(startAcqAction);
    loadToolBar->addAction(stopAcqAction);

    // 所有按钮统一尺寸，使图标、文字和按钮间距整齐一致。
    for (QToolButton *button : loadToolBar->findChildren<QToolButton *>())
    {
        button->setFixedSize(90, 88);
        button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        button->setIconSize(QSize(76, 76));
        button->setAutoRaise(true);
    }
}
void TunnelDetection::createStatusBar()
{
    statusbar = statusBar(); // 获取状态栏
    //	QStatusBar* statusbar = new QStatusBar(this);
    //	QPushButton* home = new QPushButton(statusbar);
    //	home->setText("HOME");
    //	statusbar->addPermanentWidget(home, 0);
    statusbar->show();
    QPushButton *mulPageBtn = new QPushButton;
    mulPageBtn->setText("页面浏览");
    this->setStatusBar(statusbar);
    QLabel *pageName = new QLabel;
    pageName->setText("");
    pageName->setAlignment(Qt::AlignCenter);
    statusbar->addWidget(pageName, 5);
    QLabel *spaceHolder = new QLabel;
    spaceHolder->setText(QStringLiteral("主界面"));
    spaceHolder->setAlignment(Qt::AlignCenter);
    //	statusbar->addWidget(spaceHolder, 1);

    statusbar->showMessage("Ready!");

#if 0
	/*2、状态栏的临时信息、一般信息、永久信息的显示*/
	QStatusBar* bar = statusBar(); //获取状态栏

	msgLable = new QLabel;
	msgLable->setMinimumSize(200, 20/*msgLable->sizeHint()*/);
	msgLable->setAlignment(Qt::AlignHCenter);
	QString strmsg = QStringLiteral("当前选中的隧道是：");
	 
	msgLable->setText(strmsg);
	bar->addPermanentWidget(msgLable);

//	bar->show();

#endif
}
/////主界面初始化/////////////////////////////////////////////////////////////////////
void TunnelDetection::onRadioClickSlot()
{
    if ((ui->radioButton_shang->isChecked()) && (!ui->radioButton_xia->isChecked()))
    {
        m_strXB = QStringLiteral("上行");
    }
    else if ((!ui->radioButton_shang->isChecked()) && (ui->radioButton_xia->isChecked()))
    {
        m_strXB = QStringLiteral("下行");
    }

    WriteDefaultPara();
}
void TunnelDetection::onmilRadioClickSlot()
{
    const QString oldDirection = m_strMilDir;
    if ((ui->radioButton_milInc->isChecked()) && (!ui->radioButton_milDec->isChecked()))
    {
        m_strMilDir = QStringLiteral("增加");
    }
    else if ((!ui->radioButton_milInc->isChecked()) && (ui->radioButton_milDec->isChecked()))
    {
        m_strMilDir = QStringLiteral("减小");
    }
    WriteDefaultPara();
    if (pSetMileageDlg != NULL)
    {
        pSetMileageDlg->setMilDir(m_strMilDir);
        if (oldDirection != m_strMilDir && !m_ledgers.isEmpty()) rebuildLedgers();
        else get_tunnel_interval();
    }
}
void TunnelDetection::onchetouRadioClickSlot()
{
    if ((ui->radioButton_chetouBig->isChecked()) && (!ui->radioButton_chetouSmall->isChecked()))
    {
        m_strChetou = QStringLiteral("大里程");
    }
    else if ((!ui->radioButton_chetouBig->isChecked()) && (ui->radioButton_chetouSmall->isChecked()))
    {
        m_strChetou = QStringLiteral("小里程");
    }
    WriteDefaultPara();
}
/////动作的槽函数/////////////////////////////////////////////////////////////////////
namespace {
QString decodeLedger(const QByteArray& data)
{
    QString text = QString::fromUtf8(data);
    if (!text.contains(QChar::ReplacementCharacter)) return text;
#ifdef Q_OS_WIN
    // 中文 Excel 的 CSV 常为 GBK。即使 Windows 当前区域使用 UTF-8 也按 GB18030 解码。
    if (data.size() <= (std::numeric_limits<int>::max)()) {
        const int bytes = static_cast<int>(data.size());
        const int length = MultiByteToWideChar(54936, MB_ERR_INVALID_CHARS, data.constData(), bytes, nullptr, 0);
        if (length > 0) {
            std::wstring buffer(static_cast<size_t>(length), L'\0');
            if (MultiByteToWideChar(54936, MB_ERR_INVALID_CHARS, data.constData(), bytes, buffer.data(), length) == length)
                return QString::fromStdWString(buffer);
        }
    }
#endif
    return QString::fromLocal8Bit(data);
}

tunnel_data_struct ledgerRow(const LedgerCsv::Record& source)
{
    tunnel_data_struct row;
    row.object_type = QString::fromStdWString(source.type);
    row.bureau_name = QString::fromStdWString(source.bureau);
    row.division_name = QString::fromStdWString(source.division);
    row.lineName = QString::fromStdWString(source.line);
    row.lineLevel = QString::fromStdWString(source.grade);
    row.section_name = QString::fromStdWString(source.section);
    row.tunnelNumber = QString::fromStdWString(source.number);
    row.tunnelName = QString::fromStdWString(source.name);
    row.tunnelCode = QString::fromStdWString(source.code);
    row.tunnelXingbie = QString::fromStdWString(source.direction);
    row.tunnelType = QString::fromStdWString(source.track);
    row.tunnel_startMil = source.low;
    row.tunnel_centreMil = source.centre;
    row.tunnel_endMil = source.high;
    row.tunnel_length = source.length;
    row.object_height = source.height;
    row.equipment_name = QString::fromStdWString(source.equipment);
    row.person_name = QString::fromStdWString(source.person);
    row.iX_Line_cnt = row.iY_Line_cnt = 0;
    return row;
}

QString ledgerFilePart(QString text)
{
    // Windows 文件名不能直接使用设备名里的路径分隔符。表格和检测台账仍保留原文。
    for (const QChar c : QStringLiteral("\\/:*?\"<>|"))
        text.replace(c, QLatin1Char('_'));
    text = text.simplified();
    if (text.size() > 48)
        text = text.left(22) + QStringLiteral("-") + text.right(22);
    while (text.endsWith(QLatin1Char('.')) || text.endsWith(QLatin1Char(' '))) text.chop(1);
    return text.isEmpty() ? QStringLiteral("未命名") : text;
}

// 未匹配台账的手动录制使用独立目录，状态栏与实际存储共用同一命名规则。
QString recordingDirectoryName(const QString& number, const QString& name, bool unmatchedManual)
{
    if (unmatchedManual) return QStringLiteral("手动录制");
    return ledgerFilePart(number) + QStringLiteral("-") + ledgerFilePart(name);
}

QString csvCell(QString text)
{
    if (text.contains(QLatin1Char(',')) || text.contains(QLatin1Char('"')) ||
        text.contains(QLatin1Char('\n')) || text.contains(QLatin1Char('\r'))) {
        text.replace(QStringLiteral("\""), QStringLiteral("\"\""));
        return QStringLiteral("\"") + text + QStringLiteral("\"");
    }
    return text;
}
}

void TunnelDetection::loadTunnelActionSlot()
{
    chooseLedgers(QStringLiteral("隧道"));
}

void TunnelDetection::chooseLedgers(const QString& type)
{
    const QStringList files = QFileDialog::getOpenFileNames(this,
        QStringLiteral("加载%1简表（可同时多选不同类型的 CSV）").arg(type),
        gprogram_tempInfor.tmp_path_file, QStringLiteral("设备简表 (*.csv *.CSV)"));
    if (!files.isEmpty()) loadLedgers(files, type);
}

void TunnelDetection::loadledgerFile(QString filename)
{
    loadLedgers(QStringList{filename}, QString());
}

void TunnelDetection::loadLedgers(const QStringList& files, const QString& expectedType)
{
    if (files.isEmpty() || timerprogress_auto->isActive() || m_manualAcqActive || m_autoSaving) return;

    // 先准备整批数据。任一个文件失败都保留当前任务，不会丢掉其他类型。
    QMap<QString, std::vector<tunnel_data_struct>> incoming;
    QMap<QString, QString> paths;
    auto fail = [this](const QString& message) {
        QMessageBox::warning(this, QStringLiteral("简表未加载"), message + QStringLiteral("\n当前待检测表保持不变。"));
    };
    for (const auto& fileName : files) {
        QFile file(fileName);
        const QFileInfo info(fileName);
        if (!file.open(QIODevice::ReadOnly)) return fail(fileName + QStringLiteral("\n") + file.errorString());
        const QByteArray data = file.readAll();
        if (file.error() != QFileDevice::NoError) return fail(fileName + QStringLiteral("\n") + file.errorString());
        const QString text = decodeLedger(data);
        if (text.contains(QChar::ReplacementCharacter))
            return fail(info.fileName() + QStringLiteral(" 编码无法识别，请另存为 UTF-8 CSV。"));
        std::vector<LedgerCsv::Record> records;
        const auto error = LedgerCsv::parse(text.toStdWString(), records);
        if (!error.empty()) return fail(info.fileName() + QStringLiteral("\n") + QString::fromStdWString(error));
        const QString type = QString::fromStdWString(records.front().type);
        if (incoming.contains(type)) return fail(QStringLiteral("同一批请选择一份%1简表。").arg(type));
        auto& rows = incoming[type];
        rows.reserve(records.size());
        for (const auto& record : records) rows.push_back(ledgerRow(record));
        paths[type] = info.absoluteFilePath();
    }
    if (!expectedType.isEmpty() && !incoming.contains(expectedType))
        return fail(QStringLiteral("所选文件的设备类型为“%1”，未包含“%2”。请核对所选菜单和文件。")
                    .arg(QStringList(paths.keys()).join(QStringLiteral("、")), expectedType));

    // 同类重载采用替换，异类并入。避免不同线路的相同里程误合并。
    QString line;
    for (const auto& type : ledgerTypes()) {
        const auto& pool = incoming.contains(type) ? incoming : m_ledgers;
        const auto it = pool.constFind(type);
        if (it == pool.constEnd()) continue;
        for (const auto& row : it.value()) {
            if (row.lineName.isEmpty()) continue;
            if (line.isEmpty()) line = row.lineName;
            else if (line != row.lineName)
                return fail(QStringLiteral("线名“%1”和“%2”不一致。切换线路时请先移除旧简表。").arg(line, row.lineName));
        }
    }
    for (auto it = incoming.cbegin(); it != incoming.cend(); ++it) {
        m_ledgers[it.key()] = it.value();
        m_ledgerPaths[it.key()] = paths.value(it.key());
    }
    gprogram_tempInfor.tmp_path_file = QFileInfo(files.front()).absolutePath();
    rebuildLedgers();
}

void TunnelDetection::removeLedger(const QString& type)
{
    if (timerprogress_auto->isActive() || m_manualAcqActive || m_autoSaving) return;
    m_ledgers.remove(type);
    m_ledgerPaths.remove(type);
    rebuildLedgers();
}

void TunnelDetection::rebuildLedgers()
{
    if (m_completionBox) m_completionBox->close();
    if (m_alarmBox) m_alarmBox->close();
    m_detectionComplete = false;
    m_autoGroupIndices.clear();
    m_autoGroupNumbers.clear();
    m_autoGroupNames.clear();
    m_approach = {};
    m_idx = g_program_setInfor.ObjectType == QStringLiteral("无砟轨道") ? 0 : -1;

    m_selectedManualRow = -1;
    std::vector<tunnel_data_struct> merged;
    m_lastLedgers.clear();
    QStringList summary, kinds;
    QString line, bureau;
    for (const auto& type : ledgerTypes()) {
        const auto it = m_ledgers.constFind(type);
        m_removeActions.value(type)->setEnabled(it != m_ledgers.constEnd());
        if (it == m_ledgers.constEnd()) continue;
        const auto& rows = it.value();
        m_lastLedgers << m_ledgerPaths.value(type);
        kinds << type;
        summary << QStringLiteral("%1 %2 项").arg(type).arg(static_cast<int>(rows.size()));
        for (const auto& row : rows) {
            if (line.isEmpty()) line = row.lineName;
            if (bureau.isEmpty()) bureau = row.bureau_name;
        }
        merged.insert(merged.end(), rows.begin(), rows.end());
    }
    EquipmentPlan::order(merged, route());
    gtunnel_ledger_struct.swap(merged);
    m_tunnelHandled.assign(gtunnel_ledger_struct.size(), 0);
    m_localRecording.clear();
    m_tunnelAlarm.assign(gtunnel_ledger_struct.size(), QString());
    m_csvPathFileName = m_lastLedgers.value(0);
    m_ledgerFileName = imgName_struct();
    if (!m_csvPathFileName.isEmpty()) {
        const QStringList parts = QFileInfo(m_csvPathFileName).completeBaseName().split(QLatin1Char('_'));
        if (bureau.isEmpty()) bureau = parts.value(1);
        if (line.isEmpty()) line = parts.value(2);
        m_ledgerFileName.object_Type = kinds.join(QStringLiteral("-"));
        m_ledgerFileName.xingbie = parts.value(3);
        m_ledgerFileName.start_station = parts.value(4);
        m_ledgerFileName.end_station = parts.value(5);
        m_ledgerFileName.com_flg = parts.value(7);
    }
    m_strLineName = line.isEmpty() ? QStringLiteral("线路名称") : line;
    m_bureau_name = bureau.isEmpty() ? QStringLiteral("路局名称") : bureau;
    ui->lineEdit_lineName->setText(m_strLineName);
    ui->lineEdit_lineName->setToolTip(m_lastLedgers.join(QStringLiteral("\n")));
    showListControl(gtunnel_ledger_struct);
    get_tunnel_interval();
    WriteDefaultPara();
    const QString msg = summary.isEmpty() ? QStringLiteral("待检测表已清空") :
        QStringLiteral("%1，共 %2 项，按里程%3排列").arg(summary.join(QStringLiteral("，")))
            .arg(static_cast<int>(gtunnel_ledger_struct.size())).arg(m_strMilDir);
    statusbar->showMessage(msg, 15000);
}

void TunnelDetection::init_tableWidget()
{
    m_tableWidget_cow = 13;
    ui->tableWidget->setColumnCount(m_tableWidget_cow);
    ui->tableWidget->setRowCount(g_program_setInfor.Table_rows);

    QStringList headerlist;
    headerlist << QStringLiteral("序号") << QStringLiteral("类型") << QStringLiteral("设备号") << QStringLiteral("设备名称")
               << QStringLiteral("线别") << QStringLiteral("起点里程") << QStringLiteral("终点里程")
               << QStringLiteral("全长") << QStringLiteral("高度") << QStringLiteral("间隔（米）")
               << QStringLiteral("检测状态") << QStringLiteral("开始存储里程")
               << QStringLiteral("停止存储里程");
    ui->tableWidget->setHorizontalHeaderLabels(headerlist);
    ui->tableWidget->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    ui->tableWidget->horizontalHeader()->setStretchLastSection(false);

    const int tableWidth = qMax(760, m_tableWidget_width - 24);
    const std::array<int, 13> columnWidths = {
        tableWidth * 4 / 100,  // 序号
        qMax(66, tableWidth * 6 / 100),  // 类型，完整显示“声屏障”
        tableWidth * 6 / 100,  // 设备号
        tableWidth * 14 / 100, // 设备名称
        tableWidth * 5 / 100,  // 线别
        tableWidth * 9 / 100,  // 起点里程
        tableWidth * 9 / 100,  // 终点里程
        tableWidth * 5 / 100,  // 全长
        tableWidth * 5 / 100,  // 高度
        tableWidth * 7 / 100,  // 设备间隔
        tableWidth * 12 / 100, // 检测结果
        tableWidth * 9 / 100,  // 开始存储里程
        tableWidth * 9 / 100   // 停止存储里程
    };

    int usedWidth = 0;
    for (int i = 0; i < m_tableWidget_cow - 1; ++i)
    {
        ui->tableWidget->setColumnWidth(i, columnWidths[i]);
        usedWidth += columnWidths[i];
    }
    ui->tableWidget->setColumnWidth(m_tableWidget_cow - 1, qMax(70, tableWidth - usedWidth));
}
void TunnelDetection::showListControl(std::vector<tunnel_data_struct> td_tmp)
{
    ui->tableWidget->clear();
    init_tableWidget();
    if (ui->tableWidget->rowCount() < static_cast<int>(td_tmp.size()))
        ui->tableWidget->setRowCount(static_cast<int>(td_tmp.size())); // 台账行数超过Table_rows时扩容，避免item为空崩溃
    for (int i = 0; i < td_tmp.size(); i++)
    {
        for (int j = 0; j < m_tableWidget_cow; j++)
        {
            QTableWidgetItem *mil_Item = new QTableWidgetItem("");
            ui->tableWidget->setItem(i, j, mil_Item);
            ui->tableWidget->item(i, j)->setTextAlignment(Qt::AlignHCenter | Qt::AlignVCenter);
        }
    }
    for (int i = 0; i < td_tmp.size(); i++)
    {
        tunnel_data_struct td = td_tmp.at(i);

        ui->tableWidget->item(i, 0)->setText(QString::number(i + 1, 10));
        ui->tableWidget->item(i, 1)->setText(td.object_type);
        ui->tableWidget->item(i, 2)->setText(td.tunnelNumber);
        ui->tableWidget->item(i, 3)->setText(td.tunnelName);
        ui->tableWidget->item(i, 4)->setText(td.tunnelType);
        ui->tableWidget->item(i, 5)->setText(QString::number(td.tunnel_startMil, 'f', 3));
        ui->tableWidget->item(i, 6)->setText(QString::number(td.tunnel_endMil, 'f', 3));
        ui->tableWidget->item(i, 7)->setText(QString::number(td.tunnel_length, 10));
        ui->tableWidget->item(i, 8)->setText(td.object_height > 0.0 ?
            QString::number(td.object_height, 'f', 2) : QStringLiteral("/"));
        ui->tableWidget->item(i, 1)->setToolTip(m_ledgerPaths.value(td.object_type));
        ui->tableWidget->item(i, 9)->setText(QStringLiteral("0"));  // 间隔距离
        ui->tableWidget->item(i, 10)->setText(QStringLiteral("/")); // 检测结果
        ui->tableWidget->item(i, 11)->setText(QStringLiteral(""));  // 开始存储里程
        ui->tableWidget->item(i, 12)->setText(QStringLiteral(""));  // 停止存储里程
    }
}
void TunnelDetection::tableContexMenuRequested(const QPoint &pos)
{
    QTableWidgetItem *selectedItem = ui->tableWidget->itemAt(pos);
    if (selectedItem && selectedItem->row() < static_cast<int>(gtunnel_ledger_struct.size()) &&
        !timerprogress_auto->isActive() && !m_manualAcqActive && !m_autoSaving)
    {
        ui->tableWidget->setCurrentCell(selectedItem->row(), selectedItem->column());
        originDataTableContextMenu->exec(QCursor::pos());
    }
}
void TunnelDetection::slotMenuClicked(QAction *act)
{
    if (act == originDataTableActionDel)
    {
        const int currentRow = ui->tableWidget->currentIndex().row();
        if (currentRow < 0 || currentRow >= static_cast<int>(gtunnel_ledger_struct.size()) ||
            timerprogress_auto->isActive() || m_manualAcqActive || m_autoSaving) return;
        m_selectedManualRow = currentRow;
        m_idx = currentRow;
        const auto& row = gtunnel_ledger_struct.at(m_idx);
        const QString strmsg = QStringLiteral("已选中%1 %2 %3").arg(row.object_type, row.tunnelNumber, row.tunnelName);
        statusbar->showMessage(strmsg);
    }
}
TunnelAutomation::Route TunnelDetection::route() const
{
    return {m_strMilDir == QStringLiteral("增加"), g_program_setInfor.rukouThreshold,
            g_program_setInfor.chukouThreshold, g_program_setInfor.TunnelMergeGapM};
}

void TunnelDetection::get_tunnel_interval()
{
    const auto direction = route();
    const int count = static_cast<int>(gtunnel_ledger_struct.size());
    for (int i = 0; i < count; ++i) {
        auto* item = ui->tableWidget->item(i, icow_table_interval);
        if (!item) continue;
        const int prev = i - 1;
        if (prev < 0 || prev >= count) {
            item->setText(QStringLiteral("—"));
            continue;
        }
        const double gap = direction.gap(gtunnel_ledger_struct[prev], gtunnel_ledger_struct[i]);
        item->setText(QString::number(qRound64(gap)));
        item->setToolTip(gap < -TunnelAutomation::epsilonM ?
            QStringLiteral("与前一项重叠，负值表示本项入口位于前一项出口之前。") :
            QStringLiteral("从前一项出口到本项入口的净距离（米）"));
    }
}
void TunnelDetection::setMileageActionSlot()
{
    pSetMileageDlg->show();
}
void TunnelDetection::Mil_over_slots(QString ss, QString ee)
{
    m_strStartMil = ss;
    m_strEndMil = ee;
    LineEdit_smil->setText(ss);
    LineEdit_emil->setText(ee);
    if (LineEdit_GD_smil != NULL && LineEdit_GD_emil != NULL)
    {
        LineEdit_GD_smil->setText(ss);
        LineEdit_GD_emil->setText(ee);
    }

    if (g_program_setInfor.ObjectType == QStringLiteral("无砟轨道"))
    {
        if ((!gtunnel_ledger_struct.empty()) && (m_idx == 0))
        {
            gtunnel_ledger_struct.at(m_idx).tunnel_startMil = ss.toDouble();
            gtunnel_ledger_struct.at(m_idx).tunnel_endMil = ee.toDouble();
            double dlength = 1000 * abs(ss.toDouble() - ee.toDouble());
            int ilength = (int)(dlength);
            gtunnel_ledger_struct.at(m_idx).tunnel_length = ilength;
        }
    }

    qDebug() << QStringLiteral("设置起始里程：") << m_strStartMil;
    qDebug() << QStringLiteral("设置终止里程：") << m_strEndMil;
    WriteDefaultPara();
}
void TunnelDetection::Mil_time_slots(double dmil, double dspeed)
{
    // 修正里程刚刷新就发布门控，不等下一次 100 ms 轮询。
    if (m_exposureSessionActive && m_exposureSessionAutomatic)
        updateAutoExposureContext();
    if (g_program_setInfor.ObjectType == QStringLiteral("无砟轨道"))
    {
        const MILEAGEINFORSTRUCT ms = m_milDirect->GetMileageInfor();
        const double pulseMileageKm = qAbs(static_cast<double>(ms.iPulseCount)) * g_program_setInfor.PulseWidth / 1000.0 / 1000.0;
        const double showmil = m_strStartMil.toDouble() +
                               (m_strMilDir == QStringLiteral("减小") ? -pulseMileageKm : pulseMileageKm);
        ui->lcdNumber_nmil->setText(QString::number(showmil, 'f', 3)); // 显示数字123456
        ui->lcdNumber_spe->setText(QString::number(dspeed, 'f', 2));   // 显示数字123456
    }
}
void TunnelDetection::cameraActionSlot()
{
    pSetCameraDlg->show_us();
    pSetCameraDlg->show_gain();
    pSetCameraDlg->show();
}
//////无砟轨道小车开闭照明动作////////////////////////////////////////////////////////////////////
void TunnelDetection::pushButton_GD_openzhaomingSlot()
{
    m_milDirect->JieTongCmd(QMilThd::A_Camera01_20_21_R3_0x08); // 相机1
    m_milDirect->JieTongCmd(QMilThd::A_Camera02_23_24_R4_0x10); // 相机2
    m_milDirect->JieTongCmd(QMilThd::A_Camera03_25_26_R5_0x20); // 相机3
    m_milDirect->JieTongCmd(QMilThd::A_Camera04_27_28_R6_0x40); // 相机4
}
void TunnelDetection::pushButton_GD_closemingzhaoSlot()
{
    m_milDirect->DuankaiCmd(QMilThd::A_Camera01_20_21_R3_0x08); // 相机1
    m_milDirect->DuankaiCmd(QMilThd::A_Camera02_23_24_R4_0x10); // 相机2
    m_milDirect->DuankaiCmd(QMilThd::A_Camera03_25_26_R5_0x20); // 相机3
    m_milDirect->DuankaiCmd(QMilThd::A_Camera04_27_28_R6_0x40); // 相机4
}
void TunnelDetection::lightActionSlot()
{
    pSetLightDlg->freshLedStatus();
    pSetLightDlg->show();
}
void TunnelDetection::limitActionSlot()
{
}
void TunnelDetection::compensationActionSlot()
{
}
void TunnelDetection::monitorActionSlot()
{
}
void TunnelDetection::paraActionSlot()
{
    pSetParaDlg->show();
}
void TunnelDetection::dataRealTimeActionSlot()
{
    if (pRrealTimeState == NULL)
    {
        pRrealTimeState = new QRrealTimeState(this);
        pRrealTimeState->setWindowTitle(QStringLiteral("数据实时状态对话框"));
    }
    pRrealTimeState->show();
}
//////GYK里程跳变过滤////////////////////////////////////////////////////////////////////
namespace {
const double kGykMaxSpeedKmh = TunnelAutomation::designSpeedKmh; // 最高时速
const double kGykSpeedMargin = 1.3;   // 速度余量（系数）
const double kGykBaseTolKm = 0.030;   // 固定容差30m（GYK本身的量化/抖动）
const int kGykResyncCount = 3;        // 连续N帧互相一致，则认为是真实跳变(如GYK里程校正)，重新建基准
}

void TunnelDetection::resetGykFilter()
{
    m_gykHasBase = false;
    m_gykCandCnt = 0;
}

bool TunnelDetection::acceptGykMileage(double newMilKm)
{
    const double vmaxKmPerSec = kGykMaxSpeedKmh / 3600.0;

    // 1) 没有基准（程序刚启动/重连）：先不采纳，需要连续几帧互相一致才建立基准
    // 2) 有基准：新值与上次采纳值之差，不能超过 (时速上限 * 间隔时间 * 余量 + 固定容差)，增大/减小都允许
    bool plausible;
    if (m_gykHasBase)
    {
        double dt = m_gykLastTimer.isValid() ? m_gykLastTimer.elapsed() / 1000.0 : 0.0;
        double limit = vmaxKmPerSec * dt * kGykSpeedMargin + kGykBaseTolKm;
        plausible = std::fabs(newMilKm - m_gykLastMil) <= limit;
    }
    else
    {
        plausible = false;
    }

    if (plausible)
    {
        m_gykLastMil = newMilKm;
        m_gykLastTimer.restart();
        m_gykCandCnt = 0;
        return true;
    }

    // 不合理：判断是不是“真实跳变”——连续多帧互相一致
    bool candOk = false;
    if (m_gykCandCnt > 0 && m_gykCandTimer.isValid())
    {
        double dtc = m_gykCandTimer.elapsed() / 1000.0;
        double limitc = vmaxKmPerSec * dtc * kGykSpeedMargin + kGykBaseTolKm;
        candOk = std::fabs(newMilKm - m_gykCandMil) <= limitc;
    }
    m_gykCandCnt = candOk ? (m_gykCandCnt + 1) : 1;
    m_gykCandMil = newMilKm;
    m_gykCandTimer.restart();

    if (m_gykCandCnt >= kGykResyncCount)
    {
        qDebug() << "GYK里程重新建立基准:" << QString::number(newMilKm, 'f', 3)
                 << "原基准:" << QString::number(m_gykLastMil, 'f', 3);
        if (m_gykHasBase)
        {
            ++m_gykResyncTotal;
            if (statusbar != NULL)
                statusbar->showMessage(QStringLiteral("GYK里程发生校正跳变：%1 → %2 km，已重建里程基准，请留意隧道里程判断")
                                           .arg(m_gykLastMil, 0, 'f', 3).arg(newMilKm, 0, 'f', 3));
        }
        m_gykHasBase = true;
        m_gykLastMil = newMilKm;
        m_gykLastTimer.restart();
        m_gykCandCnt = 0;
        return true;
    }

    ++m_gykRejectTotal;
    qDebug() << "GYK里程跳变，丢弃:" << QString::number(newMilKm, 'f', 3)
             << "上次采纳:" << QString::number(m_gykLastMil, 'f', 3)
             << "累计丢弃:" << m_gykRejectTotal;
    return false;
}

//////串口接收GYK里程////////////////////////////////////////////////////////////////////
void TunnelDetection::sp_gyk(void)
{
    // 创建QSerialPort对象
    serialPort = new QSerialPort(this);

    // 寻找并配置串口
    foreach (const QSerialPortInfo &info, QSerialPortInfo::availablePorts())
    {
        QString strPort = QStringLiteral("COM") + QString::number(g_program_setInfor.MilComPort, 10);
        if (info.portName() == strPort)
        { // 替换为你的串口名称
            serialPort->setPort(info);
            serialPort->setBaudRate(g_program_setInfor.MilComBaud);
            serialPort->setDataBits(QSerialPort::Data8);
            serialPort->setParity(QSerialPort::NoParity);
            serialPort->setStopBits(QSerialPort::OneStop);
            serialPort->setFlowControl(QSerialPort::NoFlowControl);
            break;
        }
    }

    // 打开串口
    if (!serialPort->open(QIODevice::ReadWrite))
    {
        qDebug() << "Error opening serial port";
        return;
    }

    // 连接信号槽来接收数据
    // 	connect(serialPort, &QSerialPort::readyRead, [&]() {
    // 		QByteArray data = serialPort->readAll();
    // 		// 处理接收到的数据
    // 		qDebug() << "Received:" << data.toHex();
    // 	});
    connect(serialPort, &QSerialPort::readyRead, this, &TunnelDetection::readData);
    //	connect(serialPort, SIGNAL(readyRead()), this, SLOT(readData()));
}
void TunnelDetection::readData()
{
    if (g_program_setInfor.MilType == 0) // 大铁GYK
    {
        gyk_readData();
    }
    else if (g_program_setInfor.MilType == 1) // 朔黄
    {
        // 处理接收到的数据
        // 解析出实时里程和速度
        // 正常数据帧长20字节
        // AA 55 3A 65 ED 24 65 00 00 00 03 B3 1F 02 01 6F 1A 00 01 D4
        bool milOk = false; // 本帧里程是否被采纳
        QByteArray recvData = serialPort->readAll();
        //	qDebug() << "Received1:" << recvData.toHex();
        int recv_length = recvData.size();
        // 	qDebug() << "Length using size1(): " << recv_length;
        responseData += recvData;
        int response_length = responseData.size();
        // 	qDebug() << "Received2:" << responseData.toHex();
        // 	qDebug() << "Length using size2(): " << response_length;

        QByteArray ba; // 数据帧头1002
        ba.resize(3);  // 设置字节数组的大小
        ba[0] = 0xAA;  // 赋值
        ba[1] = 0x55;
        ba[2] = 0x3A;

        int startPos = responseData.indexOf(ba);
        if (startPos == -1) // 没有帧头
        {
            responseData.clear();
            return;
        }

        // 此时有帧头
        // 再通过长度判断一下，不符合的返回，重新累加接收
        if (responseData.size() < 15) //
        {
            return;
        }

        {
            QByteArray baohan_tou_Data = responseData; // responseData.mid(startPos, responseData.length() - startPos);
            qDebug() << "Received lijc:" << baohan_tou_Data.toHex();
            qDebug() << "Length using size(): " << baohan_tou_Data;

            QByteArray shijian = baohan_tou_Data.mid(3, 4);     // 第3字节，长度4个
            QByteArray sudu = baohan_tou_Data.mid(7, 2);        // 第7字节，长度2个
            QByteArray gonglibiao = baohan_tou_Data.mid(11, 3); // 第11字节，长度4个

            qDebug() << "Received time:" << shijian.toHex();
            qDebug() << "Received speed:" << sudu.toHex();
            qDebug() << "Received mil:" << gonglibiao.toHex();

            // 恢复公里标数值
            QByteArray milByteArray;
            milByteArray = gonglibiao.mid(2, 1) + gonglibiao.mid(1, 1) + gonglibiao.mid(0, 1);
            qDebug() << "Received:" << gonglibiao.toHex();

            // 界面刷新显示里程
            bool ok;
            int value1 = milByteArray.toHex().toInt(&ok, 16);
            double m_dmil_GYK_tmp = value1 / 1000.0;
            //	qDebug() << "Received:" << m_dmil_GYK_tmp;

            // 过滤不正常的gyk里程：与上次采纳值相比，超出时速0-120km/h可能走过的距离，视为跳变，不采纳
            milOk = acceptGykMileage(m_dmil_GYK_tmp);
            if (milOk)
            {
                m_dmil_GYK = m_dmil_GYK_tmp;
                m_dmil_GYK_Cor = m_dmil_GYK; // 脉冲即将清零，不沿用上一基准的修正值
            }

            // 		QString tmp = QString::number(m_dmil_GYK, 'f', 3);
            // 		ui.lcdNumber_nmil->display(tmp);
            //	qDebug() << "Received mil:" << tmp;
            if (milOk) m_dmil_GYK_his = m_dmil_GYK;

            // 恢复速度数值
            QByteArray speedByteArray;
            speedByteArray = sudu.mid(1, 1) + sudu.mid(0, 1);

            // 界面刷新显示速度
            bool ok1;
            int spd = speedByteArray.toHex().toInt(&ok1, 16);
            if (milOk) m_dspeed_GYK = spd; // 跳变帧的速度同样不采纳
            //	ui.lcdNumber_spe->display(m_dspeed_GYK);
            qDebug() << "Received speed :" << m_dspeed_GYK;
        }
        responseData.clear();
        //	serialPort->clear(); //清空缓存区
        if (milOk) m_milDirect->SetZero(); // 丢弃帧不清零脉冲，修正里程继续基于上次有效GYK累加
        if (milOk && m_exposureSessionActive && m_exposureSessionAutomatic) updateAutoExposureContext();
    }
}
void TunnelDetection::gyk_readData()
{
    // 报文格式（DLE转义，样本见 baowen.txt）：
    //   10 02 | 长度(2字节，大端) | 类型 | 数据... | 10 03
    //   数据里的 0x10 一律发成 10 10；所以只有“不属于 10 10 转义”的 10 03 才是帧尾。
    //   例如数据里的 0x10 0x03 会发成 10 10 03，其中“10 03”是数据而不是帧尾。
    //   （旧版直接 indexOf("1003") 会把它误判为帧尾，帧被截成不足80字节后被整帧丢弃，
    //    于是这类车的里程/速度一直是0。）
    //   长度字段 = 类型字节起到帧尾前的字节数（去转义后），即 去转义内容总长 = 长度+2。
    //   帧类型0x11的长帧里含时间/速度/公里标；类型0x91等短帧不含里程，直接忽略。
    responseData += serialPort->readAll();
    if (responseData.size() > 4096) // 防止异常数据无限增长
        responseData.clear();

    const int n = responseData.size();
    int i = 0;
    int consumed = 0;      // 已处理完、可丢弃的字节数
    int frameStart = -1;   // 当前帧头位置，-1表示不在帧内
    QByteArray payload;    // 去转义后的帧内容（不含 10 02 / 10 03）

    while (i < n)
    {
        const unsigned char b = static_cast<unsigned char>(responseData.at(i));
        if (frameStart < 0)
        {
            // 帧外：只找帧头 10 02
            if (b != 0x10)
            {
                ++i;
                consumed = i;
                continue;
            }
            if (i + 1 >= n)
                break; // 只收到半个DLE，等后续字节
            if (static_cast<unsigned char>(responseData.at(i + 1)) == 0x02)
            {
                frameStart = i;
                payload.clear();
                i += 2;
            }
            else
            {
                ++i;
                consumed = i;
            }
            continue;
        }

        // 帧内
        if (b != 0x10)
        {
            payload.append(static_cast<char>(b));
            ++i;
            if (payload.size() > 1024) // 异常超长，丢弃本帧
            {
                frameStart = -1;
                consumed = i;
            }
            continue;
        }
        if (i + 1 >= n)
            break; // 等后续字节
        const unsigned char nb = static_cast<unsigned char>(responseData.at(i + 1));
        if (nb == 0x10) // 转义的数据字节 0x10
        {
            payload.append(static_cast<char>(0x10));
            i += 2;
        }
        else if (nb == 0x03) // 真正的帧尾
        {
            i += 2;
            consumed = i;
            frameStart = -1;

            // ---- 一帧完整：校验并解析 ----
            if (payload.size() < 4)
                continue;
            const int lenField = (static_cast<unsigned char>(payload.at(0)) << 8) |
                                 static_cast<unsigned char>(payload.at(1));
            if (payload.size() != lenField + 2)
            {
                qWarning() << "GYK frame length mismatch, drop. field:" << lenField
                           << "actual:" << payload.size() << payload.toHex();
                continue;
            }
            // 还原成带 10 02 / 10 03 的完整帧，沿用原来的字节偏移
            QByteArray frame;
            frame.append(static_cast<char>(0x10));
            frame.append(static_cast<char>(0x02));
            frame.append(payload);
            frame.append(static_cast<char>(0x10));
            frame.append(static_cast<char>(0x03));
            if (frame.size() < 60) // 短帧（如类型0x91）不含里程，忽略
                continue;

            QByteArray shijian = frame.mid(45, 4);    // 第46字节，长度4个
            QByteArray sudu = frame.mid(49, 3);       // 第50字节，长度3个
            QByteArray gonglibiao = frame.mid(57, 3); // 第58字节，长度3个

            // 恢复公里标数值（小端3字节，去掉B23和B22）
            QByteArray milByteArray = gonglibiao.mid(2, 1) + gonglibiao.mid(1, 1) + gonglibiao.mid(0, 1);
            milByteArray[0] = milByteArray[0] & 0x3F;
            const int value1 = milByteArray.toHex().toInt(nullptr, 16);
            const double m_dmil_GYK_tmp = value1 / 1000.0;

            // 恢复速度数值
            QByteArray speedByteArray = sudu.mid(2, 1) + sudu.mid(1, 1) + sudu.mid(0, 1);
            speedByteArray[0] = speedByteArray[0] & 0x00;
            speedByteArray[1] = speedByteArray[1] & 0x03;
            const int spd = speedByteArray.toHex().toInt(nullptr, 16);

            qDebug() << "GYK frame time:" << shijian.toHex() << "speed:" << spd
                     << "mil:" << QString::number(m_dmil_GYK_tmp, 'f', 3);

            // 过滤不正常的gyk里程：与上次采纳值相比，超出时速0-120km/h可能走过的距离，视为跳变，不采纳
            if (acceptGykMileage(m_dmil_GYK_tmp))
            {
                m_dmil_GYK = m_dmil_GYK_tmp;
                m_dmil_GYK_Cor = m_dmil_GYK; // 脉冲即将清零，不沿用上一基准的修正值
                m_dmil_GYK_his = m_dmil_GYK;
                m_dspeed_GYK = spd; // 跳变帧的速度同样不采纳
                m_milDirect->SetZero(); // 丢弃帧不清零脉冲，修正里程继续基于上次有效GYK累加
                if (m_exposureSessionActive && m_exposureSessionAutomatic) updateAutoExposureContext();
            }
        }
        else if (nb == 0x02) // 帧内又出现帧头：上一帧不完整，丢弃，从这里重新开始
        {
            frameStart = i;
            payload.clear();
            i += 2;
        }
        else // 非法转义序列：丢弃本帧
        {
            qWarning() << "GYK invalid DLE sequence, drop frame";
            frameStart = -1;
            i += 2;
            consumed = i;
        }
    }

    // 保留尚未收完的数据（半个帧/半个DLE），其余丢弃
    if (frameStart >= 0)
        responseData = responseData.mid(frameStart);
    else
        responseData = responseData.mid(consumed);
}
void TunnelDetection::timerUpDateprogress()
{
    // 获取系统现在的时间
    QDateTime dateTime = QDateTime::currentDateTime();
    ui->lineEdit_decTime->setText(dateTime.toString("yyyy-MM-dd HH:mm:ss"));

    // 刷新显示里程+速度
    if (pSetMileageDlg->m_milMode == 0)
    {
        ui->label_nmil->setText(QStringLiteral("GYK里程"));
        ui->label_spe->setText(QStringLiteral("GYK速度"));
        ui->lcdNumber_nmil->setText(QString::number(m_dmil_GYK_Cor, 'f', 3));
        ui->lcdNumber_spe->setText(QString::number(m_dspeed_GYK, 'g', 8));
    }
    else if (pSetMileageDlg->m_milMode == 1)
    {
        ui->label_nmil->setText(QStringLiteral("脉冲计数里程"));
        ui->label_spe->setText(QStringLiteral("脉冲计数速度"));
        if (g_program_setInfor.ObjectType != QStringLiteral("无砟轨道"))
        {
            MILEAGEINFORSTRUCT ms = m_milDirect->GetMileageInfor();
            ui->lcdNumber_nmil->setText(QString::number(m_dmil_GYK_Cor, 'f', 2)); // 里程，单位是米
            ui->lcdNumber_spe->setText(QString::number(m_dspeed_GYK, 'f', 2));    // 速度,公里/小时
        }
    }
}
void TunnelDetection::timerUpDateGYKMilprogress()
{
    if (g_program_setInfor.DebugMilInc1Dec0 == 1)
    {
        m_dmil_GYK += g_program_setInfor.DebugMilStepLength / 1000.0; // 每秒增加20m
    }
    else if (g_program_setInfor.DebugMilInc1Dec0 == 0)
    {
        m_dmil_GYK -= g_program_setInfor.DebugMilStepLength / 1000.0; // 每秒减少20m
    }

    m_dmil_GYK_Cor = m_dmil_GYK;
    QString tmp = QString::number(m_dmil_GYK, 'f', 3);
    ui->lcdNumber_nmil->setText(tmp);
    m_milDirect->SetZero();
    if (m_exposureSessionActive && m_exposureSessionAutomatic) updateAutoExposureContext();
}
void TunnelDetection::timerprogress_gykMil_accuracyprogress()
{
    MILEAGEINFORSTRUCT m_mileageInfor = m_milDirect->GetMileageInfor();

#if 0


	//m_dmil_GYK, m_pulse_save,g_milDirect.iPulseCount,g_program_setInfor.PulseWidth
	double mytmp = 0;
	if (abs(m_gyksave - m_dmil_GYK) == 0)
	{
		mytmp = m_gyksave;
	}
	else
	{
		mytmp = m_dmil_GYK;
		MILEAGEINFORSTRUCT ms = g_milDirect.GetMileageInfor();
		m_pulse_save = ms.iPulseCount;
	}
	if (m_strMilDir == QStringLiteral("增加"))
	{
	 //给当前m_dmil_GYK+脉冲数*脉冲宽度
		MILEAGEINFORSTRUCT ms = g_milDirect.GetMileageInfor();
		__int64 pchazhi = ms.iPulseCount - m_pulse_save;
		tmp_dmil_GYK = mytmp + pchazhi*g_program_setInfor.PulseWidth / 1000 / 1000;
		QString tmp = QString::number(m_dmil_GYK, 'f', 3);
	//	ui.lcdNumber_spe->display(tmp);

	}
	else if (m_strMilDir == QStringLiteral("减小"))
	{
		MILEAGEINFORSTRUCT ms = g_milDirect.GetMileageInfor();
		__int64 pchazhi = ms.iPulseCount - m_pulse_save;
		tmp_dmil_GYK = mytmp - pchazhi*g_program_setInfor.PulseWidth / 1000 / 1000;
		QString tmp = QString::number(tmp_dmil_GYK, 'f', 3);
	// 	ui.lcdNumber_spe->display(tmp);

		m_pulse_save = ms.iPulseCount;
		m_gyksave = mytmp;
	
	}
#endif
}
void TunnelDetection::timer_diskcapacity_progress()
{
    QString RootPath = g_program_setInfor.DataDestPath;
    int nPos1 = RootPath.indexOf('\\');
    int nPos2 = RootPath.indexOf('/');
    QString strRootPath;
    if (nPos1 > 0)
    {
        strRootPath = RootPath.left(nPos1 + 1);
    }
    if (nPos2 > 0)
    {
        strRootPath = RootPath.left(nPos2 + 1);
    }
    qDebug() << RootPath;
    qDebug() << strRootPath;
    QStorageInfo *storage = new QStorageInfo(strRootPath);
    qDebug() << "size:" << storage->bytesFree() / 1024 / 1024 / 1024 << "GB";
    qDebug() << "size:" << storage->bytesTotal() / 1024 / 1024 / 1024 << "GB";

    qint64 BFree = storage->bytesFree() / 1024 / 1024 / 1024;
    qint64 BTotal = storage->bytesTotal() / 1024 / 1024 / 1024;

    // 紧凑显示：C盘 123 / 456 GB（剩余 / 总量），完整说明放在悬浮提示里
    QString strcontext = QString(QStringLiteral("%1盘 %2 / %3 GB")).arg(strRootPath.left(1)).arg(BFree).arg(BTotal);
    LineEdit_cunchu->setText(strcontext);
    LineEdit_cunchu->setCursorPosition(0);
    LineEdit_cunchu->setToolTip(QString(QStringLiteral("%1盘，剩余%2GB，总量%3GB")).arg(strRootPath.left(1)).arg(BFree).arg(BTotal));
}

/////连接相机/////////////////////////////////////////////////////////////////////
void TunnelDetection::connectActionSlot()
{
    if (m_isBreakThd == true)
    {
        return;
    }
    // 连接相机
    startThd();
}
void TunnelDetection::startThd()
{
    m_isBreakThd = true;
    m_isCanRun = false;
    std::thread *pt1(new std::thread(runThdFun, this));
}
void TunnelDetection::stopThd()
{
    m_isBreakThd = false;
    m_isCanRun = true;
}
void TunnelDetection::pauseThd()
{
    m_isCanRun = false;
}
void TunnelDetection::runThdFun(TunnelDetection *pParameter)
{
    pParameter->sub_runThdFun();
}
void TunnelDetection::sub_runThdFun()
{
    while (m_isBreakThd)
    {
        //	std::lock_guard<std::mutex> lockGuard(my_lock);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));

        if (m_isCanRun == TRUE)
        {
            continue;
        }
        bool res = initCamera(g_program_setInfor.CameraNumber);
        if (res == true)
        {
            // 相机都连接成功了，启动显示和存储
            CAMERAINFORSTRUCT snapshot[MAXCAMNUM];
            {
                std::lock_guard<std::mutex> guard(RuntimeConfig::mutex());
                std::copy_n(g_cameraInfor, g_program_setInfor.CameraNumber, snapshot);
            }
            m_QShowThd->setCamera(m_pCamera, snapshot);
            bool res = QObject::connect(m_QShowThd, SIGNAL(threadover_Camdat_std(QPixmap, int)), this, SLOT(ShowThd_slots(QPixmap, int)));
            m_QShowThd->startThd();
            QMetaObject::invokeMethod(this, [this] {
                pSetCameraDlg->setCamera(m_pCamera);
            }, Qt::QueuedConnection);
#if 1
            // 启动存储线程
            //	int i = 0;
            for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
            {
                m_pSaveImg[i] = NULL;
                if (m_pSaveImg[i] != NULL)
                    delete m_pSaveImg[i];
                m_pSaveImg[i] = new QSaveThd(this, m_pCamera[i], snapshot[i], i);
                QObject::connect(m_pSaveImg[i], SIGNAL(thread_signal(int)), this, SLOT(save_thread_slots(int)));
                QObject::connect(m_pSaveImg[i], SIGNAL(thread_signal_stopsave(int)), this, SLOT(stop_save_thread_slots(int)));
                QObject::connect(m_pSaveImg[i], SIGNAL(thread_signal_saveerror(int,QString)), this, SLOT(save_error_slots(int,QString)));
                m_pSaveImg[i]->startThd();
            }
#endif

            m_isCanRun = TRUE;
        }
        else
        {
            m_isCanRun = FALSE;
            continue;
        }
    }
}
bool TunnelDetection::initCamera(int iSumNum)
{
    // 海康相机模式(CameraType==2)：使用前初始化一次 MVS SDK
    if (g_program_setInfor.CameraType == 2)
    {
        MV_CC_Initialize();
    }

    bool res[MAXCAMNUM] = {0};
    for (int i = 0; i < iSumNum; i++)
    {
        m_pCamera[i] = NULL;
        if (m_pCamera[i] != NULL)
            delete m_pCamera[i];
        // 根据黑白/彩色定义每帧图像的字节大小，256*2048或256*4096
        if (g_cameraInfor[i].isColorCamera == 0) // 黑白
        {
            g_cameraInfor[i].iSizeFrame = g_cameraInfor[i].ImageWidth * g_cameraInfor[i].ImageHeight;
        }
        else if (g_cameraInfor[i].isColorCamera == 1) // 彩色
        {
            g_cameraInfor[i].iSizeFrame = g_cameraInfor[i].ImageWidth * g_cameraInfor[i].ImageHeight * 3;
        }

        const CAMERAINFORSTRUCT config = [i] {
            std::lock_guard<std::mutex> guard(RuntimeConfig::mutex());
            return g_cameraInfor[i];
        }();
        if (g_program_setInfor.CameraType == 2) // 海康网口相机
        {
            m_pCamera[i] = new CHikCamera(config, m_milDirect);
        }
        else // 0=DALSA网口, 1=DALSA CamLink，沿用原 CCamera 通路
        {
            m_pCamera[i] = new CCamera(config, m_milDirect);
        }
        res[i] = m_pCamera[i]->ConnectCamera();
        if (res[i] == false)
            continue;
        else
            //	emit runThd_signals(i);
            ModernStyle::setChip(label_isConnect[i], QStringLiteral("已连接"), "ok");
        g_isConnect[i] = true;

		// Config.xml 是手动参数的权威来源：各品牌相机连接后统一下发并回读。
		const bool exposureInRange = config.ExposureTime >= config.ExposureTimeMin &&
			config.ExposureTime <= config.ExposureTimeMax;
		const bool gainInRange = config.Gain >= config.GainMin &&
			config.Gain <= config.GainMax;
		double actualExposure = 0.0;
		double actualGain = 0.0;
		const bool exposureOk = exposureInRange &&
			m_pCamera[i]->SetExpTime(config.ExposureTime) &&
			m_pCamera[i]->GetExpTime(actualExposure);
		const bool gainOk = gainInRange &&
			m_pCamera[i]->SetCamGain(config.Gain) &&
			m_pCamera[i]->GetCamGain(actualGain);
		if (!exposureOk)
			qDebug() << config.Name << QStringLiteral("Config 曝光下发或回读失败：") << config.ExposureTime;
		else
			qDebug() << config.Name << QStringLiteral("Config 曝光已生效：") << actualExposure;
		if (!gainOk)
			qDebug() << config.Name << QStringLiteral("Config 增益下发或回读失败：") << config.Gain;
		else
			qDebug() << config.Name << QStringLiteral("Config 增益已生效：") << actualGain;
    }

#if 1

    int icon_num = 0;
    for (int i = 0; i < MAXCAMNUM; i++)
    {
        if (res[i])
            icon_num++;
    }
    if (icon_num == iSumNum)
    {
        return true;
    }
    else
    {
        return false;
    }

#endif
    return true;
}
//////自动模式工作////////////////////////////////////////////////////////////////////
void TunnelDetection::autoModelActionSlot()
{
    if (!autoModelAction->isEnabled() || timerprogress_auto->isActive() || m_manualAcqActive)
        return;
    // 自动模式始终使用操作者当前看到的选项，包括仅由启动默认值勾选的情况。
    onRadioClickSlot();
    onmilRadioClickSlot();
    onchetouRadioClickSlot();
    qInfo() << "Automatic mode settings:" << m_strXB << m_strMilDir << m_strChetou;
    // 此时相机都已处于连接状态，正在刷新显示图像
    // 已得到待检测隧道列表，gtunnel_ledger_struct
    // 已得到GYK里程,m_dmil_GYK
    // 已得到行车状态,m_strXB,m_strMilDir,m_strChetou

    if (gtunnel_ledger_struct.empty()) {
        QMessageBox::information(this, QStringLiteral("自动模式"), QStringLiteral("请先加载设备台账。"));
        return;
    }
    const bool tunnelRun = g_program_setInfor.ObjectType == QStringLiteral("隧道") &&
        std::any_of(gtunnel_ledger_struct.begin(), gtunnel_ledger_struct.end(),
                    [](const auto& row) { return row.object_type.trimmed() == QStringLiteral("隧道"); });
    if (tunnelRun && g_program_setInfor.CoverControlMode < 0) {
        QMessageBox::warning(this, QStringLiteral("无法启动隧道联动"),
            QStringLiteral("请先核对 Config.xml 的 CoverControlMode 与实际接线并重启。"));
        return;
    }
    // 三类简表都已按实际进入顺序重排。启动前检查每个方向的相机配置。
    QStringList problems;
    int disabledRows = 0;
    QMap<QString,int> nonLocal;
    for (const auto& row : gtunnel_ledger_struct) {
        get_active_camera(row);
        if (!m_mapResolved || !m_mapNameParseOk || (!m_mapAnyOn && row.object_type != QStringLiteral("声屏障"))) {
            problems << QStringLiteral("第 %1 项 %2 %3，请核对线别、相机编号和配置串。")
                        .arg(row.ixh).arg(row.object_type, row.tunnelName);
            if (problems.size() >= 5) break;
        } else if (!m_mapAnyOn) ++disabledRows;
        else {
            bool local = false;
            for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
                if (g_cameraInfor[i].isWork) { local = true; break; }
            if (!local) ++nonLocal[row.object_type];
        }
    }
    renew_active_camera();
    if (!problems.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("工作相机配置异常"), problems.join(QStringLiteral("\n")));
        return;
    }
    QString strText = QStringLiteral("请确认运行行别、里程增减、车头朝向、台账和相机连接正确。");
    for (auto it = nonLocal.cbegin(); it != nonLocal.cend(); ++it)
        strText += QStringLiteral("\n%1有 %2 项在本机没有对应的工作相机，将跳过。请核对其他采集机。")
                       .arg(it.key()).arg(it.value());
    if (disabledRows) strText += QStringLiteral("\n有 %1 项声屏障的相机配置为全 0，本机不采集这些项目。").arg(disabledRows);
    if (tunnelRun)
        strText += QStringLiteral("\n接近待检设备将提前开盖开灯，相邻两项均为隧道、净间隔超过 %1 米且时间充足时自动关闭。"
                                  "\n全程结束后自动关闭防水盖和照明。请确认推杆行程范围内无障碍。")
                       .arg(g_program_setInfor.AutoCoverGapM);
    else
        strText += QStringLiteral("\n当前任务未启用隧道联动，请手动控制防水盖和照明。");
    if (tunnelRun)
        strText += g_program_setInfor.CoverControlMode == 1
            ? QStringLiteral("\n当前使用 ED1 双脉冲，请确认两机配置和推杆状态。")
            : QStringLiteral("\n当前使用原接线 R2 选向、R7 供电。");
    QMessageBox::StandardButton reply;
    reply = QMessageBox::information(this, QStringLiteral("请注意"),
                                     strText,
                                     QMessageBox::Yes | QMessageBox::Cancel);
    if (reply == QMessageBox::Cancel)
    {
        return;
    }

    get_tunnel_interval();
    if (!openCsv()) {
        QMessageBox::warning(this, QStringLiteral("无法建立检测台账"),
            QStringLiteral("未启动自动模式。请检查存储路径和写入权限。\n%1").arg(m_csvLedgerFile.fileName()));
        return;
    }
    if (m_completionBox) m_completionBox->close();
    m_detectionComplete = false;
    m_selectedManualRow = -1;
    m_equipmentEnabled = tunnelRun;
    if (tunnelRun) pSetLightDlg->beginCoverRun();
    m_sessionSaveFailed = false;
    m_missedTunnel = false;
    m_approach = {};
    pSetLightDlg->cancelQueuedCover();

    // 5.自动匹配实时里程和台账里程，
    // 每次启动自动模式都从干净状态开始（支持“停止自动模式”后再次启动）
    save_start_flag = true;
    save_stop_flag = false;
    select_tunnel_flag = true;
    myflg = true;
    m_autoSaving = false;
    m_autoSkipCurrent = false;
    m_autoGroupIndices.clear();
    m_autoGroupNumbers.clear();
    m_autoGroupNames.clear();
    m_localRecording.assign(gtunnel_ledger_struct.size(), 0);
    m_tunnelAlarm.assign(gtunnel_ledger_struct.size(), QString());
    m_tunnelHandled.assign(gtunnel_ledger_struct.size(), 0);
    m_missBaselineDone = false;
    timerprogress_auto->start();
    m_exposureSessionAutomatic = true;
    updateAutoExposureContext();
    updateAcqActionStates();
    statusbar->showMessage(QStringLiteral("自动模式已启动；可随时点击【停止自动模式】，或在自动模式下手动开始采集"));
}
void TunnelDetection::stopAutoModelActionSlot()
{
    if (!timerprogress_auto->isActive() || m_stopPrompt) return;
    if (m_autoSaving) {
        // QMessageBox 会运行嵌套事件循环。防止等待确认时自动停掉原文件或切到下一组。
        QScopedValueRollback<bool> guard(m_stopPrompt, true);
        const auto answer = QMessageBox::question(this, QStringLiteral("停止自动模式"),
            QStringLiteral("正在录制 %1。\n停止自动模式后将切换为手动采集，继续写入当前文件。"
                           "\n出洞后不会自动停止，请点击【停止采集】或按 W 结束录制。\n确认切换吗？")
                .arg(m_autoGroupNames),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes || !timerprogress_auto->isActive() || !m_autoSaving)
            return;
    }
    timerprogress_auto->stop();
    pSetLightDlg->cancelQueuedCover();
    m_detectionComplete = false;
    m_equipmentEnabled = false;
    save_start_flag = true;
    save_stop_flag = false;
    select_tunnel_flag = true;
    myflg = true;

    if (m_autoSaving) {
        // 只移交停止权。相机掩码、存储线程、台账组和已进入的曝光窗口全部保留。
        m_manualTakeover = true;
        m_manualAcqActive = true;
        m_manualOverride = false;
        m_manualStartMil = m_autoStartMil;
        m_manualStartResync = m_autoStartResync;
        m_autoSaving = false;
        for (int i : m_autoGroupIndices)
            if (localRecording(i)) auto_show_slots(i, QStringLiteral("手动接管，录制中"));
        updateAutoExposureContext();
        updateAcqActionStates();
        statusbar->showMessage(QStringLiteral("已切换为手动采集，继续录制原文件。请点击【停止采集】或按 W 结束。"));
        return;
    }

    // 手动覆盖和本机跳过的组不拥有自动录制文件，不能以自动组名收口。
    if (!m_manualAcqActive) {
        renew_active_camera();
        m_exposureSessionAutomatic = false;
        m_idx = (g_program_setInfor.ObjectType == QStringLiteral("无砟轨道")) ? 0 : -1;
    }
    m_autoSkipCurrent = false;
    m_autoGroupIndices.clear();
    m_autoGroupNumbers.clear();
    m_autoGroupNames.clear();
    for (int i = 0; i < static_cast<int>(gtunnel_ledger_struct.size()); ++i)
        if (gtunnel_ledger_struct[i].status_flag == BEINGDETECTION)
            auto_show_slots(i, QStringLiteral("自动模式已停止"));
    updateAutoExposureContext();
    updateAcqActionStates();
    statusbar->showMessage(m_manualAcqActive ?
        QStringLiteral("自动模式已停止，当前手动录制继续。请点击【停止采集】或按 W 结束。") :
        QStringLiteral("自动模式已停止，可重新启动或手动采集。"));
}

void TunnelDetection::finishManualTakeover()
{
    if (!m_manualTakeover) return;
    const double endKm = currentMileage();
    // 复用原有自动组的相机、实际起点、覆盖校验和 CSV 合并逻辑，只收口一次。
    auto_stop_acq_slots(m_idx, true);
    for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
        if (g_cameraInfor[i].isWork == 1 && (!m_pSaveImg[i] || !m_pSaveImg[i]->LastCloseOk()))
            m_sessionSaveFailed = true;
    for (int i : m_autoGroupIndices) {
        if (!localRecording(i)) continue;
        setAutoMilCell(gtunnel_ledger_struct.at(i).ixh - 1, icow_table_emil, endKm);
        auto_show_slots(i, m_sessionSaveFailed ? QStringLiteral("手动停止，存储异常") :
                           isMileageAlarmRow(i) ? QStringLiteral("手动停止，请核对里程") : QStringLiteral("手动停止"));
    }
    m_manualTakeover = false;
    m_manualAcqActive = false;
    m_autoGroupIndices.clear();
    m_autoGroupNames.clear();
    m_autoGroupNumbers.clear();
    m_autoSkipCurrent = false;
    m_idx = g_program_setInfor.ObjectType == QStringLiteral("无砟轨道") ? 0 : -1;
    renew_active_camera();
    updateAcqActionStates();
    statusbar->showMessage(m_sessionSaveFailed ? QStringLiteral("手动接管录制结束，数据或台账写入异常，请核查。")
                                               : QStringLiteral("手动接管录制结束，已写入原检测台账。"));
}

// 按当前状态启用/置灰菜单与工具栏按钮（QIcon 在禁用状态下会自动显示为灰色）
void TunnelDetection::updateAcqActionStates()
{
    if (autoModelAction == NULL || stopAutoModelAction == NULL || startAcqAction == NULL ||
        stopAcqAction == NULL || timerprogress_auto == NULL)
        return;
    const bool autoRunning = timerprogress_auto->isActive();
    const bool acquiring = m_manualAcqActive || m_autoSaving;
    m_runtimeAction->setEnabled(!autoRunning && !acquiring);
    myLoadMenu->setEnabled(!autoRunning && !acquiring);
    loadTunnelAction->setEnabled(!autoRunning && !acquiring);
    m_slopeAction->setEnabled(!autoRunning && !acquiring);
    m_barrierAction->setEnabled(!autoRunning && !acquiring);
    ui->radioButton_shang->setEnabled(!autoRunning && !acquiring);
    ui->radioButton_xia->setEnabled(!autoRunning && !acquiring);
    ui->radioButton_chetouBig->setEnabled(!autoRunning && !acquiring);
    ui->radioButton_chetouSmall->setEnabled(!autoRunning && !acquiring);
    ui->radioButton_milInc->setEnabled(!autoRunning && !acquiring);
    ui->radioButton_milDec->setEnabled(!autoRunning && !acquiring);
    autoModelAction->setEnabled(!autoRunning && !m_manualAcqActive); // 手动采集中不能启动自动模式
    stopAutoModelAction->setEnabled(autoRunning);                    // 自动模式运行期间才能停止
    startAcqAction->setEnabled(!acquiring);                          // 已在存储则不能重复开始
    stopAcqAction->setEnabled(m_manualAcqActive);                    // 只能停止“手动采集”；自动存储由自动模式/停止自动模式控制
}
// 台账表“开始/停止存储里程”列：本机本隧道没有工作相机时，显示“本机不采集”而不是里程
void TunnelDetection::setAutoMilCell(int row, int col, double mil, bool resetSkip)
{
    QTableWidgetItem *item = ui->tableWidget->item(row, col);
    if (item)
    {
        item->setText((m_autoSkipCurrent || (!m_localRecording.empty() && !localRecording(row))) ? QStringLiteral("本机不采集")
                                        : QString::number(mil, 'f', 3));
    }
    if (resetSkip)
        m_autoSkipCurrent = false;
}
// ===== GYK里程与台账里程不一致：主动提示 =====
double TunnelDetection::currentMileage() const
{
    return (g_program_setInfor.GYK0_or_COR1 == 1) ? m_dmil_GYK_Cor : m_dmil_GYK;
}
bool TunnelDetection::isMileageAlarmRow(int row) const
{
    return row >= 0 && row < static_cast<int>(m_tunnelAlarm.size()) && !m_tunnelAlarm[row].isEmpty();
}
// 对比“实际开始/结束存储里程”和台账隧道范围，不覆盖则提示；返回提示文本（空=正常）
QString TunnelDetection::evaluateCoverage(int idx, double startRec, double endRec, int resyncAtStart)
{
    if (idx < 0 || idx >= static_cast<int>(gtunnel_ledger_struct.size()))
        return QString();
    const double kTolKm = 0.002; // 2m容差，台账里程精度为米
    const tunnel_data_struct& td = gtunnel_ledger_struct.at(idx);
    const bool inc = (m_strMilDir == QStringLiteral("增加"));
    const double enterMil = inc ? td.tunnel_startMil : td.tunnel_endMil; // 入口里程
    const double exitMil = inc ? td.tunnel_endMil : td.tunnel_startMil;  // 出口里程
    const double enterGap = inc ? (startRec - enterMil) : (enterMil - startRec); // >0：入口段没录到
    const double exitGap = inc ? (exitMil - endRec) : (endRec - exitMil);        // >0：出口段没录到

    QStringList issues;
    if (enterGap > kTolKm)
        issues << QStringLiteral("入口段约%1米未录到（开始存储里程%2，设备入口里程%3）")
                      .arg(qRound(enterGap * 1000)).arg(startRec, 0, 'f', 3).arg(enterMil, 0, 'f', 3);
    if (exitGap > kTolKm)
        issues << QStringLiteral("出口段约%1米未录到（停止存储里程%2，设备出口里程%3）")
                      .arg(qRound(exitGap * 1000)).arg(endRec, 0, 'f', 3).arg(exitMil, 0, 'f', 3);
    if (m_gykResyncTotal != resyncAtStart)
        issues << QStringLiteral("录制期间GYK里程发生%1次校正跳变，请核对数据范围")
                      .arg(m_gykResyncTotal - resyncAtStart);
    if (issues.isEmpty())
        return QString();
    const QString text = issues.join(QStringLiteral("；"));
    raiseMileageAlarm(idx, text);
    return text;
}
// 手动采集停止时：对比本次采集的GYK里程范围与台账隧道范围，不一致只做提醒（不影响已存数据）。
// 目标隧道：操作者在表格里选中了隧道（手动采集且未启动自动模式）则只核对该隧道；
// 否则核对里程范围内涉及到的所有台账隧道。
void TunnelDetection::evaluateManualCoverage(double startRec, double endRec, int resyncAtStart)
{
    if (gtunnel_ledger_struct.empty())
        return; // 没加载台账，无从比较
    if (startRec <= 0.0 && endRec <= 0.0)
        return; // GYK里程无效（未建立基准）
    const double kTolKm = 0.010; // 10m容差：手动按键本身有延迟
    const double lo = std::min(startRec, endRec);
    const double hi = std::max(startRec, endRec);
    const bool inc = (m_strMilDir == QStringLiteral("增加"));

    std::vector<int> targets;
    const bool selected = (!m_manualOverride && m_idx >= 0 &&
                           m_idx < static_cast<int>(gtunnel_ledger_struct.size()));
    if (selected)
    {
        targets.push_back(m_idx);
    }
    else
    {
        for (size_t i = 0; i < gtunnel_ledger_struct.size(); ++i)
        {
            const tunnel_data_struct& td = gtunnel_ledger_struct.at(i);
            const double tl = std::min(td.tunnel_startMil, td.tunnel_endMil);
            const double th = std::max(td.tunnel_startMil, td.tunnel_endMil);
            if (hi > tl && lo < th) targets.push_back(static_cast<int>(i)); // 与本次范围有重叠
        }
    }

    if (targets.empty())
    {
        // 本次采集范围没碰到任何台账隧道：给出最近的隧道，提示GYK里程可能不准
        double best = 1e9; int bestIdx = -1;
        for (size_t i = 0; i < gtunnel_ledger_struct.size(); ++i)
        {
            const tunnel_data_struct& td = gtunnel_ledger_struct.at(i);
            const double tl = std::min(td.tunnel_startMil, td.tunnel_endMil);
            const double th = std::max(td.tunnel_startMil, td.tunnel_endMil);
            const double d = (hi <= tl) ? (tl - hi) : (lo - th);
            if (d < best) { best = d; bestIdx = static_cast<int>(i); }
        }
        if (bestIdx >= 0)
        {
            const tunnel_data_struct& td = gtunnel_ledger_struct.at(bestIdx);
            raiseMileageAlarm(-1, QStringLiteral("本次手动采集的GYK里程范围 %1~%2 km 不在台账任何设备范围内（最近设备 %3 %4，相距约%5米），GYK里程可能不准，请核对")
                                      .arg(lo, 0, 'f', 3).arg(hi, 0, 'f', 3)
                                      .arg(td.tunnelNumber, td.tunnelName).arg(qRound(best * 1000)));
        }
        return;
    }

    for (int idx : targets)
    {
        const tunnel_data_struct& td = gtunnel_ledger_struct.at(idx);
        const double tl = std::min(td.tunnel_startMil, td.tunnel_endMil);
        const double th = std::max(td.tunnel_startMil, td.tunnel_endMil);
        QStringList issues;
        if (!(hi > tl && lo < th))
        {
            const double d = (hi <= tl) ? (tl - hi) : (lo - th);
            issues << QStringLiteral("本次采集的GYK里程范围 %1~%2 km 完全不在该设备台账范围（%3~%4 km）内，相距约%5米")
                          .arg(lo, 0, 'f', 3).arg(hi, 0, 'f', 3).arg(tl, 0, 'f', 3).arg(th, 0, 'f', 3)
                          .arg(qRound(d * 1000));
        }
        else
        {
            const double lowGap = lo - tl;  // >0：小里程端没录到
            const double highGap = th - hi; // >0：大里程端没录到
            // 里程增加时小里程端是入口，里程减小时大里程端是入口
            if (lowGap > kTolKm)
                issues << QStringLiteral("%1段约%2米未录到（采集里程最%3到 %4 km，设备%5里程 %6 km）")
                              .arg(inc ? QStringLiteral("入口") : QStringLiteral("出口"))
                              .arg(qRound(lowGap * 1000)).arg(QStringLiteral("小"))
                              .arg(lo, 0, 'f', 3).arg(QStringLiteral("小里程端")).arg(tl, 0, 'f', 3);
            if (highGap > kTolKm)
                issues << QStringLiteral("%1段约%2米未录到（采集里程最%3到 %4 km，设备%5里程 %6 km）")
                              .arg(inc ? QStringLiteral("出口") : QStringLiteral("入口"))
                              .arg(qRound(highGap * 1000)).arg(QStringLiteral("大"))
                              .arg(hi, 0, 'f', 3).arg(QStringLiteral("大里程端")).arg(th, 0, 'f', 3);
        }
        if (m_gykResyncTotal != resyncAtStart)
            issues << QStringLiteral("采集期间GYK里程发生%1次校正跳变，请核对数据范围")
                          .arg(m_gykResyncTotal - resyncAtStart);
        if (!issues.isEmpty())
            raiseMileageAlarm(idx, issues.join(QStringLiteral("；")));
    }
}
// 里程已经越过隧道（状态变为已检测），但本机没有采集过它（例如GYK里程突然跳过隧道）
void TunnelDetection::checkMissedTunnels(double mil)
{
    const size_t n = gtunnel_ledger_struct.size();
    if (m_tunnelHandled.size() != n) m_tunnelHandled.assign(n, 0);
    if (m_tunnelAlarm.size() != n) m_tunnelAlarm.resize(n);
    if (!m_missBaselineDone)
    {
        if (mil <= 0.0) return; // 里程尚未有效，先不建基准
        // 首次得到有效里程：启动自动模式之前就已经过去的隧道不算漏录
        for (size_t i = 0; i < n; ++i)
            if (gtunnel_ledger_struct.at(i).status_flag == COMPLETEDETECTION) m_tunnelHandled[i] = 1;
        m_missBaselineDone = true;
        return;
    }
    for (size_t i = 0; i < n; ++i)
    {
        if (gtunnel_ledger_struct.at(i).status_flag != COMPLETEDETECTION || m_tunnelHandled[i])
            continue;
        m_tunnelHandled[i] = 1;
        if (m_manualAcqActive)
            continue; // 手动采集中，操作者已在手动录制
        m_missedTunnel = true;
        const tunnel_data_struct& td = gtunnel_ledger_struct.at(i);
        raiseMileageAlarm(static_cast<int>(i),
                          QStringLiteral("GYK里程已越过该设备（%1~%2 km），但本机未采集，请核对GYK里程")
                              .arg(td.tunnel_startMil, 0, 'f', 3).arg(td.tunnel_endMil, 0, 'f', 3));
    }
}
// 主动提示：隧道行标橙 + 状态栏 + 蜂鸣 + 非模态弹窗（不阻塞自动模式；多条提示合并到同一窗口）
void TunnelDetection::raiseMileageAlarm(int idx, const QString& text)
{
    QString name;
    if (idx >= 0 && idx < static_cast<int>(gtunnel_ledger_struct.size()))
    {
        const tunnel_data_struct& td = gtunnel_ledger_struct.at(idx);
        name = td.object_type + QStringLiteral(" ") + td.tunnelNumber + QStringLiteral(" ") + td.tunnelName;
        if (m_tunnelAlarm.size() != gtunnel_ledger_struct.size())
            m_tunnelAlarm.resize(gtunnel_ledger_struct.size());
        QString &stored = m_tunnelAlarm[idx];
        stored = stored.isEmpty() ? text : stored + QStringLiteral("；") + text;
        for (int j = 0; j < m_tableWidget_cow; ++j)
        {
            QTableWidgetItem *cell = ui->tableWidget->item(idx, j);
            if (cell) cell->setBackground(QBrush(ModernStyle::rowAlarm()));
        }
        QTableWidgetItem *result = ui->tableWidget->item(idx, icow_table_result);
        if (result) result->setToolTip(stored);
    }
    const QString msg = name.isEmpty() ? QStringLiteral("【里程异常】%1").arg(text)
                                       : QStringLiteral("【里程异常】%1：%2").arg(name, text);
    qWarning() << msg;
    statusbar->showMessage(msg);
    QApplication::beep();
    if (m_alarmBox)
    {
        m_alarmBox->setText(m_alarmBox->text() + QStringLiteral("\n\n") + msg);
    }
    else
    {
        QMessageBox *box = new QMessageBox(QMessageBox::Warning, QStringLiteral("里程异常提醒"),
                                           msg, QMessageBox::Ok, this);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setWindowModality(Qt::NonModal);
        m_alarmBox = box;
        box->show();
    }
}
bool TunnelDetection::openCsv()
{
    // 准备路径
    // 第1级固定根目录
    QString str_path = g_program_setInfor.DataDestPath;
    makeDestDir(str_path);
    // 第2级路局名称
    str_path += "\\";
    str_path += ledgerFilePart(m_bureau_name);
    makeDestDir(str_path);
    // 第3级线路名称
    str_path += "\\";
    str_path += QStringLiteral("检测台账");
    makeDestDir(str_path);

    // 准备文件名
    // 检测台账_隧道_成都局_沪昆高铁_站1-站2_检测时间_计算机标识.xls
    QString strdectfilename = QStringLiteral("检测台账_");
    strdectfilename += m_ledgerFileName.object_Type;
    strdectfilename += "_";
    strdectfilename += ledgerFilePart(m_bureau_name);
    strdectfilename += "_";
    strdectfilename += ledgerFilePart(m_strLineName);
    strdectfilename += "_";
    strdectfilename += m_ledgerFileName.xingbie;
    strdectfilename += "_";
    strdectfilename += m_ledgerFileName.start_station;
    strdectfilename += "_";
    strdectfilename += m_ledgerFileName.end_station;
    m_dateTime_ledgerFile = QDateTime::currentDateTime();
    strdectfilename += m_dateTime_ledgerFile.toString("_yyyyMMddHHmmss");
    strdectfilename += "_";
    strdectfilename += m_ledgerFileName.com_flg;
    strdectfilename += "_";
    strdectfilename += ".csv";

    str_path += "\\";
    str_path += strdectfilename;

    // 同秒重启不能截断本次自动台账或前一次手动台账。
    const QString stem = str_path.left(str_path.size() - 4);
    for (int n = 2; QFileInfo::exists(str_path); ++n)
        str_path = stem + QString::number(n) + QStringLiteral(".csv");
    m_csvLedgerFile.setFileName(str_path);

    if (m_csvLedgerFile.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::NewOnly))
    {
        QTextStream stream(&m_csvLedgerFile);
        // Excel/WPS on Windows may treat a BOM-less CSV as ANSI/GBK.
        // Write an explicit UTF-8 BOM when the ledger is created.
        stream.setEncoding(QStringConverter::Utf8);
        stream.setGenerateByteOrderMark(true);
        stream << QStringLiteral("序号,") << QStringLiteral("设备类型,") << QStringLiteral("路局,") << QStringLiteral("段名,") << QStringLiteral("线名,") << QStringLiteral("线路等级,")
               << QStringLiteral("所在区间,") << QStringLiteral("设备号,") << QStringLiteral("设备名,") << QStringLiteral("设备编码,") << QStringLiteral("行别,") << QStringLiteral("线别,")
               << QStringLiteral("起点里程,") << QStringLiteral("中心里程,") << QStringLiteral("终点里程,") << QStringLiteral("全长,") << QStringLiteral("高度,") << QStringLiteral("检测设备,")
               << QStringLiteral("检测人员,") << QStringLiteral("相机总数,") << QStringLiteral("视野总数,") << QStringLiteral("当前通道数量,") << QStringLiteral("里程增减,")
               << QStringLiteral("运行行别,") << QStringLiteral("车头朝向,") << QStringLiteral("图像文件,") << QStringLiteral("图像索引文件,")
               << QStringLiteral("检测时间,") << QStringLiteral("限界文件,") << QStringLiteral("是否彩色,") << QStringLiteral("分辨率,") << QStringLiteral("数据备注,") << "\n";

        stream.flush();
        const bool ok = stream.status() == QTextStream::Ok && m_csvLedgerFile.flush();
        m_csvLedgerFile.close();
        return ok && m_csvLedgerFile.error() == QFileDevice::NoError;
    }
    return false;
}
bool TunnelDetection::writeCsv()
{
    if (m_csvLedgerFile.open(QIODevice::Append | QIODevice::Text))
    {
        QTextStream oneStream(&m_csvLedgerFile);
        oneStream.setEncoding(QStringConverter::Utf8);

        // 当前隧道工作相机的图像文件
        QString imgFileName, idxFileName;
        for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
        {
            if (g_cameraInfor[i].isWork == 1)
            {
                if (m_pSaveImg[i] != NULL)
                {
                    imgFileName += m_pSaveImg[i]->m_str_ImgFileName;
                    imgFileName += ";";
                }
                if (m_pSaveImg[i] != NULL)
                {
                    idxFileName += m_pSaveImg[i]->m_str_IdxFileName;
                    idxFileName += ";";
                }
            }
        }
        // 单张图片宽高
        QString strWH;
        for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
        {
            if (g_cameraInfor[i].isWork == 1)
            {
                if (m_pSaveImg[i] != NULL)
                {
                    strWH += QString::number(g_cameraInfor[i].ImageWidth, 10);
                    strWH += ";";
                }
            }
        }
#if 0


		QStringList WStringList;
		QStringList HStringList;
		kuohao_to_list(g_program_setInfor.pictureWH,WStringList, HStringList);
		QString strWH = "\"";
		for (int i = 0; i < MAXCAMNUM; i++)
		{
			strWH += "(";
			strWH += WStringList.at(i);
			strWH += ",";
			strWH += HStringList.at(i);
			strWH += ")";
		}
		strWH += "\"";
#endif
        oneStream.setRealNumberPrecision(10);

        // 是否是彩色
        QString strIsColor;
        if (g_cameraInfor[0].isColorCamera == 0)
        {
            strIsColor = QStringLiteral("否");
        }
        else if (g_cameraInfor[0].isColorCamera == 1)
        {
            strIsColor = QStringLiteral("是");
        }

        // 检测时间
        QString strTime = m_dateTime.toString("yyyyMMddHHmmss\t");
        if ((!gtunnel_ledger_struct.empty()) && (m_idx >= 0)) // 为了适配无砟轨道小车的检测台账，加了=0
        {
            const bool allTunnels = std::all_of(m_autoGroupIndices.begin(), m_autoGroupIndices.end(),
                [](int i) { return gtunnel_ledger_struct.at(i).object_type == QStringLiteral("隧道"); });
            const bool aggregate = allTunnels && m_autoGroupIndices.size() > 1;
            const std::vector<int> exportRows = aggregate || m_autoGroupIndices.empty() ?
                std::vector<int>{m_idx} : m_autoGroupIndices;
            // 各工作通道数据量质检（此时 StopSave 已完成，统计已留存）
            QString remark = buildChannelSizeRemark();
            QStringList mileageNotes;
            const std::vector<int> remarkIndices = m_autoGroupIndices.empty()
                                                       ? std::vector<int>{m_idx} : m_autoGroupIndices;
            for (int tunnelIdx : remarkIndices)
            {
                if (tunnelIdx >= 0 && tunnelIdx < static_cast<int>(m_tunnelAlarm.size()) && !m_tunnelAlarm[tunnelIdx].isEmpty())
                    mileageNotes << (gtunnel_ledger_struct.at(tunnelIdx).tunnelNumber + QStringLiteral("：") + m_tunnelAlarm[tunnelIdx]);
            }
            if (!mileageNotes.isEmpty())
            {
                QString mileageNote = QStringLiteral("里程提示：") + mileageNotes.join(QStringLiteral("；"));
                mileageNote.replace(QLatin1Char(','), QStringLiteral("，"));
                mileageNote.replace(QLatin1Char('"'), QLatin1Char('\''));
                mileageNote.replace(QLatin1Char('\r'), QLatin1Char(' '));
                mileageNote.replace(QLatin1Char('\n'), QLatin1Char(' '));
                remark += QStringLiteral("；") + mileageNote;
            }
            for (const int row : exportRows) {
                if (!aggregate && !m_autoGroupIndices.empty() && !localRecording(row)) continue;
                auto td = gtunnel_ledger_struct.at(row);
                if (aggregate) {
                    td.tunnelNumber = m_autoGroupNumbers;
                    td.tunnelName = m_autoGroupNames;
                    const auto& end = gtunnel_ledger_struct.at(m_groupExit);
                    td.tunnel_startMil = qMin(td.tunnel_startMil, end.tunnel_startMil);
                    td.tunnel_endMil = qMax(td.tunnel_endMil, end.tunnel_endMil);
                    td.tunnel_centreMil = (td.tunnel_startMil + td.tunnel_endMil) / 2.0;
                    td.tunnel_length = qRound((td.tunnel_endMil - td.tunnel_startMil) * 1000.0);
                }
                const QString note = exportRows.size() > 1 ? remark + QStringLiteral("；多设备连续录制，共用图像文件") : remark;
                const QStringList cells{
                    QString::number(td.ixh), td.object_type, td.bureau_name, td.division_name, td.lineName, td.lineLevel,
                    td.section_name, td.tunnelNumber, td.tunnelName, td.tunnelCode, td.tunnelXingbie, td.tunnelType,
                    QString::number(td.tunnel_startMil, 'f', 3), QString::number(td.tunnel_centreMil, 'f', 3),
                    QString::number(td.tunnel_endMil, 'f', 3), QString::number(td.tunnel_length),
                    QString::number(td.object_height, 'g', 10), td.equipment_name, td.person_name,
                    QString::number(g_program_setInfor.CameraTotalNumber), QString::number(g_program_setInfor.ViewTotalNumber),
                    QString::number(g_program_setInfor.CameraNumber), m_strMilDir, m_strXB, m_strChetou, imgFileName, idxFileName,
                    strTime, QStringLiteral(" "), strIsColor, strWH, note
                };
                for (const auto& field : cells) oneStream << csvCell(field) << ',';
                oneStream << '\n';
            }
            oneStream.flush();
        }

        const bool ok = oneStream.status() == QTextStream::Ok && m_csvLedgerFile.flush();
        m_csvLedgerFile.close();
        return ok && m_csvLedgerFile.error() == QFileDevice::NoError;
    }
    return false;
}
// 检测台账“数据备注”：对本隧道各工作通道的采集数据量做质检。
// 各通道相机型号相同、触发一致，正常情况下各通道数据量应非常接近（例如都在 22.5GB 左右）。
// 数据量 = 包数 × 每包字节数（Zarr 当前未压缩，与磁盘实际占用一致；camdat/zarr 两种模式通用）。
// 被检查的通道：与 startSaveImage / stopSaveImage / writeCsv 一致，即当前隧道的工作相机
// （g_cameraInfor[i].isWork == 1 且存在存储线程 m_pSaveImg[i]），工作相机由台账线别、行别、
// 车头朝向和配置里的通道映射决定，不是固定的 1~N 号通道。
// 判定规则：
//   1) 工作通道收口失败 / 没有数据包                 -> 备注
//   2) 有效通道 >= 2 时，数据量明显小于（或大于）参考值 -> 备注
//      参考值：>=3 个通道取中位数；2 个通道取较大者（只判较小者偏小）
// 为避免短隧道只有几包时的正常误差造成误报，需同时满足“比例超限”和“差距不少于 kMinPacketDiff 包”。
// 返回备注文本（已去掉半角逗号、双引号和换行，可直接写入 CSV）。
// 全部正常时返回“数据质检通过”，表示本隧道已完成数据检查且未发现异常；
// 只有 1 个有效通道时无法做通道间对比，如实注明；没有工作通道则注明未质检。
QString TunnelDetection::buildChannelSizeRemark()
{
    // 文件数据量质检独立使用此阈值，与相机曝光参数无关；默认上下浮动 5%。
    const double lowPercent = std::clamp(g_program_setInfor.ChannelSizeRatioLowPercent, 0.0, 100.0);
    const double highPercent = std::clamp(g_program_setInfor.ChannelSizeRatioHighPercent, 0.0, 100.0);
    const double kRatioLow = 1.0 - lowPercent / 100.0;
    const double kRatioHigh = 1.0 + highPercent / 100.0;
    const double kMinPacketDiff = 3;  // 且差距至少这么多包才报
    const double kGB = 1024.0 * 1024.0 * 1024.0;
    // 数据量显示：>=1GB 用 GB，否则用 MB（短隧道数据量小，避免显示成 0.1GB 看不出差别）
    auto fmtSize = [kGB](double bytes) -> QString {
        return (bytes >= kGB) ? QString::number(bytes / kGB, 'f', 1) + QStringLiteral("GB")
                              : QString::number(bytes / (1024.0 * 1024.0), 'f', 0) + QStringLiteral("MB");
    };

    struct ChannelStat
    {
        int chl;            // 通道号（相机编号，取自相机名中的 N+Cam）
        double size;        // 数据量（字节）
        double packetBytes; // 每包字节数
    };
    std::vector<ChannelStat> stats;
    QStringList remarks;

    for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
    {
        if (g_cameraInfor[i].isWork != 1 || m_pSaveImg[i] == NULL) continue;
        const QSaveThd *s = m_pSaveImg[i];

        // 通道号 = 配置里的相机编号（相机名中的 "N" + "Cam"，如 5Cam_YGH5 -> 5），
        // 与 configureZarrSession 的取法一致；取不到时退回数组下标 + 1
        int chl = i + 1;
        const QRegularExpressionMatch camMatch =
            QRegularExpression(QStringLiteral("(\\d+)Cam"), QRegularExpression::CaseInsensitiveOption)
                .match(g_cameraInfor[i].Name);
        if (camMatch.hasMatch()) chl = camMatch.captured(1).toInt();

        if (!s->LastCloseOk())
        {
            QString err = s->LastError().left(60);
            if (err.isEmpty()) err = QStringLiteral("未知原因");
            remarks << QStringLiteral("通道%1收口失败(%2)").arg(chl).arg(err);
            continue;
        }
        const qint64 packets = s->LastPacketCount();
        const qint64 bytes = s->LastPacketBytes();
        if (packets <= 0 || bytes <= 0)
        {
            remarks << QStringLiteral("通道%1无数据包").arg(chl);
            continue;
        }
        stats.push_back({chl, double(packets) * double(bytes), double(bytes)});
    }

    if (stats.size() >= 2)
    {
        std::vector<double> sizes;
        for (const ChannelStat &c : stats) sizes.push_back(c.size);
        std::sort(sizes.begin(), sizes.end());
        const size_t n = sizes.size();
        double ref;
        if (n == 2) ref = sizes[1];
        else if (n % 2 == 1) ref = sizes[n / 2];
        else ref = (sizes[n / 2 - 1] + sizes[n / 2]) / 2.0;

        for (const ChannelStat &c : stats)
        {
            const double minDiff = kMinPacketDiff * c.packetBytes;
            if (c.size < ref * kRatioLow && ref - c.size >= minDiff)
            {
                remarks << QStringLiteral("通道%1数据量偏小(%2 参考%3)")
                               .arg(c.chl)
                               .arg(fmtSize(c.size))
                               .arg(fmtSize(ref));
            }
            else if (n >= 3 && c.size > ref * kRatioHigh && c.size - ref >= minDiff)
            {
                remarks << QStringLiteral("通道%1数据量偏大(%2 参考%3)")
                               .arg(c.chl)
                               .arg(fmtSize(c.size))
                               .arg(fmtSize(ref));
            }
        }
    }

    if (remarks.isEmpty())
    {
        QString passText;
        QStringList chlList;
        for (const ChannelStat &c : stats) chlList << QString::number(c.chl);
        if (stats.size() >= 2)
            passText = QStringLiteral("数据质检通过(通道%1)").arg(chlList.join(QStringLiteral("、")));
        else if (stats.size() == 1)
            passText = QStringLiteral("数据质检通过(仅通道%1有效，未做通道间对比)").arg(chlList.first());
        else
            passText = QStringLiteral("无工作通道，未质检");
        qInfo() << "Ledger data-size check:" << passText;
        return passText;
    }
    QString text = remarks.join(QStringLiteral("；"));
    text.replace(QLatin1Char(','), QStringLiteral("，"));
    text.replace(QLatin1Char('"'), QLatin1Char('\''));
    text.replace(QLatin1Char('\r'), QLatin1Char(' '));
    text.replace(QLatin1Char('\n'), QLatin1Char(' '));
    qWarning() << "Ledger data-size remark:" << text;
    return text;
}
void TunnelDetection::get_active_camera(tunnel_data_struct td)
{
    td.object_type = td.object_type.trimmed();
    td.tunnelType = td.tunnelType.trimmed();
    qInfo() << "Automatic channel selection:" << td.object_type << td.tunnelType
            << m_strXB << m_strMilDir << m_strChetou;
    // 相机工作状态置零
    renew_active_camera();
    m_mapResolved = false;
    m_mapAnyOn = false;
    m_mapNameParseOk = true;

    const auto* mapping = EquipmentPlan::cameraMap(g_program_setInfor,
        td.object_type.toStdWString(), td.tunnelType.toStdWString(),
        m_strXB.toStdWString(), m_strChetou.toStdWString());
    if (mapping) sub_get_active_camera(*mapping);
}
void TunnelDetection::sub_get_active_camera(QString strtmp)
{
    unsigned mask = 0;
    strtmp.remove(QRegularExpression(QStringLiteral("\\s+")));
    m_mapResolved = EquipmentPlan::parseMap(strtmp.toStdString(), mask);
    m_mapAnyOn = m_mapResolved && mask != 0;
    m_mapNameParseOk = true;
    if (!m_mapResolved) return;
    unsigned seen = 0;
    static const QRegularExpression pattern(QStringLiteral("(\\d+)Cam"), QRegularExpression::CaseInsensitiveOption);
    for (int i = 0; i < g_program_setInfor.CameraNumber; ++i) {
        const auto match = pattern.match(g_cameraInfor[i].Name);
        const int id = match.hasMatch() ? match.captured(1).toInt() : 0;
        if (id < 1 || id > MAXCAMNUM || (seen & (1u << (id - 1)))) {
            m_mapNameParseOk = false;
            continue;
        }
        const unsigned bit = 1u << (id - 1);
        seen |= bit;
        g_cameraInfor[i].isWork = (mask & bit) ? 1 : 0;
    }
}
void TunnelDetection::renew_active_camera()
{
    for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
    {
        g_cameraInfor[i].isWork = 0;
    }
}
void TunnelDetection::timerUpDateAutoModeprogress()
{
    if (!timerprogress_auto->isActive() || gtunnel_ledger_struct.empty() || m_closeInProgress || m_stopPrompt) return;
    const auto& p = g_program_setInfor;
    const double km = currentMileage();
    if (!std::isfinite(km) || (p.big_mil_onoff == 1 && (km < 0 || km > p.mil_threshold))) return;
    // 未收到首个可信里程时，尤其在反向行驶时，零初值不能当成越过末洞。
    if (p.ObjectType != QStringLiteral("无砟轨道") && !p.DebugTimmerSwitch && !m_gykHasBase) return;
    const auto direction = route();
    const int count = static_cast<int>(gtunnel_ledger_struct.size());
    const int first = 0;
    const double eps = TunnelAutomation::epsilonM;
    for (int i = first; i < count; ++i) {
        auto& row = gtunnel_ledger_struct[i];
        if (direction.toStop(row, km) <= eps) {
            row.status_flag = COMPLETEDETECTION;
            auto_show_slots(i, QStringLiteral("已检测"));
        } else if (direction.toStart(row, km) > eps) {
            row.status_flag = NODETECTION;
            auto_show_slots(i, QStringLiteral("未检测"));
        } else {
            row.status_flag = BEINGDETECTION;
        }
    }

    if (!m_manualAcqActive) {
        // 用组内最远出口判断停录，交接下一组则按表格末行。
        // 先停前组再开后组。独立阈值使窗口重叠但分录时，在间隔内交接。
        if (save_stop_flag && !m_autoGroupIndices.empty()) {
            const int last = m_groupLast;
            if (groupRemainingM(km) <= eps) {
                checkMissedTunnels(km);
                finishAutoTunnelGroup(last, km);
                if (!timerprogress_auto->isActive()) {
                    dealjuli();
                    return;
                }
            }
        }

        if (save_start_flag && m_autoGroupIndices.empty()) {
            int next = first;
            while (next < count && direction.toStop(gtunnel_ledger_struct[next], km) <= direction.afterM + eps)
                ++next;
            if (next < 0 || next >= count) {
                checkMissedTunnels(km);
                dealjuli();
                // 启动时已经越过末洞，或里程跳变漏过末洞，都不发关盖指令。
                finishAutomaticRun(false, km);
                return;
            }
            const auto& row = gtunnel_ledger_struct[next];
            const double remaining = direction.toStart(row, km);
            const TunnelAutomation::Timing timing{p.UncoverTime, double(m_dspeed_GYK), p.CoverControlMode == 1};
            const bool approaching = direction.toStop(row, km) > direction.afterM + eps;
            if (m_equipmentEnabled && approaching && m_approach.take(next, remaining, timing)) {
                const QString reason = QStringLiteral("%1 距录制起点 %2 米").arg(row.tunnelName)
                    .arg(qRound64(qMax(0.0, remaining)));
                pSetLightDlg->requestAutomatic(true, reason);
            }
            // 中途启动可以在洞内接管，已经越过真实出口则不补建空记录。
            if (remaining <= eps && approaching) {
                m_idx = next;
                if (!prepareAutoTunnelGroup(next) || !auto_start_acq_slots(next)) return;
                for (int member : m_autoGroupIndices)
                    setAutoMilCell(gtunnel_ledger_struct[member].ixh - 1, icow_table_smil, km);
                save_start_flag = false;
                save_stop_flag = true;
                if (m_equipmentEnabled && !pSetLightDlg->equipmentReady(true)) {
                    const QString warning = QStringLiteral("已到录制起点，防水盖或照明尚未就绪，请立即核对画面。");
                    statusbar->showMessage(warning);
                    qWarning().noquote() << warning;
                }
            }
        }
    }
    checkMissedTunnels(km);
    const int idx = find_tunnel_idxII();
    if (idx >= 0) {
        m_td = gtunnel_ledger_struct[idx];
        auto_mode_slots();
    }
    dealjuli();
}

void TunnelDetection::afterRecordedGroup(int last, int exitRow, double km, qint64 closeMs)
{
    const auto direction = route();
    const int next = last + 1;
    if (next < 0 || next >= static_cast<int>(gtunnel_ledger_struct.size())) {
        finishAutomaticRun(true, km);
        return;
    }
    if (!m_equipmentEnabled || m_manualAcqActive) return;
    const auto& previous = gtunnel_ledger_struct.at(exitRow);
    const auto& target = gtunnel_ledger_struct[next];
    if (previous.object_type.trimmed() != QStringLiteral("隧道") ||
        target.object_type.trimmed() != QStringLiteral("隧道")) return;
    const auto& p = g_program_setInfor;
    const TunnelAutomation::Timing timing{p.UncoverTime, double(m_dspeed_GYK), p.CoverControlMode == 1};
    const double gap = direction.gap(previous, target);
    double remaining = direction.toStart(target, km);
    // 落盘收口耗时也会占用洞外时间。距离由本轮采样得到，扣除保守行驶距离。
    remaining -= closeMs * qMax(TunnelAutomation::designSpeedKmh, std::abs(double(m_dspeed_GYK))) / 3600.0;
    if (pSetLightDlg->coverBusy()) remaining -= timing.oneWayM();
    if (timing.allowClose(gap, remaining, p.AutoCoverGapM)) {
        const QString reason = QStringLiteral("至 %1 的洞口净间隔 %2 米").arg(target.tunnelName).arg(qRound64(gap));
        pSetLightDlg->requestAutomatic(false, reason);
    } else if (gap > p.AutoCoverGapM + TunnelAutomation::epsilonM) {
        statusbar->showMessage(QStringLiteral("剩余距离不足以完成关盖和再次开盖，保持当前状态。"), 8000);
    }
}

void TunnelDetection::finishAutomaticRun(bool lastRecorded, double km)
{
    if (!timerprogress_auto->isActive() || m_manualAcqActive || m_autoSaving || !m_autoGroupIndices.empty())
        return;
    timerprogress_auto->stop();
    // 末组行号不能成为下一次手动测试的隐式选择。
    m_idx = g_program_setInfor.ObjectType == QStringLiteral("无砟轨道") ? 0 : -1;
    m_selectedManualRow = -1;
    m_autoSkipCurrent = false;
    m_exposureSessionAutomatic = false;
    updateAutoExposureContext();
    updateAcqActionStates();
    const bool complete = lastRecorded && !m_sessionSaveFailed && !m_missedTunnel;
    m_detectionComplete = complete && m_equipmentEnabled;
    if (!complete) {
        statusbar->showMessage(QStringLiteral("自动模式已结束，存在漏录、存储异常或未检测末项，未自动关盖关灯。"));
        return;
    }
    const QString done = QStringLiteral("已完成全部检测，当前里程 %1 km。").arg(km, 0, 'f', 3);
    statusbar->showMessage(done);
    if (!m_detectionComplete) {
        QMessageBox::information(this, QStringLiteral("检测结束"), done);
        return;
    }
    pSetLightDlg->freshLedStatus();
    if (!pSetLightDlg->needsShutdown()) return;
    // 先执行，再非阻塞通知。无人值守时无需点击确定即可完成关闭。
    pSetLightDlg->requestAutomatic(false, QStringLiteral("全部检测完成"));
    auto* box = new QMessageBox(QMessageBox::Information, QStringLiteral("全部检测完成"),
        done + QStringLiteral("\n软件已请求自动关闭尚未关闭的防水盖和照明，请留意状态栏。"),
        QMessageBox::Ok, this);
    m_completionBox = box;
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setWindowModality(Qt::NonModal);
    box->show();
}

int TunnelDetection::find_tunnel_idxII()
{
    const int count = static_cast<int>(gtunnel_ledger_struct.size());
    for (int i = 0; i < count; ++i)
        if (gtunnel_ledger_struct[i].status_flag == NODETECTION) return i;
    return -1;
}

void TunnelDetection::auto_mode_slots()
{
    auto* cell = ui->tableWidget->item(m_td.ixh - 1, icow_table_result);
    if (!cell) return;
    const auto direction = route();
    const double km = currentMileage();
    cell->setText(QStringLiteral("距录制 %1 米").arg(qRound64(qMax(0.0, direction.toStart(m_td, km)))));
    cell->setToolTip(QStringLiteral("距实际入口 %1 米，提前 %2 米开始录制")
                         .arg(qRound64(direction.toEntry(m_td, km))).arg(direction.beforeM));
}

void TunnelDetection::dealjuli()
{
    const auto direction = route();
    const double km = currentMileage();
    const int count = static_cast<int>(gtunnel_ledger_struct.size());
    for (int i = 0; i < count; ++i) {
        const auto& row = gtunnel_ledger_struct[i];
        // 分录时原录制余量可能重叠。只显示当前组在录，不能让前组在交接后又显示倒计时。
        const bool inWindow = row.status_flag == BEINGDETECTION;
        const bool handedOver = inWindow && !m_autoGroupIndices.empty() && i < m_idx &&
                                i < static_cast<int>(m_tunnelHandled.size()) && m_tunnelHandled[i];
        const bool waiting = inWindow && !m_autoGroupIndices.empty() && i > m_groupLast;
        if (handedOver) auto_show_slots(i, QStringLiteral("已检测"));
        if (waiting) auto_show_slots(i, QStringLiteral("等待分段录制"));
        const bool active = inWindow && !handedOver && !waiting;
        const bool done = handedOver || row.status_flag == COMPLETEDETECTION;
        QBrush background;
        if (isMileageAlarmRow(i)) background = QBrush(ModernStyle::rowAlarm());
        else if (active) background = QBrush(QColor(0xD9, 0xEE, 0xDF));
        else if (done) background = QBrush(QColor(0xFF, 0xF3, 0xCF));
        for (int j = 0; j < m_tableWidget_cow; ++j)
            if (auto* cell = ui->tableWidget->item(i, j)) cell->setBackground(background);
        if (!active) continue;
        if (myflg) {
            ui->tableWidget->scrollToItem(ui->tableWidget->item(i, 0), QAbstractItemView::PositionAtCenter);
            myflg = false;
        }
        const bool grouped = m_autoGroupIndices.size() > 1 &&
            std::find(m_autoGroupIndices.begin(), m_autoGroupIndices.end(), i) != m_autoGroupIndices.end();
        const bool recording = grouped || (!m_autoGroupIndices.empty() && i == m_idx);
        const double remainingM = recording ? groupRemainingM(km) : direction.toStop(row, km);
        QString text = (grouped ? QStringLiteral("连录剩余 %1 米") : QStringLiteral("检测剩余 %1 米"))
                           .arg(qRound64(qMax(0.0, remainingM)));
        if (!m_autoGroupIndices.empty() && !localRecording(i) && (grouped || i == m_idx)) text += QStringLiteral("（本机不采集）");
        if (auto* cell = ui->tableWidget->item(i, icow_table_result)) {
            cell->setText(text);
            cell->setToolTip(text);
        }
    }
}
double TunnelDetection::groupRemainingM(double km) const
{
    const auto direction = route();
    const auto& end = gtunnel_ledger_struct.at(m_groupExit);
    if (m_groupLast + 1 < static_cast<int>(gtunnel_ledger_struct.size()))
        return direction.toSplitStop(end, gtunnel_ledger_struct.at(m_groupLast + 1), km);
    return direction.toStop(end, km);
}

// 隧道净间隔严格小于 TunnelMergeGapM 才合并。实际洞口和曝光窗口各自独立。
bool TunnelDetection::prepareAutoTunnelGroup(int firstIdx)
{
    m_autoGroupIndices.clear();
    m_autoExposureWindows.clear();
    m_autoGroupNumbers.clear();
    m_autoGroupNames.clear();
    if (firstIdx < 0 || firstIdx >= static_cast<int>(gtunnel_ledger_struct.size()))
        return false;

    const auto group = EquipmentPlan::group(gtunnel_ledger_struct, firstIdx, route(), currentMileage(), isTunnelRow);
    m_groupLast = group.lastRow;
    m_autoGroupIndices = group.members;
    m_groupExit = group.exitRow;
    const int mergeDistanceMeters = g_program_setInfor.TunnelMergeGapM;

    // 合并组内相机取并集，确保相邻隧道工作相机配置不同时也不会漏采。
    QStringList numbers;
    QStringList names;
    std::vector<bool> unionWork(static_cast<size_t>(g_program_setInfor.CameraNumber), false);
    bool allResolved = true;
    bool anyConfiguredCamera = false;
    bool allCameraNamesValid = true;
    for (int tunnelIdx : m_autoGroupIndices)
    {
        const tunnel_data_struct& td = gtunnel_ledger_struct.at(tunnelIdx);
        numbers << td.tunnelNumber;
        names << td.tunnelName;
        get_active_camera(td);
        // 在合并 isWork 之前拍下本洞的相机，不能把邻洞、边坡或声屏障的相机带进来。
        unsigned tunnelMask = 0;
        allResolved = allResolved && m_mapResolved &&
                      (m_mapAnyOn || td.object_type == QStringLiteral("声屏障"));
        anyConfiguredCamera = anyConfiguredCamera || m_mapAnyOn;
        allCameraNamesValid = allCameraNamesValid && m_mapNameParseOk;
        m_localRecording.at(tunnelIdx) = 0;
        for (int camera = 0; camera < g_program_setInfor.CameraNumber; ++camera) {
            if (g_cameraInfor[camera].isWork != 1) continue;
            unionWork[static_cast<size_t>(camera)] = true;
            m_localRecording.at(tunnelIdx) = 1;
            if (camera < 32) tunnelMask |= 1u << camera;
        }
        if (tunnelMask && td.object_type.trimmed() == QStringLiteral("隧道"))
            m_autoExposureWindows.push_back({tunnelIdx, td.tunnel_startMil, td.tunnel_endMil, tunnelMask});
    }
    renew_active_camera();
    for (int camera = 0; camera < g_program_setInfor.CameraNumber; ++camera)
        g_cameraInfor[camera].isWork = unionWork[static_cast<size_t>(camera)] ? 1 : 0;

    m_mapResolved = allResolved;
    m_mapAnyOn = anyConfiguredCamera;
    m_mapNameParseOk = allCameraNamesValid;
    m_autoGroupNumbers = numbers.join(QStringLiteral("-"));
    m_autoGroupNames = names.join(QStringLiteral("-"));
    m_idx = firstIdx;
    qInfo() << "Automatic tunnel recording group size:" << m_autoGroupIndices.size()
            << m_autoGroupNumbers << m_autoGroupNames
            << "merge distance(m):" << mergeDistanceMeters;
    return true;
}

void TunnelDetection::finishAutoTunnelGroup(int endTunnelIdx, double endMileage)
{
    const std::vector<int> group = m_autoGroupIndices;
    QElapsedTimer elapsed;
    elapsed.start();
    if (m_autoSaving) {
        auto_stop_acq_slots(group.empty() ? m_idx : group.front(), true);
        for (int i = 0; i < g_program_setInfor.CameraNumber; ++i) {
            if (g_cameraInfor[i].isWork == 1 && (!m_pSaveImg[i] || !m_pSaveImg[i]->LastCloseOk()))
                m_sessionSaveFailed = true;
        }
    }
    if (m_sessionSaveFailed) {
        failAutomaticAcquisition(endTunnelIdx, QStringLiteral("数据写入或收口失败，请检查存储设备和检测台账。"));
        return;
    }

    for (int tunnelIdx : group)
    {
        if (tunnelIdx >= 0 && tunnelIdx < static_cast<int>(gtunnel_ledger_struct.size()))
            setAutoMilCell(gtunnel_ledger_struct.at(tunnelIdx).ixh - 1, icow_table_emil, endMileage, false);
    }
    if (group.empty() && endTunnelIdx >= 0 && endTunnelIdx < static_cast<int>(gtunnel_ledger_struct.size()))
        setAutoMilCell(gtunnel_ledger_struct.at(endTunnelIdx).ixh - 1, icow_table_emil, endMileage, false);

    renew_active_camera();
    m_autoSkipCurrent = false;
    m_autoGroupIndices.clear();
    m_autoGroupNumbers.clear();
    m_autoGroupNames.clear();
    select_tunnel_flag = true;
    save_start_flag = true;
    save_stop_flag = false;
    myflg = true;
    afterRecordedGroup(endTunnelIdx, m_groupExit, endMileage, elapsed.elapsed());
}

bool TunnelDetection::auto_start_acq_slots(int idx)
{
    m_idx = idx;
    const tunnel_data_struct& td = gtunnel_ledger_struct.at(idx);

    // 方向全零只允许用于明确禁用的声屏障。配置错误不能被重叠组其他相机掩盖。
    if (!m_mapResolved || !m_mapNameParseOk) {
        failAutomaticAcquisition(idx, QStringLiteral("设备相机配置无效，请核对线别、工作相机和相机编号。"));
        return false;
    }
    int localWork = 0;
    for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
        if (g_cameraInfor[i].isWork == 1) ++localWork;
    if (localWork == 0)
    {
        m_autoSaving = false;
        m_autoSkipCurrent = true;
        for (int tunnelIdx : m_autoGroupIndices)
            if (tunnelIdx >= 0 && tunnelIdx < static_cast<int>(m_tunnelHandled.size())) m_tunnelHandled[tunnelIdx] = 1;
        const QString skippedName = m_autoGroupNames.isEmpty() ? td.tunnelName : m_autoGroupNames;
        const QString explanation = m_mapAnyOn ? QStringLiteral("本机无对应相机，请确认另一台采集机")
                                               : QStringLiteral("当前声屏障相机配置为全 0");
        statusbar->showMessage(QStringLiteral("%1，%2，本机跳过并继续。").arg(skippedName, explanation));
        qInfo() << "Automatic acquisition skipped on this machine (no local work camera):"
                << td.tunnelNumber << td.tunnelName;
        return true;
    }

    m_autoSkipCurrent = false;
    const QString saveNumber = m_autoGroupNumbers.isEmpty() ? td.tunnelNumber : m_autoGroupNumbers;
    const QString saveName = m_autoGroupNames.isEmpty() ? td.tunnelName : m_autoGroupNames;
    if (!startSaveImage(saveNumber, saveName))
    {
        failAutomaticAcquisition(idx, statusbar->currentMessage());
        return false;
    }
    m_autoSaving = true;
    m_autoStartMil = currentMileage();
    m_autoStartResync = m_gykResyncTotal;
    for (int tunnelIdx : m_autoGroupIndices)
        if (tunnelIdx >= 0 && tunnelIdx < static_cast<int>(m_tunnelHandled.size())) m_tunnelHandled[tunnelIdx] = 1;
    return true;
}
void TunnelDetection::failAutomaticAcquisition(int tunnelIndex, const QString& error)
{
    timerprogress_auto->stop();
    pSetLightDlg->cancelQueuedCover();
    m_detectionComplete = false;
    stopSaveImage();
    m_autoSaving = false;
    m_autoSkipCurrent = false;
    m_autoGroupIndices.clear();
    m_autoGroupNumbers.clear();
    m_autoGroupNames.clear();
    m_exposureSessionAutomatic = false;
    updateAcqActionStates();
    save_start_flag = true;
    save_stop_flag = false;
    for (int column = 0; column < m_tableWidget_cow; ++column)
    {
        QTableWidgetItem* item = ui->tableWidget->item(tunnelIndex, column);
        if (item) item->setBackground(QBrush(ModernStyle::rowAlarm()));
    }
    QTableWidgetItem* result = ui->tableWidget->item(tunnelIndex, icow_table_result);
    if (result)
    {
        result->setText(QStringLiteral("存储失败，自动模式已停止"));
        result->setToolTip(error);
    }
    statusbar->showMessage(QStringLiteral("自动存储失败，自动模式已停止：%1").arg(error));
    qCritical() << "Automatic acquisition failed:" << tunnelIndex << error;
}
void TunnelDetection::auto_stop_acq_slots(int idx, bool checkCoverage)
{
    if (!m_autoSaving && !m_manualTakeover)
    {
        // 本机本隧道没有开始过存储（无工作相机，或根本没启动）：没有数据，不停相机、不写台账行
        return;
    }
    // 先对比实际存储里程范围与台账隧道范围（必须在写台账行之前，提示会写入“数据备注”）
    if (!m_autoGroupIndices.empty())
        m_idx = m_autoGroupIndices.front(); // 合并台账以组内第一座隧道为主，避免表格选择改变记录归属。
    if (checkCoverage)
    {
        const double endMil = currentMileage();
        if (!m_autoGroupIndices.empty())
        {
            for (int tunnelIdx : m_autoGroupIndices)
                if (localRecording(tunnelIdx)) evaluateCoverage(tunnelIdx, m_autoStartMil, endMil, m_autoStartResync);
        }
        else
        {
            evaluateCoverage(idx, m_autoStartMil, endMil, m_autoStartResync);
        }
    }
    stopSaveImage();

    // 混合任务按设备逐行写入，台账写入失败也视为本次收口失败。
    if (!writeCsv()) m_sessionSaveFailed = true;
    m_autoSaving = false;
}
void TunnelDetection::auto_show_slots(int irow, QString strText)
{
    QString text = strText;
    if (isMileageAlarmRow(irow) && strText == QStringLiteral("已检测"))
        text += QStringLiteral("（里程提示：") + m_tunnelAlarm[irow] + QStringLiteral("）");
    if (auto* cell = ui->tableWidget->item(irow, icow_table_result)) {
        cell->setText(text);
        if (!cell->toolTip().isEmpty()) cell->setToolTip(QString());
    }
}
void TunnelDetection::ShowThd_slots(QPixmap picQPixmap, int iChl)
{
    labelShowImg[iChl]->setPixmap(picQPixmap.scaled(labelShowImg[iChl]->size()));
}
void TunnelDetection::disConnectActionSlot()
{
    disConnect();
}
void TunnelDetection::disConnect()
{
    endAutoExposureSession();
    for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
    {
        if (m_pSaveImg[i] != NULL)
        {
            m_pSaveImg[i]->stopThd();
        }
    }

    if (m_QShowThd != NULL)
    {
        m_QShowThd->stopThd();
    }
    Sleep(500);
    stopThd();
    // 断开相机
    for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
    {
        if (m_pCamera[i] != NULL)
        {
            m_pCamera[i]->StopCamera();
            m_pCamera[i]->DestroyObjects();
        }
    }
    // 海康相机模式：反初始化 MVS SDK
    if (g_program_setInfor.CameraType == 2)
    {
        MV_CC_Finalize();
    }
    // 状态胶囊复位为“未连接”
    for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
        ModernStyle::setChip(label_isConnect[i], QStringLiteral("未连接"), "warn");
}
//////图像数据存储////////////////////////////////////////////////////////////////////
void TunnelDetection::updateAutoExposureContext()
{
    TunnelExposureContext context;
    context.session = m_exposureSession;
    context.cameraMask = m_exposureCameraMask;
    context.sessionActive = m_exposureSessionActive;
    if (g_program_setInfor.ObjectType.trimmed() != QStringLiteral("隧道"))
    {
        context.phase = TunnelExposurePhase::Continuous;
    }
    else if (m_exposureSessionActive && !m_exposureSessionAutomatic)
    {
        // 无隧道匹配的测试采集沿用原来的整段手动曝光策略。
        context.phase = TunnelExposurePhase::Learn;
    }
    else if (m_exposureSessionActive && m_exposureSessionAutomatic &&
             !m_autoExposureWindows.empty() &&
             (m_strMilDir == QStringLiteral("增加") || m_strMilDir == QStringLiteral("减小")))
    {
        const auto& p = g_program_setInfor;
        const double km = currentMileage();
        const bool increasing = m_strMilDir == QStringLiteral("增加");
        const bool manualWindow = m_manualAcqActive && !m_manualTakeover;
        const bool merged = manualWindow ? m_autoExposureWindows.size() > 1 : m_autoGroupIndices.size() > 1;
        if ((merged || manualWindow) && ((!p.DebugTimmerSwitch && !m_gykHasBase) ||
                       (p.big_mil_onoff == 1 && (km < 0.0 || km > p.mil_threshold))))
        {
            // 无可信位置时保持，不把无效里程当作经过某个出口。
            context.cameraMask = 0;
            m_QShowThd->setAutoExposureContext(context);
            return;
        }
        double guardM = 0.0;
        if (merged && !p.DebugTimmerSwitch && m_gykHasBase && m_gykLastTimer.isValid())
            guardM = exposureExitGuardM(km, m_gykLastMil, increasing, m_dspeed_GYK,
                                         double(m_gykLastTimer.elapsed()));

        // 不以 m_idx、组末出口或存储提前/延后距离推断洞内。未命中时默认 Hold。
        context.cameraMask = 0;
        for (auto& window : m_autoExposureWindows)
        {
            const unsigned mask = window.cameraMask & m_exposureCameraMask;
            if (!mask || !window.advance(km, increasing, p.AutoExposureEnterM,
                                        p.AutoExposureExitM, merged || manualWindow, guardM))
                continue;
            context.phase = TunnelExposurePhase::Learn;
            context.tunnelRow = window.row;
            context.cameraMask = mask;
            break;
        }
    }
    m_QShowThd->setAutoExposureContext(context);
}

void TunnelDetection::beginAutoExposureSession(unsigned cameraMask)
{
    m_exposureSessionActive = true;
    if (m_manualAcqActive) prepareManualExposure(cameraMask);
    m_exposureSessionAutomatic = m_manualAcqActive ? !m_autoExposureWindows.empty()
                                                   : timerprogress_auto->isActive();
    m_exposureCameraMask = cameraMask;
    ++m_exposureSession;
    updateAutoExposureContext();
}

void TunnelDetection::endAutoExposureSession()
{
    m_autoExposureWindows.clear();
    m_exposureSessionActive = false;
    m_exposureSessionAutomatic = false;
    m_exposureCameraMask = 0;
    updateAutoExposureContext();
}

int TunnelDetection::matchManualRow(double clickKm) const
{
    const auto& p = g_program_setInfor;
    const int count = static_cast<int>(gtunnel_ledger_struct.size());
    if (count == 0) return -1;
    if (p.ObjectType == QStringLiteral("无砟轨道")) return 0;
    const int selected = m_selectedManualRow >= 0 && m_selectedManualRow < count ? m_selectedManualRow : -1;
    // 原有右键指定的边坡和声屏障仍按选中项存储，自动匹配只查隧道。
    if (selected >= 0 && !isTunnelRow(gtunnel_ledger_struct[selected])) return selected;
    if ((!p.DebugTimmerSwitch && !m_gykHasBase) || !std::isfinite(clickKm) ||
        (p.big_mil_onoff == 1 && (clickKm < 0 || clickKm > p.mil_threshold))) return -1;
    return EquipmentPlan::manualTunnel(gtunnel_ledger_struct, route(), clickKm, selected, isTunnelRow);
}

void TunnelDetection::prepareManualExposure(unsigned cameraMask)
{
    m_autoExposureWindows.clear();
    if (!cameraMask || m_manualRow < 0 || m_manualRow >= static_cast<int>(gtunnel_ledger_struct.size()) ||
        g_program_setInfor.ObjectType.trimmed() != QStringLiteral("隧道")) return;
    const auto& anchor = gtunnel_ledger_struct.at(m_manualRow);
    if (!isTunnelRow(anchor)) return;
    const auto direction = route();
    // 只在曝光窗口的副本上平移。禁止回写 GYK、修正里程、台账或存储路径。
    const double offsetKm = direction.exposureOffsetKm(anchor, m_manualStartMil);
    const auto group = EquipmentPlan::group(gtunnel_ledger_struct, m_manualRow, direction,
        (std::numeric_limits<double>::quiet_NaN)(), isTunnelRow);
    for (int index : group.members) {
        const auto& row = gtunnel_ledger_struct[index];
        if (!isTunnelRow(row)) continue;
        m_autoExposureWindows.push_back({index, row.tunnel_startMil + offsetKm,
                                        row.tunnel_endMil + offsetKm, cameraMask});
    }
    qInfo() << "Manual AE only, click km" << m_manualStartMil << "offset m" << offsetKm * 1000.0
            << "entry km" << direction.entry(anchor) + offsetKm
            << "exit km" << direction.exitKm(anchor) + offsetKm;
}

void TunnelDetection::startAcqActionSlot()
{
    if (!startAcqAction->isEnabled() || m_manualAcqActive || m_autoSaving || m_stopPrompt)
        return;
    // 在执行磁盘检查、建目录和准备存储线程之前先锁定点击里程。
    const double clickKm = currentMileage();
    const int resync = m_gykResyncTotal;
    const int target = matchManualRow(clickKm);
    QString zarrError, zarrSummary;
    if (!configureZarrSession(&zarrError, &zarrSummary)) {
        QMessageBox::critical(this, QStringLiteral("Zarr 采集预检失败"), zarrError);
        return;
    }
    const bool overrideInAuto = timerprogress_auto->isActive();
    QString number;
    QString name;
    if (target >= 0) {
        const auto& td = gtunnel_ledger_struct.at(target);
        number = td.tunnelNumber;
        name = td.tunnelName;
    }
    if (overrideInAuto && m_equipmentEnabled)
        pSetLightDlg->requestAutomatic(true, QStringLiteral("自动模式下手动采集"));

    // 手动使用所有已就绪的本机相机，不沿用自动末组的工作相机掩码。
    for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
        g_cameraInfor[i].isWork = (g_isConnect[i] && m_pCamera[i] && m_pSaveImg[i]) ? 1 : 0;
    m_manualAcqActive = true;
    m_manualOverride = overrideInAuto;
    m_manualStartMil = clickKm;
    m_manualStartResync = resync;
    m_manualRow = target;
    if (!overrideInAuto) m_idx = target;
    if (!startSaveImage(number, name)) {
        m_manualAcqActive = false;
        m_manualOverride = false;
        m_manualRow = -1;
        updateAcqActionStates();
        return;
    }
    m_selectedManualRow = -1;
    m_manualCsvReady = false;
    if (!overrideInAuto) {
        m_detectionComplete = false;
        if (m_completionBox) m_completionBox->close();
        if (target >= 0) {
            if (target < static_cast<int>(m_tunnelAlarm.size())) m_tunnelAlarm[target].clear();
            m_manualCsvReady = openCsv();
        }
    }
    QString msg = QStringLiteral("手动采集中，目录 %1").arg(recordingDirectoryName(number, name, target < 0));
    if (!overrideInAuto && target >= 0 && !m_manualCsvReady)
        msg += QStringLiteral("。无法创建检测台账，请检查写入权限。");
    if (!zarrSummary.isEmpty()) msg += QStringLiteral("  ") + zarrSummary;
    statusbar->showMessage(msg, 15000);
    updateAcqActionStates();
}
bool TunnelDetection::startSaveImage(QString sdNumber, QString sdName)
{
    QStringList activeCameras;
    QStringList unavailableCameras;
    for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
    {
        if (g_cameraInfor[i].isWork != 1) continue;
        activeCameras << g_cameraInfor[i].Name;
        if (!g_isConnect[i] || m_pCamera[i] == NULL || m_pSaveImg[i] == NULL)
            unavailableCameras << g_cameraInfor[i].Name;
    }
    if (activeCameras.isEmpty())
    {
        if (m_manualAcqActive) {
            statusbar->showMessage(QStringLiteral("本机没有已就绪的相机或存储线程，请检查连接。"));
            return false;
        }
        statusbar->showMessage(QStringLiteral("本机未匹配到工作相机，请核对台账线别、行别“%1”、车头朝向“%2”和通道映射")
                                   .arg(m_strXB, m_strChetou));
        return false;
    }
    if (!unavailableCameras.isEmpty())
    {
        statusbar->showMessage(QStringLiteral("工作相机或存储线程尚未就绪：%1")
                                   .arg(unavailableCameras.join(QStringLiteral("、"))));
        return false;
    }
    QString zarrError;
    if (!configureZarrSession(&zarrError))
    {
        qCritical() << "Zarr acquisition preflight failed:" << zarrError;
        statusbar->showMessage(QStringLiteral("Zarr 预检失败：%1").arg(zarrError));
        return false;
    }
    // 建立文件夹
    // 第1级固定根目录
    QString str_path = g_program_setInfor.DataDestPath;
    makeDestDir(str_path);
    // 第2级路局名称
    str_path += "\\";
    str_path += ledgerFilePart(m_bureau_name);
    makeDestDir(str_path);
    // 第3级线路名称
    str_path += "\\";
    str_path += ledgerFilePart(m_strLineName);
    makeDestDir(str_path);
    // 第4级隧道号-隧道名称
    str_path += "\\";
    const QString directoryName = recordingDirectoryName(sdNumber, sdName, m_manualAcqActive && m_manualRow < 0);
    str_path += directoryName;
    makeDestDir(str_path);
    // 第5级总的检测开始的时间
    str_path += "\\";
    m_dateTime = QDateTime::currentDateTime();
    str_path += m_dateTime.toString("yyyyMMddHHmmss");
    const QString sessionPath = str_path;
    for (int n = 2; QFileInfo::exists(str_path); ++n)
        str_path = sessionPath + QStringLiteral("_") + QString::number(n);
    makeDestDir(str_path);
    // 第6级acq
    str_path += "\\";
    str_path += "acq";
    makeDestDir(str_path);

    // 第一阶段只准备全部通道的存储目标，避免部分相机已经采集、部分相机启动失败。
    QStringList storageErrors;
    for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
    {
        if (g_cameraInfor[i].isWork == 1)
        {
            // 文件名:年月日时分秒_相机名称_运行行别_里程增减_车头朝向.camdat
            QString str_FileName = m_dateTime.toString("yyyyMMddHHmmss");
            str_FileName += "-";
            str_FileName += g_cameraInfor[i].Name;
            str_FileName += "-";
            str_FileName += m_strXB;
            str_FileName += "-";
            str_FileName += m_strMilDir;
            str_FileName += "-";
            str_FileName += m_strChetou;
            str_FileName += QStringLiteral(".camdatx.tmp");

            if (m_pSaveImg[i] != NULL)
            {
                if (!m_pSaveImg[i]->StartSave(str_path, str_FileName))
                {
                    storageErrors << QStringLiteral("通道 %1（%2）：%3")
                                         .arg(i + 1).arg(g_cameraInfor[i].Name,
                                                       m_pSaveImg[i]->LastError());
                }
            }

            qDebug() << str_FileName;
        }
    }
    if (!storageErrors.isEmpty())
    {
        for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
        {
            if (m_pSaveImg[i] != NULL && g_isSave[i].load()) m_pSaveImg[i]->StopSave();
        }
        statusbar->showMessage(QStringLiteral("采集启动失败：%1")
                                   .arg(storageErrors.join(QStringLiteral("；"))));
        return false;
    }
    unsigned exposureMask = 0;
    for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
        if (g_cameraInfor[i].isWork == 1 && m_pCamera[i] != NULL && g_isSave[i].load())
            exposureMask |= 1u << i;
    beginAutoExposureSession(exposureMask);
    for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
    {
        if (g_cameraInfor[i].isWork == 1 && m_pCamera[i] != NULL && g_isSave[i].load())
        {
            m_pCamera[i]->StartAcquisition();
            ModernStyle::setChip(label_isSave[i], QStringLiteral("等待数据"), "wait");
        }
    }
    qInfo() << (m_manualAcqActive ? "Manual acquisition started:" : "Automatic acquisition started:") << directoryName
            << "cameras:" << activeCameras << "path:" << str_path;
    return true;
}

bool TunnelDetection::configureZarrSession(QString *error, QString *summary)
{
    if (error) error->clear();
    if (summary) summary->clear();
    const bool zarrEnabled = g_program_setInfor.SaveZarr != 0;
    const bool normalize = zarrEnabled && g_program_setInfor.ZarrNormalize != 0;
    ZarrSessionRulePlan plan;

    if (normalize)
    {
        const QString ruleMileage = (m_strMilDir == QStringLiteral("增加"))
                                        ? QStringLiteral("增大") : m_strMilDir;
        const QString ruleHead = ZarrSessionRules::deriveChetouDirection(m_strMilDir, m_strChetou);
        if (ruleHead.isEmpty())
        {
            if (error) *error = QStringLiteral("无法由里程方向“%1”和车头朝向“%2”推导正向/反向")
                                    .arg(m_strMilDir, m_strChetou);
            return false;
        }
        plan = ZarrSessionRules::compute(QString(), m_strXB, ruleMileage, ruleHead,
                                         g_program_setInfor.ZarrMachineId.trimmed().toUpper());
        if (!plan.ok)
        {
            if (error) *error = plan.error;
            return false;
        }
        if (plan.incomplete)
        {
            if (error) *error = QStringLiteral("规则 %1 尚未标定，只允许 raw Zarr 采集").arg(plan.ruleId);
            return false;
        }
        if (!plan.channels.isEmpty() && plan.channels.first().reorder)
        {
            if (error) *error = QStringLiteral("规则 %1 需要跨包倒序；流式采集无法在未知总长度时安全完成，请设置 ZarrNormalize=0 采集 raw Zarr")
                                    .arg(plan.ruleId);
            return false;
        }
    }

    for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
    {
        if (m_pSaveImg[i] == NULL) continue;
        ZarrChannelRule channel;
        int cameraId = i + 1;
        const QRegularExpressionMatch cameraMatch =
            QRegularExpression(QStringLiteral("(\\d+)Cam"), QRegularExpression::CaseInsensitiveOption)
                .match(g_cameraInfor[i].Name);
        if (cameraMatch.hasMatch()) cameraId = cameraMatch.captured(1).toInt();
        if (normalize && !ZarrSessionRules::channelForCamera(plan, cameraId, &channel))
        {
            if (error) *error = QStringLiteral("规则 %1 不包含当前相机 %2（编号 %3）")
                                    .arg(plan.ruleId).arg(g_cameraInfor[i].Name).arg(cameraId);
            return false;
        }
        m_pSaveImg[i]->ConfigureZarrRule(normalize, channel, plan.ruleId,
                                         m_strXB,
                                         (m_strMilDir == QStringLiteral("增加")) ? QStringLiteral("增大") : m_strMilDir,
                                         ZarrSessionRules::deriveChetouDirection(m_strMilDir, m_strChetou),
                                         g_program_setInfor.ZarrMachineId.trimmed().toUpper());
    }

    if (summary && zarrEnabled)
    {
        *summary = normalize
                       ? QStringLiteral("Zarr v3 在线转正：规则 %1，机器 %2，收口抽样回读=%3")
                             .arg(plan.ruleId).arg(g_program_setInfor.ZarrMachineId)
                             .arg(g_program_setInfor.ZarrVerifyOnClose != 0 ? QStringLiteral("开") : QStringLiteral("关"))
                       : QStringLiteral("Zarr v3 raw 采集：最小剩余空间 %1 GB，收口抽样回读=%2")
                             .arg(g_program_setInfor.ZarrMinFreeGB)
                             .arg(g_program_setInfor.ZarrVerifyOnClose != 0 ? QStringLiteral("开") : QStringLiteral("关"));
    }
    return true;
}
void TunnelDetection::makeDestDir(QString strValue)
{
    QDir dir(strValue);
    if (!dir.exists())
    {
        bool res = dir.mkdir(strValue);
        if (res == false)
        {
            QString strText = QStringLiteral("建立路径：");
            strText += strValue;
            strText += QStringLiteral("  失败");
            QMessageBox::StandardButton reply;
            reply = QMessageBox::question(this, QStringLiteral("敬请注意"),
                                          strText,
                                          QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel);
        }
    }
}
void TunnelDetection::stopAcqActionSlot()
{
    if (!stopAcqAction->isEnabled() || !m_manualAcqActive)
        return;
    if (m_manualTakeover) {
        finishManualTakeover();
        return;
    }
    endAutoExposureSession();
    // 第一阶段先停全部相机，避免等待前一通道 Zarr 收口时后续通道继续采集。
    for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
    {
        if (m_pCamera[i] != NULL) m_pCamera[i]->StopAcquisition();
    }
    // 第二阶段逐通道等待异步写、索引校验和抽样回读完成。
    for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
    {
        if (!m_pSaveImg[i]) continue;
        const bool wasRecording = g_isSave[i].load();
        if (!m_pSaveImg[i]->StopSave() && wasRecording && m_manualOverride) m_sessionSaveFailed = true;
    }

    // 手动采集停止：核对本次GYK里程范围与台账隧道范围，不一致则提醒（先于写台账，提示会进“数据备注”）
    evaluateManualCoverage(m_manualStartMil, currentMileage(), m_manualStartResync);
    // 仅独立且已匹配的手动采集写入自己的 CSV，测试目录不接续上一份自动台账。
    if (m_manualCsvReady && !m_manualOverride && m_manualRow >= 0 && !writeCsv())
        statusbar->showMessage(QStringLiteral("手动采集已结束，检测台账写入失败，请核查。"));
    m_manualCsvReady = false;
    m_manualRow = -1;
    const bool wasOverride = m_manualOverride && timerprogress_auto->isActive();
    m_manualAcqActive = false;
    m_manualOverride = false;
    if (wasOverride && !gtunnel_ledger_struct.empty() && m_autoGroupIndices.empty()) {
        const auto direction = route();
        const int last = EquipmentPlan::finalExit(gtunnel_ledger_struct, direction);
        const auto& row = gtunnel_ledger_struct[last];
        if ((m_gykHasBase || g_program_setInfor.DebugTimmerSwitch) &&
            direction.toStop(row, currentMileage()) <= TunnelAutomation::epsilonM &&
            direction.toEntry(row, m_manualStartMil) >= -TunnelAutomation::epsilonM)
            finishAutomaticRun(true, currentMileage());
    }
    updateAcqActionStates();
}
void TunnelDetection::stopSaveImage()
{
    endAutoExposureSession();
    for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
    {
        if (g_cameraInfor[i].isWork == 1)
        {
            if (m_pCamera[i] != NULL) m_pCamera[i]->StopAcquisition();
        }
    }
    for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
    {
        if (g_cameraInfor[i].isWork == 1)
        {
            if (m_pSaveImg[i] != NULL) m_pSaveImg[i]->StopSave();
        }
    }
}
void TunnelDetection::viewHelpActionSlot()
{
}
void TunnelDetection::save_thread_slots(int iChlV)
{
    if (g_isSave[iChlV].load())
        ModernStyle::setChip(label_isSave[iChlV], QStringLiteral("正在存储"), "saving");
}
void TunnelDetection::stop_save_thread_slots(int iChlV)
{
    if (!g_isSave[iChlV].load() && label_isSave[iChlV]->text() != QStringLiteral("存储失败"))
        ModernStyle::setChip(label_isSave[iChlV], QStringLiteral("停止存储"), "idle");
}
bool TunnelDetection::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::KeyPress && isActiveWindow() &&
        g_program_setInfor.ObjectType == QStringLiteral("隧道") &&
        timerprogress_auto != NULL)
    {
        QKeyEvent *keyEvent = static_cast<QKeyEvent *>(event);
        if (keyEvent->modifiers() == Qt::NoModifier && !keyEvent->isAutoRepeat())
        {
            if (keyEvent->key() == Qt::Key_Q)
            {
                if (startAcqAction->isEnabled()) startAcqAction->trigger();
                return true;
            }
            if (keyEvent->key() == Qt::Key_W)
            {
                if (stopAcqAction->isEnabled()) stopAcqAction->trigger();
                return true;
            }
        }
    }
    return QMainWindow::eventFilter(watched, event);
}
void TunnelDetection::save_error_slots(int iChlV, QString error)
{
    if (iChlV >= 0 && iChlV < MAXCAMNUM)
    {
        m_exposureCameraMask &= ~(1u << iChlV);
        updateAutoExposureContext();
    }
    if (iChlV >= 0 && iChlV < MAXCAMNUM && label_isSave[iChlV] != NULL)
        ModernStyle::setChip(label_isSave[iChlV], QStringLiteral("存储失败"), "error");
    statusbar->showMessage(QStringLiteral("通道 %1 存储失败：%2").arg(iChlV + 1).arg(error));
    if (timerprogress_auto->isActive() || m_manualTakeover) m_sessionSaveFailed = true;
    qCritical() << "Storage failure channel" << (iChlV + 1) << error;
    if (timerprogress_auto->isActive() && m_autoSaving && !save_start_flag &&
        m_idx >= 0 && m_idx < static_cast<int>(gtunnel_ledger_struct.size()))
    {
        const int tunnelIndex = m_idx;
        const QString message = QStringLiteral("通道 %1：%2").arg(iChlV + 1).arg(error);
        // 收口失败也可能在持有存储锁时同步发出，下一轮事件循环再停止其他通道。
        QMetaObject::invokeMethod(this, [this, tunnelIndex, message]() {
            if (timerprogress_auto->isActive())
                failAutomaticAcquisition(tunnelIndex, message);
        }, Qt::QueuedConnection);
    }
}
void TunnelDetection::closeEvent(QCloseEvent *event)
{
    if (m_closeInProgress) { event->ignore(); return; }
    QScopedValueRollback<bool> closing(m_closeInProgress, true);
    bool saving = false;
    for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
        saving = saving || g_isSave[i].load();
    if (saving)
    {
        const QMessageBox::StandardButton answer = QMessageBox::warning(
            this, QStringLiteral("正在收口采集数据"),
            QStringLiteral("程序将先停止相机并等待 Zarr/camidx 完成收口。确认退出吗？"),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
        if (answer != QMessageBox::Yes)
        {
            event->ignore();
            return;
        }
        if (m_manualTakeover) {
            finishManualTakeover();
        } else {
            for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
                if (m_pCamera[i] != NULL) m_pCamera[i]->StopAcquisition();
            for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
                if (m_pSaveImg[i] != NULL) m_pSaveImg[i]->StopSave();
        }
    }
    // 确认退出后不再接受自动里程触发。半途退出只等当前动作完成，绝不追加关盖。
    timerprogress_auto->stop();
    if (m_completionBox) m_completionBox->close();
    if (m_detectionComplete) {
        pSetLightDlg->freshLedStatus();
        const bool request = pSetLightDlg->needsShutdown();
        if (request || pSetLightDlg->automaticClosing()) {
            if (request) pSetLightDlg->requestAutomatic(false, QStringLiteral("全部检测完成，退出软件"));
            QMessageBox::information(this, QStringLiteral("自动关闭设备"),
                QStringLiteral("全部检测已完成，软件将自动关闭尚未关闭的防水盖和照明，动作完成后退出。"));
        }
    } else {
        pSetLightDlg->cancelQueuedCover();
    }
    if (pSetLightDlg->coverBusy()) {
        // 保持 Qt 事件循环，使推杆定时器能走完断电和恢复方向两个步骤。
        QEventLoop wait;
        connect(pSetLightDlg, &QSetLightDlg::coverIdle, &wait, &QEventLoop::quit);
        setEnabled(false);
        statusbar->showMessage(QStringLiteral("等待防水盖当前动作完成后退出…"));
        if (pSetLightDlg->coverBusy()) wait.exec();
        setEnabled(true);
    }
    if (m_detectionComplete) pSetLightDlg->freshLedStatus();
    if (m_detectionComplete && !pSetLightDlg->equipmentReady(false)) {
        const auto answer = QMessageBox::warning(this, QStringLiteral("设备关闭未确认"),
            QStringLiteral("未能确认关盖指令完成或照明断开。请检查推杆及控制卡。仍要退出吗？"),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
        if (answer != QMessageBox::Yes) { event->ignore(); return; }
    }
    endAutoExposureSession();
    m_QShowThd->stopThd();
    m_milDirect->StopCount();
    event->accept();
}
