#include "TunnelDetection.h"
#include "HikCamera.h"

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

    setWindowTitle(QStringLiteral("隧道图像采集程序V2.12"));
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
        LoadIniFile();
    }
    else
    {
        // 读入
        LoadIniFile();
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
    originDataTableActionDel->setText(QStringLiteral("选中该隧道，进行手动控制采集"));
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
    pSetLightDlg->setWindowTitle(QStringLiteral("设置照明-防水盖开闭"));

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

    // 提示是否自动加载台账
    if (!m_csvPathFileName.isEmpty())
    {
        QString strText = QStringLiteral("是否自动加载上次检测的设备简表？");
        strText += "\r\n";
        QFileInfo fi(m_csvPathFileName);
        strText += fi.fileName();
        QMessageBox::StandardButton reply;
        reply = QMessageBox::information(this, QStringLiteral("敬请注意"),
                                         strText,
                                         QMessageBox::Yes | QMessageBox::Cancel);
        if (reply == QMessageBox::Yes)
        {
            loadledgerFile(m_csvPathFileName);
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
    writeToXmlElement(ProInforElement, "UncoverTime", QString::number(g_program_setInfor.UncoverTime, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "ShowThdTime", QString::number(g_program_setInfor.ShowThdTime, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "rukouThreshold", QString::number(g_program_setInfor.rukouThreshold, 10).toStdString().c_str());
    writeToXmlElement(ProInforElement, "chukouThreshold", QString::number(g_program_setInfor.chukouThreshold, 10).toStdString().c_str());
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

    writeToXmlElement(ProInforElement, "danxian", g_program_setInfor.danxian.toStdString().c_str());
    writeToXmlElement(ProInforElement, "shuang_xia_da", g_program_setInfor.shuang_xia_da.toStdString().c_str());
    writeToXmlElement(ProInforElement, "shuang_xia_xiao", g_program_setInfor.shuang_xia_xiao.toStdString().c_str());
    writeToXmlElement(ProInforElement, "shuang_shang_da", g_program_setInfor.shuang_shang_da.toStdString().c_str());
    writeToXmlElement(ProInforElement, "shuang_shang_xiao", g_program_setInfor.shuang_shang_xiao.toStdString().c_str());

    writeToXmlElement(ProInforElement, "xia_da_zuo", g_program_setInfor.xia_da_zuo.toStdString().c_str());
    writeToXmlElement(ProInforElement, "xia_xiao_zuo", g_program_setInfor.xia_xiao_zuo.toStdString().c_str());
    writeToXmlElement(ProInforElement, "shang_da_you", g_program_setInfor.shang_da_you.toStdString().c_str());
    writeToXmlElement(ProInforElement, "shang_xiao_you", g_program_setInfor.shang_xiao_you.toStdString().c_str());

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
    // 设置输入文件
    QString filePath = QCoreApplication::applicationDirPath() + "/Config.xml";
    char xmlPath[RouteInfoSize];
    strcpy(xmlPath, filePath.toLocal8Bit().data());

    TiXmlDocument *mydoc = new TiXmlDocument(xmlPath);
    if (!mydoc->LoadFile())
        return false;
    TiXmlElement *rootElement = mydoc->RootElement();

    ////程序配置信息PROINFOR///////program_set_struct/////////////////////////////
    TiXmlElement *genElement = rootElement->FirstChildElement("program_infor");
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

    if ((genElement->FirstChildElement("danxian") != NULL) && (genElement->FirstChildElement("danxian")->FirstChild() != NULL))
        g_program_setInfor.danxian = QString(genElement->FirstChildElement("danxian")->FirstChild()->Value());
    if ((genElement->FirstChildElement("shuang_xia_da") != NULL) && (genElement->FirstChildElement("shuang_xia_da")->FirstChild() != NULL))
        g_program_setInfor.shuang_xia_da = QString(genElement->FirstChildElement("shuang_xia_da")->FirstChild()->Value());
    if ((genElement->FirstChildElement("shuang_xia_xiao") != NULL) && (genElement->FirstChildElement("shuang_xia_xiao")->FirstChild() != NULL))
        g_program_setInfor.shuang_xia_xiao = QString(genElement->FirstChildElement("shuang_xia_xiao")->FirstChild()->Value());
    if ((genElement->FirstChildElement("shuang_shang_da") != NULL) && (genElement->FirstChildElement("shuang_shang_da")->FirstChild() != NULL))
        g_program_setInfor.shuang_shang_da = QString(genElement->FirstChildElement("shuang_shang_da")->FirstChild()->Value());
    if ((genElement->FirstChildElement("shuang_shang_xiao") != NULL) && (genElement->FirstChildElement("shuang_shang_xiao")->FirstChild() != NULL))
        g_program_setInfor.shuang_shang_xiao = QString(genElement->FirstChildElement("shuang_shang_xiao")->FirstChild()->Value());

    if ((genElement->FirstChildElement("xia_da_zuo") != NULL) && (genElement->FirstChildElement("xia_da_zuo")->FirstChild() != NULL))
        g_program_setInfor.xia_da_zuo = QString(genElement->FirstChildElement("xia_da_zuo")->FirstChild()->Value());
    if ((genElement->FirstChildElement("xia_xiao_zuo") != NULL) && (genElement->FirstChildElement("xia_xiao_zuo")->FirstChild() != NULL))
        g_program_setInfor.xia_xiao_zuo = QString(genElement->FirstChildElement("xia_xiao_zuo")->FirstChild()->Value());
    if ((genElement->FirstChildElement("shang_da_you") != NULL) && (genElement->FirstChildElement("shang_da_you")->FirstChild() != NULL))
        g_program_setInfor.shang_da_you = QString(genElement->FirstChildElement("shang_da_you")->FirstChild()->Value());
    if ((genElement->FirstChildElement("shang_xiao_you") != NULL) && (genElement->FirstChildElement("shang_xiao_you")->FirstChild() != NULL))
        g_program_setInfor.shang_xiao_you = QString(genElement->FirstChildElement("shang_xiao_you")->FirstChild()->Value());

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
    loadTunnelAction = new QAction(QIcon(":/images/loadtunnel.png"), QStringLiteral("&设备简表"), this);
    loadTunnelAction->setStatusTip(QStringLiteral("加载设备简表"));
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

    // 帮助菜单
    myhelpMenu = menuBar()->addMenu(QStringLiteral("&帮助"));
    myhelpMenu->addAction(viewHelpAction);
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
namespace
{
// 解析台账里程单元格：纯数字(km) 或 K123+456 格式。
// 成功返回 true；失败返回 false，并在 reason 中写明原因。
bool parseLedgerMileage(const QString &raw, double *out, QString *reason)
{
    const QString s = raw.trimmed();
    if (s.isEmpty())
    {
        *reason = QStringLiteral("缺失");
        return false;
    }
    double v = 0.0;
    if (s.indexOf('K', 0) != -1)
    {
        v = k_mil_to_km(s);
    }
    else
    {
        bool ok = false;
        v = s.toDouble(&ok);
        if (!ok)
        {
            *reason = QStringLiteral("无法识别(\"%1\")").arg(s);
            return false;
        }
    }
    if (!std::isfinite(v) || v <= 0.0)
    {
        *reason = QStringLiteral("无效(\"%1\")").arg(s);
        return false;
    }
    *out = v;
    return true;
}
} // namespace

void TunnelDetection::loadTunnelActionSlot()
{
    QString filename = QFileDialog::getOpenFileName(this, "Choose csv File", gprogram_tempInfor.tmp_path_file, ("csv File(*.*)"));
    if (filename.isEmpty())
        return;
    // m_csvPathFileName 在 loadledgerFile 校验通过后才更新，避免把有问题的文件记成“上次台账”
    loadledgerFile(filename);
}
void TunnelDetection::loadledgerFile(QString filename)
{
    // ---------- 1. 读文件 ----------
    QFile csvfile(filename);
    if (!csvfile.open(QIODevice::ReadOnly))
    {
        QMessageBox::warning(this, QStringLiteral("加载台账失败"),
                             QStringLiteral("无法打开文件：\n%1").arg(filename));
        return;
    }
    QByteArray data = csvfile.readAll();
    csvfile.close();

    QString csvText = QString::fromUtf8(data);
    if (csvText.contains(QChar::ReplacementCharacter))
    {
        csvText = QString::fromLocal8Bit(data);
    }

    const QStringList lines = csvText.split('\n'); // 每行以\n区分
    const QStringList header = lines.value(0).remove('\r').split(','); // 表头
    const int kMinCols = 19; // 代码里最多访问到 tempbar[18]
    if (header.size() < kMinCols)
    {
        QMessageBox::warning(this, QStringLiteral("加载台账失败"),
                             QStringLiteral("表头列数不足(实际%1列，至少需要%2列)，请检查台账文件格式。")
                                 .arg(header.size())
                                 .arg(kMinCols));
        return;
    }

    // ---------- 2. 解析到临时容器，全部校验通过后才写入全局台账 ----------
    std::vector<tunnel_data_struct> newLedger;
    std::vector<int> lineNos; // 与 newLedger 一一对应的文件行号（表头为第1行）
    QStringList errors;       // 致命问题：缺失/无法识别，会导致程序异常
    QStringList warnings;     // 异常问题：起止里程方向与其他隧道不一致等

    for (int i = 1; i < lines.count(); i++)
    {
        const QString line = QString(lines.at(i)).remove('\r');
        // 跳过空行以及 Excel 导出的纯逗号行（",,,,,,"）
        if (QString(line).remove(',').remove(' ').isEmpty())
            continue;

        const int lineNo = i + 1;
        QStringList tempbar = line.split(','); // 一行中的单元格以，区分
        const QString ident = QStringLiteral("第%1行[%2 %3]")
                                  .arg(lineNo)
                                  .arg(tempbar.value(7).trimmed(), tempbar.value(8).trimmed());

        if (tempbar.size() != header.size())
        {
            errors << QStringLiteral("%1：列数不对(实际%2列，表头%3列)，数据可能缺失或多了逗号")
                          .arg(ident)
                          .arg(tempbar.size())
                          .arg(header.size());
            continue;
        }

        // 起始/终止里程是必需项，缺失或无法识别都会导致后续崩溃
        double sMil = 0.0, eMil = 0.0, cMil = 0.0;
        QString reason;
        const bool sOk = parseLedgerMileage(tempbar[12], &sMil, &reason);
        if (!sOk)
            errors << QStringLiteral("%1：起始里程%2").arg(ident, reason);
        reason.clear();
        const bool eOk = parseLedgerMileage(tempbar[14], &eMil, &reason);
        if (!eOk)
            errors << QStringLiteral("%1：终止里程%2").arg(ident, reason);
        if (!sOk || !eOk)
            continue;
        // 中心里程不是关键数据：缺失/无效时用起止里程的中点代替
        if (!parseLedgerMileage(tempbar[13], &cMil, &reason))
            cMil = (sMil + eMil) / 2.0;

        tunnel_data_struct tunnel_data;
        tunnel_data.ixh = tempbar[0].toInt();    // 序号（加载完成后会统一改成行序号）
        tunnel_data.object_type = tempbar[1];    // 检测对象类型：隧道、声屏障
        tunnel_data.bureau_name = tempbar[2];    // 局名
        tunnel_data.division_name = tempbar[3];  // 段名
        tunnel_data.lineName = tempbar[4];       // 线路名称
        tunnel_data.lineLevel = tempbar[5];      // 线路等级
        tunnel_data.section_name = tempbar[6];   // 区间
        tunnel_data.tunnelNumber = tempbar[7];   // 设备号
        tunnel_data.tunnelName = tempbar[8];     // 设备名称
        tunnel_data.tunnelCode = tempbar[9];     // 设备编码
        tunnel_data.tunnelXingbie = tempbar[10]; // excel中的行别，指的是程序和comInfo中的隧道单双线
        tunnel_data.tunnelType = tempbar[11];    // excel中的线别,指的是程序和comInfo中的隧道上下行
        tunnel_data.tunnel_startMil = sMil;      // 起始里程(km)
        tunnel_data.tunnel_centreMil = cMil;     // 中心里程(km)
        tunnel_data.tunnel_endMil = eMil;        // 终止里程(km)
        tunnel_data.tunnel_length = qRound(tempbar[15].toFloat());                      // 设备长度
        tunnel_data.object_height = tempbar[16].toFloat();                              // 高度
        tunnel_data.equipment_name = tempbar[17];                                       // 检测设备
        tunnel_data.person_name = tempbar[18].remove(QChar('\r'), Qt::CaseInsensitive); // 检测人员

        newLedger.push_back(tunnel_data);
        lineNos.push_back(lineNo);
    }

    if (newLedger.empty() && errors.isEmpty())
    {
        errors << QStringLiteral("台账中没有读取到任何数据行");
    }

    // ---------- 3. 起止里程方向一致性检查（以多数为准） ----------
    int nInc = 0, nDec = 0; // 入口小出口大 / 入口大出口小
    for (size_t k = 0; k < newLedger.size(); k++)
    {
        if (newLedger[k].tunnel_startMil < newLedger[k].tunnel_endMil)
            nInc++;
        else if (newLedger[k].tunnel_startMil > newLedger[k].tunnel_endMil)
            nDec++;
    }
    const bool haveMajority = (nInc != nDec);
    const bool majorityInc = (nInc > nDec);
    for (size_t k = 0; k < newLedger.size(); k++)
    {
        const tunnel_data_struct &t = newLedger[k];
        const QString ident = QStringLiteral("第%1行[%2 %3]")
                                  .arg(lineNos[k])
                                  .arg(t.tunnelNumber.trimmed(), t.tunnelName.trimmed());
        const QString range = QStringLiteral("(起始%1，终止%2)")
                                  .arg(t.tunnel_startMil, 0, 'f', 3)
                                  .arg(t.tunnel_endMil, 0, 'f', 3);
        if (t.tunnel_startMil == t.tunnel_endMil)
        {
            warnings << QStringLiteral("%1：起始里程与终止里程相同%2").arg(ident, range);
        }
        else if (haveMajority && ((t.tunnel_startMil < t.tunnel_endMil) != majorityInc))
        {
            warnings << QStringLiteral("%1：起止里程方向与其他隧道相反，其他为%2%3")
                            .arg(ident,
                                 majorityInc ? QStringLiteral("入口小里程、出口大里程")
                                             : QStringLiteral("入口大里程、出口小里程"),
                                 range);
        }
    }
    if (!haveMajority && (nInc + nDec) > 1)
    {
        warnings << QStringLiteral("入口小→出口大与入口大→出口小的隧道数量相同(各%1条)，无法判断哪些数据有误，请检查整张台账。").arg(nInc);
    }

    // ---------- 4. 弹窗提醒 ----------
    auto showIssues = [this](QMessageBox::Icon icon, const QString &title, const QString &head,
                             const QStringList &items, QMessageBox::StandardButtons btns) -> int
    {
        const int kMaxShow = 10;
        QString text = head;
        for (int k = 0; k < items.size() && k < kMaxShow; ++k)
            text += QStringLiteral("\n") + items.at(k);
        if (items.size() > kMaxShow)
            text += QStringLiteral("\n……（共%1处，完整列表见“显示详细信息”）").arg(items.size());
        QMessageBox box(icon, title, text, btns, this);
        if (items.size() > kMaxShow)
            box.setDetailedText(items.join(QStringLiteral("\n")));
        if (btns & QMessageBox::No)
            box.setDefaultButton(QMessageBox::No);
        return box.exec();
    };

    if (!errors.isEmpty())
    {
        showIssues(QMessageBox::Critical, QStringLiteral("台账数据有误"),
                   QStringLiteral("台账存在缺失或无法识别的数据，已取消加载。\n请修正csv文件后重新加载：\n"),
                   errors + warnings, QMessageBox::Ok);
        return; // 全局台账保持原样，不会被半截数据污染
    }
    if (!warnings.isEmpty())
    {
        const int ret = showIssues(QMessageBox::Warning, QStringLiteral("台账数据异常"),
                                   QStringLiteral("发现以下数据可能有误，继续加载会导致自动模式无法正常触发这些隧道：\n"),
                                   warnings, QMessageBox::Yes | QMessageBox::No);
        if (ret != QMessageBox::Yes)
            return;
        // 提示框文案里的“是否继续”由按钮含义表达：Yes=仍然加载
    }

    // ---------- 5. 校验通过，写入全局台账 ----------
    // 序号统一按行顺序重排：自动模式里用 ixh-1 当表格行号，csv序号为空/不连续会越界崩溃
    for (size_t k = 0; k < newLedger.size(); k++)
        newLedger[k].ixh = static_cast<int>(k) + 1;

    gtunnel_ledger_struct = newLedger; // 整体替换，重复加载不会再叠加旧数据

    QFileInfo qfinfor(filename);
    m_ledgerFileName = Get_imgName_infor(qfinfor.fileName());
    m_csvPathFileName = filename; // 记录用于下次自动加载

    // 显示线路名称
    m_strLineName = gtunnel_ledger_struct.at(0).lineName;
    ui->lineEdit_lineName->setText(m_strLineName);
    m_bureau_name = gtunnel_ledger_struct.at(0).bureau_name;

    // 显示隧道简表
    showListControl(gtunnel_ledger_struct);

    gprogram_tempInfor.tmp_path_file = qfinfor.absolutePath();
    WriteDefaultPara();
}
void TunnelDetection::init_tableWidget()
{
    m_tableWidget_cow = 13;
    ui->tableWidget->setColumnCount(m_tableWidget_cow);
    ui->tableWidget->setRowCount(g_program_setInfor.Table_rows);

    QStringList headerlist;
    headerlist << QStringLiteral("序号") << QStringLiteral("类型") << QStringLiteral("设备号") << QStringLiteral("设备名称")
               << QStringLiteral("线别") << QStringLiteral("起点里程") << QStringLiteral("终点里程")
               << QStringLiteral("全长") << QStringLiteral("高度") << QStringLiteral("设备间隔")
               << QStringLiteral("检测状态") << QStringLiteral("开始存储里程")
               << QStringLiteral("停止存储里程");
    ui->tableWidget->setHorizontalHeaderLabels(headerlist);
    ui->tableWidget->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    ui->tableWidget->horizontalHeader()->setStretchLastSection(false);

    const int tableWidth = qMax(760, m_tableWidget_width - 24);
    const std::array<int, 13> columnWidths = {
        tableWidth * 4 / 100,  // 序号
        tableWidth * 6 / 100,  // 类型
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
        // 高度
        if (td.object_type == QStringLiteral("声屏障"))
        {
            ui->tableWidget->item(i, 8)->setText(QString::number(td.object_height, 'f', 2));
        }
        else if (td.object_type == QStringLiteral("隧道"))
        {
            ui->tableWidget->item(i, 8)->setText(QStringLiteral("/"));
        }

        ui->tableWidget->item(i, 9)->setText(QStringLiteral("0"));  // 间隔距离
        ui->tableWidget->item(i, 10)->setText(QStringLiteral("/")); // 检测结果
        ui->tableWidget->item(i, 11)->setText(QStringLiteral(""));  // 开始存储里程
        ui->tableWidget->item(i, 12)->setText(QStringLiteral(""));  // 停止存储里程
    }
}
void TunnelDetection::tableContexMenuRequested(const QPoint &pos)
{
    QTableWidgetItem *selectedItem = ui->tableWidget->itemAt(pos);
    if (selectedItem != nullptr)
    {
        originDataTableContextMenu->exec(QCursor::pos());
    }
}
void TunnelDetection::slotMenuClicked(QAction *act)
{
    if (act == originDataTableActionDel)
    {
        int currentRow = ui->tableWidget->currentIndex().row();
        // 		QString str1 = ui->tableWidget->item(currentRow, 0)->text();//取出当前行第1列内容
        // 		QString str2 = ui->tableWidget->item(currentRow, 7)->text();//取出当前行第2列内容
        // 		QString str = ui->tableWidget->item(currentRow, 3)->text();//取出字符串

        // 																  //	int str3 = ui->tableWidget->item(currentRow, 2)->text.toInt();//取出当前行第3列内容

        // 		int i = 9;
        //
        // 		int num = str.toInt();//转成int

        m_idx = currentRow;
        QString strmsg = QStringLiteral("当前选中的隧道是：%1").arg(gtunnel_ledger_struct.at(m_idx).tunnelNumber);
        strmsg += gtunnel_ledger_struct.at(m_idx).tunnelName;

         //	msgLable->setText(strmsg);
        statusbar->showMessage(strmsg);
    }
}
void TunnelDetection::get_tunnel_interval()
{
    if (m_strMilDir == QStringLiteral("增加"))
    {
        for (int i = 1; i < gtunnel_ledger_struct.size(); i++)
        {
            tunnel_data_struct td1 = gtunnel_ledger_struct.at(i - 1);
            tunnel_data_struct td2 = gtunnel_ledger_struct.at(i);
            double dinterval = td2.tunnel_startMil - td1.tunnel_endMil;
            dinterval = dinterval * 1000;
            ui->tableWidget->item(i, icow_table_interval)->setText(QString::number((int)dinterval, 10));
        }
    }
    else if (m_strMilDir == QStringLiteral("减小"))
    {
        for (int i = gtunnel_ledger_struct.size() - 1 - 1; i > 0; i--)
        {
            tunnel_data_struct td1 = gtunnel_ledger_struct.at(i);
            tunnel_data_struct td2 = gtunnel_ledger_struct.at(i + 1);
            double dinterval = td2.tunnel_startMil - td1.tunnel_endMil;
            dinterval = dinterval * 1000;
            ui->tableWidget->item(i, icow_table_interval)->setText(QString::number((int)dinterval, 10));
        }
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
const double kGykMaxSpeedKmh = 120.0; // 最高时速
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
                m_dmil_GYK_his = m_dmil_GYK;
                m_dspeed_GYK = spd; // 跳变帧的速度同样不采纳
                m_milDirect->SetZero(); // 丢弃帧不清零脉冲，修正里程继续基于上次有效GYK累加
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

    QString tmp = QString::number(m_dmil_GYK, 'f', 3);
    ui->lcdNumber_nmil->setText(tmp);
    m_milDirect->SetZero();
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
            m_QShowThd->setCamera(m_pCamera, g_cameraInfor);
            bool res = QObject::connect(m_QShowThd, SIGNAL(threadover_Camdat_std(QPixmap, int)), this, SLOT(ShowThd_slots(QPixmap, int)));
            m_QShowThd->startThd();
            pSetCameraDlg->setCamera(m_pCamera);
#if 1
            // 启动存储线程
            //	int i = 0;
            for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
            {
                m_pSaveImg[i] = NULL;
                if (m_pSaveImg[i] != NULL)
                    delete m_pSaveImg[i];
                m_pSaveImg[i] = new QSaveThd(this, m_pCamera[i], g_cameraInfor[i], i);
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

        if (g_program_setInfor.CameraType == 2) // 海康网口相机
        {
            m_pCamera[i] = new CHikCamera(g_cameraInfor[i], m_milDirect);
        }
        else // 0=DALSA网口, 1=DALSA CamLink，沿用原 CCamera 通路
        {
            m_pCamera[i] = new CCamera(g_cameraInfor[i], m_milDirect);
        }
        res[i] = m_pCamera[i]->ConnectCamera();
        if (res[i] == false)
            continue;
        else
            //	emit runThd_signals(i);
            ModernStyle::setChip(label_isConnect[i], QStringLiteral("已连接"), "ok");
        g_isConnect[i] = true;

		// Config.xml 是手动参数的权威来源：各品牌相机连接后统一下发并回读。
		const bool exposureInRange = g_cameraInfor[i].ExposureTime >= g_cameraInfor[i].ExposureTimeMin &&
			g_cameraInfor[i].ExposureTime <= g_cameraInfor[i].ExposureTimeMax;
		const bool gainInRange = g_cameraInfor[i].Gain >= g_cameraInfor[i].GainMin &&
			g_cameraInfor[i].Gain <= g_cameraInfor[i].GainMax;
		double actualExposure = 0.0;
		double actualGain = 0.0;
		const bool exposureOk = exposureInRange &&
			m_pCamera[i]->SetExpTime(g_cameraInfor[i].ExposureTime) &&
			m_pCamera[i]->GetExpTime(actualExposure);
		const bool gainOk = gainInRange &&
			m_pCamera[i]->SetCamGain(g_cameraInfor[i].Gain) &&
			m_pCamera[i]->GetCamGain(actualGain);
		if (!exposureOk)
			qDebug() << g_cameraInfor[i].Name << QStringLiteral("Config 曝光下发或回读失败：") << g_cameraInfor[i].ExposureTime;
		else
			qDebug() << g_cameraInfor[i].Name << QStringLiteral("Config 曝光已生效：") << actualExposure;
		if (!gainOk)
			qDebug() << g_cameraInfor[i].Name << QStringLiteral("Config 增益下发或回读失败：") << g_cameraInfor[i].Gain;
		else
			qDebug() << g_cameraInfor[i].Name << QStringLiteral("Config 增益已生效：") << actualGain;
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

    // 提示已正确设置检测信息；加载设备台账；连接相机；打开防水盖；打开照明
    QString strText = QStringLiteral("请确认启动自动采集模式之前，务必确认完成以下操作：");
    strText += "\r\n";
    strText += QStringLiteral("1、设置正确的运行行别、里程增减、车头朝向；");
    strText += "\r\n";
    strText += QStringLiteral("2、加载设备台账；");
    strText += "\r\n";
    strText += QStringLiteral("3、连接相机；");
    strText += "\r\n";
    strText += QStringLiteral("4、打开防水盖；");
    strText += "\r\n";
    strText += QStringLiteral("5、打开照明。");
    QMessageBox::StandardButton reply;
    reply = QMessageBox::information(this, QStringLiteral("请注意"),
                                     strText,
                                     QMessageBox::Yes | QMessageBox::Cancel);
    if (reply == QMessageBox::Cancel)
    {
        return;
    }

    if (gtunnel_ledger_struct.empty())
    {
        QMessageBox::StandardButton reply;
        reply = QMessageBox::information(this, QStringLiteral("请注意"),
                                         QStringLiteral("未加载设备台账"),
                                         QMessageBox::Yes | QMessageBox::Cancel);
        if (reply == QMessageBox::Cancel)
        {
            return;
        }
    }
    // 计算隧道间隔
    get_tunnel_interval();

    // 建立检测台账
    openCsv();

#if 0
	//打开防水盖
	pSetLightDlg->pushButton_openGaizieSlot();
	//打开照明
	for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
	{
		pSetLightDlg->open_camera_light(i);
	}

#endif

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
    m_tunnelAlarm.assign(gtunnel_ledger_struct.size(), QString());
    m_tunnelHandled.assign(gtunnel_ledger_struct.size(), 0);
    m_missBaselineDone = false;
    timerprogress_auto->start();
    m_exposureSessionAutomatic = true;
    updateAutoExposureContext();
    updateAcqActionStates();
    statusbar->showMessage(QStringLiteral("自动模式已启动；可随时点击【停止自动模式】，或在自动模式下手动开始采集"));
#if 0

	//1.连接相机，显示但不存储
	//所有相机都连接，但是满足条件的才工作

	//2.打开防水盖，测试照明，亮5秒灭

	//3.限界连接，显示但不存储

	//4.补偿连接，显示但不存储

	//5.自动匹配实时里程和台账里程，若满足条件，则开始存储数据，自动启停。直到待检测隧道检测完毕
	//（1）根据里程推断待检测的隧道
	//（2）根据单双线和上下行，推断工作相机

#endif
}
void TunnelDetection::stopAutoModelActionSlot()
{
    if (!timerprogress_auto->isActive())
        return;

    const int activeAutoTunnel = m_autoGroupIndices.empty() ? m_idx : m_autoGroupIndices.front();
    const bool inRange = (activeAutoTunnel >= 0 && activeAutoTunnel < static_cast<int>(gtunnel_ledger_struct.size()));
    if (m_autoSaving || !m_autoGroupIndices.empty())
    {
        QString name;
        if (inRange)
            name = m_autoGroupIndices.size() > 1
                       ? (m_autoGroupNumbers + QStringLiteral("-") + m_autoGroupNames)
                       : (gtunnel_ledger_struct.at(activeAutoTunnel).tunnelNumber + gtunnel_ledger_struct.at(activeAutoTunnel).tunnelName);
        const QMessageBox::StandardButton answer = QMessageBox::question(
            this, QStringLiteral("停止自动模式"),
            QStringLiteral("当前正在自动存储：%1\n停止自动模式将同时结束本次存储并写入检测台账，确认停止吗？").arg(name),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes)
            return;
    }

    // 先停定时器，避免停止过程中再次进入自动判断
    timerprogress_auto->stop();

    if (m_autoSaving || !m_autoGroupIndices.empty())
    {
        const int idx = activeAutoTunnel;
        const double mil = (g_program_setInfor.GYK0_or_COR1 == 1) ? m_dmil_GYK_Cor : m_dmil_GYK;
        if (idx >= 0 && idx < static_cast<int>(m_tunnelAlarm.size()))
            m_tunnelAlarm[idx] = QStringLiteral("操作员手动停止自动模式，本隧道可能未录完整");
        auto_stop_acq_slots(idx, false); // 停止存储并写合并台账（不弹覆盖提示）
        const std::vector<int> group = m_autoGroupIndices;
        if (!group.empty())
        {
            for (int tunnelIdx : group)
                if (tunnelIdx >= 0 && tunnelIdx < static_cast<int>(gtunnel_ledger_struct.size()))
                    setAutoMilCell(gtunnel_ledger_struct.at(tunnelIdx).ixh - 1, icow_table_emil, mil, false);
        }
        else if (idx >= 0 && idx < static_cast<int>(gtunnel_ledger_struct.size()))
        {
            setAutoMilCell(gtunnel_ledger_struct.at(idx).ixh - 1, icow_table_emil, mil, true);
        }
        m_autoGroupIndices.clear();
        m_autoGroupNumbers.clear();
        m_autoGroupNames.clear();
        m_autoSkipCurrent = false;
    }
    renew_active_camera();

    // 复位自动模式状态机，便于再次启动
    save_start_flag = true;
    save_stop_flag = false;
    select_tunnel_flag = true;
    myflg = true;
    m_autoSkipCurrent = false;
    m_autoGroupIndices.clear();
    m_autoGroupNumbers.clear();
    m_autoGroupNames.clear();
    m_exposureSessionAutomatic = false;
    m_idx = (g_program_setInfor.ObjectType == QStringLiteral("无砟轨道")) ? 0 : -1;

    // 正在检测中的隧道行：提示自动模式已停止
    for (size_t i = 0; i < gtunnel_ledger_struct.size(); ++i)
    {
        if (gtunnel_ledger_struct.at(i).status_flag == BEINGDETECTION)
        {
            QTableWidgetItem *item = ui->tableWidget->item(static_cast<int>(i), icow_table_result);
            if (item) item->setText(QStringLiteral("自动模式已停止"));
        }
    }

    updateAutoExposureContext();
    updateAcqActionStates();
    statusbar->showMessage(QStringLiteral("自动模式已停止；可重新点击【自动模式】，或手动采集"));
}
// 按当前状态启用/置灰菜单与工具栏按钮（QIcon 在禁用状态下会自动显示为灰色）
void TunnelDetection::updateAcqActionStates()
{
    if (autoModelAction == NULL || stopAutoModelAction == NULL || startAcqAction == NULL ||
        stopAcqAction == NULL || timerprogress_auto == NULL)
        return;
    const bool autoRunning = timerprogress_auto->isActive();
    const bool acquiring = m_manualAcqActive || m_autoSaving;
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
        item->setText(m_autoSkipCurrent ? QStringLiteral("本机不采集")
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
        issues << QStringLiteral("入口段约%1米未录到（开始存储里程%2，隧道入口里程%3）")
                      .arg(qRound(enterGap * 1000)).arg(startRec, 0, 'f', 3).arg(enterMil, 0, 'f', 3);
    if (exitGap > kTolKm)
        issues << QStringLiteral("出口段约%1米未录到（停止存储里程%2，隧道出口里程%3）")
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
            raiseMileageAlarm(-1, QStringLiteral("本次手动采集的GYK里程范围 %1~%2 km 不在台账任何隧道范围内（最近：隧道 %3 %4，相距约%5米），GYK里程可能不准，请核对")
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
            issues << QStringLiteral("本次采集的GYK里程范围 %1~%2 km 完全不在该隧道台账范围（%3~%4 km）内，相距约%5米")
                          .arg(lo, 0, 'f', 3).arg(hi, 0, 'f', 3).arg(tl, 0, 'f', 3).arg(th, 0, 'f', 3)
                          .arg(qRound(d * 1000));
        }
        else
        {
            const double lowGap = lo - tl;  // >0：小里程端没录到
            const double highGap = th - hi; // >0：大里程端没录到
            // 里程增加时小里程端是入口，里程减小时大里程端是入口
            if (lowGap > kTolKm)
                issues << QStringLiteral("%1段约%2米未录到（采集里程最%3到 %4 km，隧道%5里程 %6 km）")
                              .arg(inc ? QStringLiteral("入口") : QStringLiteral("出口"))
                              .arg(qRound(lowGap * 1000)).arg(QStringLiteral("小"))
                              .arg(lo, 0, 'f', 3).arg(QStringLiteral("小里程端")).arg(tl, 0, 'f', 3);
            if (highGap > kTolKm)
                issues << QStringLiteral("%1段约%2米未录到（采集里程最%3到 %4 km，隧道%5里程 %6 km）")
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
        const tunnel_data_struct& td = gtunnel_ledger_struct.at(i);
        raiseMileageAlarm(static_cast<int>(i),
                          QStringLiteral("GYK里程已越过该隧道（%1~%2 km），但本机未采集，请核对GYK里程")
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
        name = td.tunnelNumber + QStringLiteral(" ") + td.tunnelName;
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
                                       : QStringLiteral("【里程异常】隧道 %1：%2").arg(name, text);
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
    str_path += m_bureau_name;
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
    strdectfilename += m_bureau_name;
    strdectfilename += "_";
    strdectfilename += m_strLineName;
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

    m_csvLedgerFile.setFileName(str_path);

    if (m_csvLedgerFile.open(QIODevice::WriteOnly | QIODevice::Text))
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

        m_csvLedgerFile.close();
    }
    return true;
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
            tunnel_data_struct td = gtunnel_ledger_struct.at(m_idx);
            QString tunnelNumber = td.tunnelNumber;
            QString tunnelName = td.tunnelName;
            if (m_autoGroupIndices.size() > 1)
            {
                tunnelNumber = m_autoGroupNumbers;
                tunnelName = m_autoGroupNames;
                const tunnel_data_struct& first = gtunnel_ledger_struct.at(m_autoGroupIndices.front());
                const tunnel_data_struct& last = gtunnel_ledger_struct.at(m_autoGroupIndices.back());
                td.tunnel_startMil = qMin(first.tunnel_startMil, last.tunnel_startMil);
                td.tunnel_endMil = qMax(first.tunnel_endMil, last.tunnel_endMil);
                td.tunnel_centreMil = (td.tunnel_startMil + td.tunnel_endMil) / 2.0;
                td.tunnel_length = qRound(qAbs(td.tunnel_endMil - td.tunnel_startMil) * 1000.0);
            }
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
            oneStream << td.ixh << "," << td.object_type << "," << td.bureau_name << "," << td.division_name << "," << td.lineName << "," << td.lineLevel << ","
                      << td.section_name << "," << tunnelNumber << "," << tunnelName << "," << td.tunnelCode << "," << td.tunnelXingbie << ","
                      << td.tunnelType << "," << QString::number(td.tunnel_startMil, 'f', 3) << "," << QString::number(td.tunnel_centreMil, 'f', 3) << ","
                      << QString::number(td.tunnel_endMil, 'f', 3) << "," << td.tunnel_length << "," << td.object_height << "," << td.equipment_name << "," << td.person_name << ","
                      << g_program_setInfor.CameraTotalNumber << "," << g_program_setInfor.ViewTotalNumber << "," << g_program_setInfor.CameraNumber << ","
                      << m_strMilDir << "," << m_strXB << "," << m_strChetou << "," << imgFileName << "," << idxFileName << ","
                      << strTime << "," << QStringLiteral(" ") << "," << strIsColor << "," << strWH << "," << remark << "," << "\n";
        }

        m_csvLedgerFile.close();
    }
    return true;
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

    // 隧道类型strTunnelType单双线；或者声屏障左右侧
    // 已得到行车状态,m_strXB,m_strMilDir,m_strChetou
    if (td.object_type == QStringLiteral("隧道"))
    {
        if ((td.tunnelType == QStringLiteral("单线")) || (td.tunnelType == QStringLiteral("单")))
        {
            // 检测单线隧道，所有相机工作，与走形行别，面向大小里程无关
            sub_get_active_camera(g_program_setInfor.danxian);
        }
        else if ((td.tunnelType == QStringLiteral("双线")) || (td.tunnelType == QStringLiteral("双")))
        {
            if (m_strXB == QStringLiteral("下行"))
            {
                if (m_strChetou == QStringLiteral("大里程"))
                {
                    // 检测双线隧道，走下行，面向大里程
                    sub_get_active_camera(g_program_setInfor.shuang_xia_da);
                }
                else if (m_strChetou == QStringLiteral("小里程"))
                {
                    // 检测双线隧道，走下行，面向小里程
                    sub_get_active_camera(g_program_setInfor.shuang_xia_xiao);
                }
            }
            else if (m_strXB == QStringLiteral("上行"))
            {
                if (m_strChetou == QStringLiteral("大里程"))
                {
                    // 检测双线隧道，走上行，面向大里程
                    sub_get_active_camera(g_program_setInfor.shuang_shang_da);
                }
                else if (m_strChetou == QStringLiteral("小里程"))
                {
                    // 检测双线隧道，走上行，面向小里程
                    sub_get_active_camera(g_program_setInfor.shuang_shang_xiao);
                }
            }
        }
    }
    else if (td.object_type == QStringLiteral("声屏障"))
    {
        if (m_strXB == QStringLiteral("下行"))
        {
            if (m_strChetou == QStringLiteral("大里程"))
            {
                // 检测左侧声屏障，走下行，面向大里程
                sub_get_active_camera(g_program_setInfor.xia_da_zuo);
            }
            else if (m_strChetou == QStringLiteral("小里程"))
            {
                // 检测左侧声屏障，走下行，面向小里程
                sub_get_active_camera(g_program_setInfor.xia_xiao_zuo);
            }
        }
        else if (m_strXB == QStringLiteral("上行"))
        {
            if (m_strChetou == QStringLiteral("大里程"))
            {
                // 检测右侧声屏障，走上行，面向大里程
                sub_get_active_camera(g_program_setInfor.shang_da_you);
            }
            else if (m_strChetou == QStringLiteral("小里程"))
            {
                // 检测右侧声屏障，走上行，面向小里程
                sub_get_active_camera(g_program_setInfor.shang_xiao_you);
            }
        }
    }
}
void TunnelDetection::sub_get_active_camera(QString strtmp)
{
    QStringList strListTmp = kuohao_to_list(strtmp);
    vector<int> vec_tmp;
    for (int i = 0; i < strListTmp.size(); i++)
    {
        if (strListTmp.at(i).toInt() == 1)
        {
            vec_tmp.push_back(i + 1);
        }
    }
    QStringList activeCameras;
    m_mapResolved = true;              // 已按台账线别/行别/车头朝向取到配置串
    m_mapAnyOn = !vec_tmp.empty();     // 配置串里是否至少有一台相机为工作状态
    m_mapNameParseOk = true;
    for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
    {
        const QRegularExpressionMatch cameraMatch =
            QRegularExpression(QStringLiteral("(\\d+)Cam"), QRegularExpression::CaseInsensitiveOption)
                .match(g_cameraInfor[i].Name);
        if (!cameraMatch.hasMatch())
            m_mapNameParseOk = false;  // 相机名没有“N+Cam”，无法按编号匹配，属于配置错误
        const int ids = cameraMatch.hasMatch() ? cameraMatch.captured(1).toInt() : 0;
        for (int j = 0; j < vec_tmp.size(); j++)
        {
            if (vec_tmp.at(j) == ids)
            {
                g_cameraInfor[i].isWork = 1;
                activeCameras << g_cameraInfor[i].Name;
                qDebug() << g_cameraInfor[i].Name << "flag:" << QString::number(g_cameraInfor[i].isWork, 10);
                break;
            }
        }
    }
    qInfo() << "Automatic channel mapping:" << strtmp << "selected:" << activeCameras;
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
    // 每一个m_dmil_GYK，都进行一次全面判断
    // 1.先判断正在检测、已检测、未检测、检测完成
    // 2.开始存储、停止存储

    if (gtunnel_ledger_struct.empty())
        return;

    // 手动采集（含自动模式下的手动覆盖）期间，自动模式只更新隧道状态，不启动/停止存储，避免抢占；
    // 手动采集停止后，若此时仍在隧道内，自动模式会自动接管并开始存储。
    const bool manualBusy = m_manualAcqActive;

    double m_dmil = m_dmil_GYK;
    if (g_program_setInfor.GYK0_or_COR1 == 0)
    {
        m_dmil = m_dmil_GYK;
    }
    else if (g_program_setInfor.GYK0_or_COR1 == 1)
    {
        m_dmil = m_dmil_GYK_Cor;
    }

    // 3.屏蔽异常里程
    if (g_program_setInfor.big_mil_onoff == 1)
    {
        if ((m_dmil - 0) < 0 || (m_dmil - g_program_setInfor.mil_threshold) > 0)
        {
            return;
        }
    }

    if (m_strMilDir == QStringLiteral("增加"))
    {
        for (int i = 0; i < gtunnel_ledger_struct.size(); i++)
        {
            tunnel_data_struct td = gtunnel_ledger_struct.at(i);
            double dvalue_jin = m_dmil - (td.tunnel_startMil - (double)g_program_setInfor.rukouThreshold / 1000);
            double dvalue_chu = m_dmil - (td.tunnel_endMil + (double)g_program_setInfor.chukouThreshold / 1000);
            if ((dvalue_jin > 0) && (dvalue_chu < 0))
            {
                // 当前隧道正在检测
                gtunnel_ledger_struct.at(i).status_flag = BEINGDETECTION;
                //	auto_show_slots(i, QStringLiteral("正在检测"));
            }
            if (dvalue_jin < 0)
            {
                // 当前隧道未检测
                gtunnel_ledger_struct.at(i).status_flag = NODETECTION;
                auto_show_slots(i, QStringLiteral("未检测"));
            }
            if (dvalue_chu > 0)
            {
                // 当前隧道已检测
                gtunnel_ledger_struct.at(i).status_flag = COMPLETEDETECTION;
                auto_show_slots(i, QStringLiteral("已检测"));
            }
        }
        for (int i = 0; i < gtunnel_ledger_struct.size(); i++)
        {
            tunnel_data_struct td = gtunnel_ledger_struct.at(i);
            // 还没到入口，入口判断
            // 			double dmil_s1 = td.tunnel_startMil - (double)g_program_setInfor.rukouThreshold/1000;
            // 			double dmil_s2 = m_dmil_GYK - dmil_s1;//注意单位m，默认是20m
            // 			if (dmil_s2 < 0)
            double dmil_s1 = m_dmil - td.tunnel_startMil;                             // 必须小于0
            double dmil_s2 = abs(dmil_s1 * 1000) - g_program_setInfor.rukouThreshold; // 注意单位m，默认是20m
            if ((dmil_s1 < 0) && (dmil_s2 < 0))
            {
                // 开始存储，动作一次
                if (save_start_flag == true && !manualBusy)
                {
                    m_idx = i;
                    if (!prepareAutoTunnelGroup(i)) return;
                    qDebug() << "gyk:" << QString::number(m_dmil, 'f', 3) << "startMil:" << QString::number(td.tunnel_startMil, 'f', 3) << "juli:" << dmil_s1;
                    if (!auto_start_acq_slots(i)) return;
                    for (int tunnelIdx : m_autoGroupIndices)
                        setAutoMilCell(gtunnel_ledger_struct.at(tunnelIdx).ixh - 1, icow_table_smil, m_dmil);
                    save_start_flag = false;
                    save_stop_flag = true;
                }
            }
            // 已经进入隧道
            double dvalue1 = m_dmil - td.tunnel_startMil;
            double dvalue2 = m_dmil - td.tunnel_endMil;
            if ((dvalue1 > 0) && (dvalue2 < 0))
            {
                // 当前隧道正在检测
                // 判断是否已开始存储数据
                if (save_start_flag == true && !manualBusy) // 假意味着正在存储
                {
                    m_idx = i;
                    if (!prepareAutoTunnelGroup(i)) return;
                    qDebug() << "startMil:" << QString::number(td.tunnel_startMil, 'f', 3) << "gyk:" << QString::number(m_dmil, 'f', 3) << "endMil:" << QString::number(td.tunnel_endMil, 'f', 3);
                    if (!auto_start_acq_slots(i)) return;
                    save_start_flag = false;
                    save_stop_flag = true;
                    for (int tunnelIdx : m_autoGroupIndices)
                        setAutoMilCell(gtunnel_ledger_struct.at(tunnelIdx).ixh - 1, icow_table_smil, m_dmil);
                }
            }
            // 出口判断
            // 			double dmil_e1 = td.tunnel_endMil + (double)g_program_setInfor.chukouThreshold/1000;//必须大于0
            // 			double dmil_e2 = m_dmil_GYK - dmil_e1;
            // 			if (dmil_e2 > 0)
            double dmil_e1 = m_dmil - (td.tunnel_endMil + (double)g_program_setInfor.chukouThreshold / 1000); // 必须大于0
            double dmil_e2 = abs(dmil_e1 * 1000) - g_program_setInfor.chukouThreshold;
            if ((dmil_e1 > 0) && (dmil_e2 < 0))
            {
                if (save_stop_flag == true && !manualBusy)
                {
                    // 停止存储
                    qDebug() << "endMil:" << QString::number(td.tunnel_endMil, 'f', 3) << "gyk:" << QString::number(m_dmil, 'f', 3) << "juli:" << dmil_e1;
                    if (isAutoTunnelGroupLast(i))
                    {
                        save_stop_flag = false;
                        finishAutoTunnelGroup(i, m_dmil);
                    }
                    else
                    {
                        qInfo() << "Keep automatic recording running between adjacent tunnels:"
                                << td.tunnelNumber << td.tunnelName;
                    }
                }
            }
        }
    }
    else if (m_strMilDir == QStringLiteral("减小"))
    {
        for (int i = gtunnel_ledger_struct.size() - 1; i >= 0; i--)
        {
            tunnel_data_struct td = gtunnel_ledger_struct.at(i);
            double dvalue_jin = m_dmil - (td.tunnel_endMil + (double)g_program_setInfor.rukouThreshold / 1000);
            double dvalue_chu = m_dmil - (td.tunnel_startMil - (double)g_program_setInfor.chukouThreshold / 1000);
            if ((dvalue_jin < 0) && (dvalue_chu > 0))
            {
                // 当前隧道正在检测
                gtunnel_ledger_struct.at(i).status_flag = BEINGDETECTION;
                auto_show_slots(i, QStringLiteral("正在检测"));
            }
            if (dvalue_jin > 0)
            {
                // 当前隧道未检测
                gtunnel_ledger_struct.at(i).status_flag = NODETECTION;
                auto_show_slots(i, QStringLiteral("未检测"));
            }
            if (dvalue_chu < 0)
            {
                // 当前隧道已检测
                gtunnel_ledger_struct.at(i).status_flag = COMPLETEDETECTION;
                auto_show_slots(i, QStringLiteral("已检测"));
            }
        }
        for (int i = gtunnel_ledger_struct.size() - 1; i >= 0; i--)
        {
            tunnel_data_struct td = gtunnel_ledger_struct.at(i);
            // 还没到入口，入口判断
            double dmil_s1 = m_dmil - td.tunnel_endMil;
            double dmil_s2 = abs(dmil_s1 * 1000) - g_program_setInfor.rukouThreshold; // 注意单位m,默认是20m
            if ((dmil_s1 > 0) && (dmil_s2 < 0))
            {
                // 开始存储，动作一次
                if (save_start_flag == true && !manualBusy)
                {
                    m_idx = i;
                    if (!prepareAutoTunnelGroup(i)) return;
                    qDebug() << "gyk:" << QString::number(m_dmil, 'f', 3) << "startMil:" << QString::number(td.tunnel_endMil, 'f', 3) << "juli:" << dmil_s1;
                    if (!auto_start_acq_slots(i)) return;
                    for (int tunnelIdx : m_autoGroupIndices)
                        setAutoMilCell(gtunnel_ledger_struct.at(tunnelIdx).ixh - 1, icow_table_smil, m_dmil);
                    save_start_flag = false;
                    save_stop_flag = true;
                }
            }
            // 已经进入隧道
            double dvalue1 = m_dmil - td.tunnel_endMil;
            double dvalue2 = m_dmil - td.tunnel_startMil;
            if ((dvalue1 < 0) && (dvalue2 > 0))
            {
                // 当前隧道正在检测
                // 判断是否已开始存储数据
                if (save_start_flag == true && !manualBusy) // 假意味着正在存储
                {
                    m_idx = i;
                    if (!prepareAutoTunnelGroup(i)) return;
                    qDebug() << "endMil:" << QString::number(td.tunnel_endMil, 'f', 3) << "gyk:" << QString::number(m_dmil, 'f', 3) << "startMil:" << QString::number(td.tunnel_startMil, 'f', 3);
                    if (!auto_start_acq_slots(i)) return;
                    save_start_flag = false;
                    save_stop_flag = true;
                    for (int tunnelIdx : m_autoGroupIndices)
                        setAutoMilCell(gtunnel_ledger_struct.at(tunnelIdx).ixh - 1, icow_table_smil, m_dmil);
                }
            }
            // 出口判断
            double dmil_e1 = m_dmil - (td.tunnel_startMil - (double)g_program_setInfor.chukouThreshold / 1000); // 必须大于0
            double dmil_e2 = abs(dmil_e1 * 1000) - g_program_setInfor.chukouThreshold;
            if ((dmil_e1 < 0) && (dmil_e2 < 0))
            {
                if (save_stop_flag == true && !manualBusy)
                {
                    // 停止存储
                    qDebug() << "tunnel_startMil:" << QString::number(td.tunnel_startMil, 'f', 3) << "gyk:" << QString::number(m_dmil, 'f', 3) << "juli:" << dmil_e1;
                    if (isAutoTunnelGroupLast(i))
                    {
                        save_stop_flag = false;
                        finishAutoTunnelGroup(i, m_dmil);
                    }
                    else
                    {
                        qInfo() << "Keep automatic recording running between adjacent tunnels:"
                                << td.tunnelNumber << td.tunnelName;
                    }
                }
            }
        }
    }

    // 里程已越过但本机未采集的隧道：提示
    checkMissedTunnels(m_dmil);

    // 下一个隧道距离更新
    int idx = find_tunnel_idxII();
    if ((idx >= 0) && (idx < gtunnel_ledger_struct.size()))
    {
        m_td = gtunnel_ledger_struct.at(idx);
        auto_mode_slots();
    }

    // 当前隧道距离更新
    dealjuli();

    // gyk里程大于最后一个隧道出口里程, 则检测完毕
    if (m_strMilDir == QStringLiteral("增加"))
    {
        if (!gtunnel_ledger_struct.empty())
        {
            double dtmp = m_dmil - (gtunnel_ledger_struct.at(gtunnel_ledger_struct.size() - 1).tunnel_endMil + 0.1);
            if (dtmp > 0)
            {
                timerprogress_auto->stop();
                QString strText = QStringLiteral("已完成全部检测！");
                strText += QString::number(m_dmil, 'f', 3);
                QMessageBox::StandardButton reply;
                reply = QMessageBox::information(this, QStringLiteral("敬请注意"),
                                                 strText,
                                                 QMessageBox::Yes | QMessageBox::Cancel);
            }
        }
    }
    else if (m_strMilDir == QStringLiteral("减小"))
    {
        if (!gtunnel_ledger_struct.empty())
        {
            double dtmp = m_dmil - (gtunnel_ledger_struct.at(0).tunnel_startMil - 0.1);
            if (dtmp < 0)
            {
                timerprogress_auto->stop();
                QString strText = QStringLiteral("已完成全部检测！");
                strText += QString::number(m_dmil, 'f', 3);
                QMessageBox::StandardButton reply;
                reply = QMessageBox::information(this, QStringLiteral("敬请注意"),
                                                 strText,
                                                 QMessageBox::Yes | QMessageBox::Cancel);
            }
        }
    }
}
int TunnelDetection::find_tunnel_idxII()
{
    // 0表示未检测，1表示正在检测，2表示检测完（检测指的是动态里程是否经过，不是真正存储数据的意思）
    int idest = -1; //-1表示没有要检测的隧道
    if (m_strMilDir == QStringLiteral("增加"))
    {
        for (int i = 0; i < gtunnel_ledger_struct.size(); i++)
        {
            tunnel_data_struct td = gtunnel_ledger_struct.at(i);
            if (td.status_flag == -1)
            {
                continue;
            }
            else if (td.status_flag == COMPLETEDETECTION)
            {
                continue;
            }
            else if (td.status_flag == BEINGDETECTION)
            {
                idest = i + 1; // 下一个隧道是即将检测，序号从1开始
                break;
            }
            else if (td.status_flag == NODETECTION)
            {
                idest = i; // 第一个未检测的隧道就是下一个即将检测的隧道
                break;
            }
        }
    }
    else if (m_strMilDir == QStringLiteral("减小"))
    {
        for (int i = gtunnel_ledger_struct.size() - 1; i >= 0; i--)
        {
            tunnel_data_struct td = gtunnel_ledger_struct.at(i);
            if (td.status_flag == -1)
            {
                continue;
            }
            else if (td.status_flag == COMPLETEDETECTION)
            {
                continue;
            }
            else if (td.status_flag == BEINGDETECTION)
            {
                idest = i - 1; // 下一个隧道是即将检测，序号从1开始
                break;
            }
            else if (td.status_flag == NODETECTION)
            {
                idest = i; // 第一个未检测的隧道就是下一个即将检测的隧道
                break;
            }
        }
    }

    return idest;
}
void TunnelDetection::auto_mode_slots()
{
    if (gtunnel_ledger_struct.empty())
    {
        return;
    }

    double m_dmil = m_dmil_GYK;
    if (g_program_setInfor.GYK0_or_COR1 == 0)
    {
        m_dmil = m_dmil_GYK;
    }
    else if (g_program_setInfor.GYK0_or_COR1 == 1)
    {
        m_dmil = m_dmil_GYK_Cor;
    }

    if (m_strMilDir == QStringLiteral("增加"))
    {
        // 标识即将检测隧道；还剩多少米开始，正在检测隧道，还剩多少米完成
        double djuli = m_td.tunnel_startMil - m_dmil;
        djuli = djuli * 1000;
        QString strtext = QStringLiteral("即将检测，还剩");
        QString tmp = QString::number((int)djuli, 10);
        strtext += tmp;
        strtext += QStringLiteral("米开始");
        ui->tableWidget->item(m_td.ixh - 1, icow_table_result)->setText(strtext);
    }
    else if (m_strMilDir == QStringLiteral("减小"))
    {
        // 标识即将检测隧道；还剩多少米开始，正在检测隧道，还剩多少米完成
        double djuli = m_dmil - m_td.tunnel_endMil;
        djuli = djuli * 1000;
        QString strtext = QStringLiteral("即将检测，还剩");
        QString tmp = QString::number((int)djuli, 10);
        strtext += tmp;
        strtext += QStringLiteral("米开始");
        ui->tableWidget->item(m_td.ixh - 1, icow_table_result)->setText(strtext);
    }
}
void TunnelDetection::dealjuli()
{

    double m_dmil = m_dmil_GYK;
    if (g_program_setInfor.GYK0_or_COR1 == 0)
    {
        m_dmil = m_dmil_GYK;
    }
    else if (g_program_setInfor.GYK0_or_COR1 == 1)
    {
        m_dmil = m_dmil_GYK_Cor;
    }

    if (m_strMilDir == QStringLiteral("增加"))
    {
        for (int i = 0; i < gtunnel_ledger_struct.size(); i++)
        {
            if (gtunnel_ledger_struct.at(i).status_flag == BEINGDETECTION)
            {
                // 正在检测设置成绿色
                tunnel_data_struct td = gtunnel_ledger_struct.at(i);
                for (int j = 0; j < m_tableWidget_cow; j++)
                {
                    if (auto *cell = ui->tableWidget->item(i, j))
                        cell->setBackground(QBrush(isMileageAlarmRow(i) ? ModernStyle::rowAlarm() : QColor(0xD9, 0xEE, 0xDF)));
                }

                // 列表控件的滚动条自动跟随
                if (myflg == true)
                {
                    ui->tableWidget->scrollToItem(ui->tableWidget->item(td.ixh - 1, 0), QAbstractItemView::PositionAtCenter);
                    myflg = false;
                }

                // 动态提示正在检测，还剩*米完成
                double djuli = td.tunnel_endMil - m_dmil;
                if (djuli < 0)
                {
                    djuli = 0;
                }
                djuli = djuli * 1000;
                QString strtext = QStringLiteral("正在检测，还剩");
                QString tmp = QString::number((int)djuli, 10);
                strtext += tmp;
                strtext += QStringLiteral("米完成");
                if (m_autoSkipCurrent && i == m_idx)
                    strtext += QStringLiteral("（本机不采集）");
                ui->tableWidget->item(i, icow_table_result)->setText(strtext);
            }
            // 未检测行恢复默认底色；异常提示优先。
            if (gtunnel_ledger_struct.at(i).status_flag != BEINGDETECTION &&
                gtunnel_ledger_struct.at(i).status_flag != COMPLETEDETECTION)
            {
                for (int j = 0; j < m_tableWidget_cow; ++j)
                    if (auto *cell = ui->tableWidget->item(i, j))
                        cell->setBackground(isMileageAlarmRow(i) ? QBrush(ModernStyle::rowAlarm()) : QBrush());
            }
            // 检测完成设置成浅黄色
            if (gtunnel_ledger_struct.at(i).status_flag == COMPLETEDETECTION)
            {
                for (int j = 0; j < m_tableWidget_cow; j++)
                {
                    if (auto *cell = ui->tableWidget->item(i, j))
                        cell->setBackground(QBrush(isMileageAlarmRow(i) ? ModernStyle::rowAlarm() : QColor(0xFF, 0xF3, 0xCF)));
                }
            }
        }
    }
    else if (m_strMilDir == QStringLiteral("减小"))
    {
        for (int i = gtunnel_ledger_struct.size() - 1; i >= 0; i--)
        {
            if (gtunnel_ledger_struct.at(i).status_flag == BEINGDETECTION)
            {
                // 正在检测设置成绿色
                tunnel_data_struct td = gtunnel_ledger_struct.at(i);
                for (int j = 0; j < m_tableWidget_cow; j++)
                {
                    if (auto *cell = ui->tableWidget->item(i, j))
                        cell->setBackground(QBrush(isMileageAlarmRow(i) ? ModernStyle::rowAlarm() : QColor(0xD9, 0xEE, 0xDF)));
                }

                // 列表控件的滚动条自动跟随
                if (myflg == true)
                {
                    ui->tableWidget->scrollToItem(ui->tableWidget->item(td.ixh - 1, 0), QAbstractItemView::PositionAtCenter);
                    myflg = false;
                }

                // 动态提示正在检测，还剩*米完成
                double djuli = m_dmil - td.tunnel_startMil;
                if (djuli < 0)
                {
                    djuli = 0;
                }
                djuli = djuli * 1000;
                QString strtext = QStringLiteral("正在检测，还剩");
                QString tmp = QString::number((int)djuli, 10);
                strtext += tmp;
                strtext += QStringLiteral("米完成");
                if (m_autoSkipCurrent && i == m_idx)
                    strtext += QStringLiteral("（本机不采集）");
                ui->tableWidget->item(td.ixh - 1, icow_table_result)->setText(strtext);
            }
            // 未检测行恢复默认底色；异常提示优先。
            if (gtunnel_ledger_struct.at(i).status_flag != BEINGDETECTION &&
                gtunnel_ledger_struct.at(i).status_flag != COMPLETEDETECTION)
            {
                for (int j = 0; j < m_tableWidget_cow; ++j)
                    if (auto *cell = ui->tableWidget->item(i, j))
                        cell->setBackground(isMileageAlarmRow(i) ? QBrush(ModernStyle::rowAlarm()) : QBrush());
            }
            // 检测完成设置成浅黄色
            if (gtunnel_ledger_struct.at(i).status_flag == COMPLETEDETECTION)
            {
                for (int j = 0; j < m_tableWidget_cow; j++)
                {
                    if (auto *cell = ui->tableWidget->item(i, j))
                        cell->setBackground(QBrush(isMileageAlarmRow(i) ? ModernStyle::rowAlarm() : QColor(0xFF, 0xF3, 0xCF)));
                }
            }
        }
    }
}
// 根据相邻隧道的录制窗口是否重叠，建立一次连续录制组。
// 两个窗口重叠的条件为：隧道净间隔 < rukouThreshold + chukouThreshold。
bool TunnelDetection::prepareAutoTunnelGroup(int firstIdx)
{
    m_autoGroupIndices.clear();
    m_autoGroupNumbers.clear();
    m_autoGroupNames.clear();
    if (firstIdx < 0 || firstIdx >= static_cast<int>(gtunnel_ledger_struct.size()))
        return false;

    const bool increasing = (m_strMilDir == QStringLiteral("增加"));
    const int step = increasing ? 1 : -1;
    const double mergeDistanceKm =
        (static_cast<double>(g_program_setInfor.rukouThreshold) +
         static_cast<double>(g_program_setInfor.chukouThreshold)) / 1000.0;

    m_autoGroupIndices.push_back(firstIdx);
    while (true)
    {
        const int currentIdx = m_autoGroupIndices.back();
        const int nextIdx = currentIdx + step;
        if (nextIdx < 0 || nextIdx >= static_cast<int>(gtunnel_ledger_struct.size()))
            break;

        const tunnel_data_struct& current = gtunnel_ledger_struct.at(currentIdx);
        const tunnel_data_struct& next = gtunnel_ledger_struct.at(nextIdx);
        if (current.object_type.trimmed() != QStringLiteral("隧道") ||
            next.object_type.trimmed() != QStringLiteral("隧道"))
            break;
        const double gapKm = increasing
                                 ? (next.tunnel_startMil - current.tunnel_endMil)
                                 : (current.tunnel_startMil - next.tunnel_endMil);
        // 用米比较并留极小浮点容差，避免理论上恰好80m被浮点误差算成79.999...m。
        const double gapMeters = gapKm * 1000.0;
        const double mergeDistanceMeters = mergeDistanceKm * 1000.0;
        if (gapMeters >= mergeDistanceMeters - 1e-6)
            break; // 等于阈值时不合并；只有严格小于两个提前量之和才合并。
        m_autoGroupIndices.push_back(nextIdx);
    }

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
        allResolved = allResolved && m_mapResolved;
        anyConfiguredCamera = anyConfiguredCamera || m_mapAnyOn;
        allCameraNamesValid = allCameraNamesValid && m_mapNameParseOk;
        for (int camera = 0; camera < g_program_setInfor.CameraNumber; ++camera)
            if (g_cameraInfor[camera].isWork == 1)
                unionWork[static_cast<size_t>(camera)] = true;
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
            << "merge distance(m):" << mergeDistanceKm * 1000.0;
    return true;
}

bool TunnelDetection::isAutoTunnelGroupLast(int tunnelIdx) const
{
    return m_autoGroupIndices.empty() || m_autoGroupIndices.back() == tunnelIdx;
}

void TunnelDetection::finishAutoTunnelGroup(int endTunnelIdx, double endMileage)
{
    const std::vector<int> group = m_autoGroupIndices;
    if (m_autoSaving)
        auto_stop_acq_slots(group.empty() ? m_idx : group.front(), true);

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
}

bool TunnelDetection::auto_start_acq_slots(int idx)
{
    m_idx = idx;
    const tunnel_data_struct& td = gtunnel_ledger_struct.at(idx);

    // 双机分工：配置串里的相机可能全部在另一台电脑上（例如电脑A带1-4号、电脑B带5-8号，双线隧道只开1-4号）。
    // 这种情况对本机是正常的“本隧道无需采集”，不能当成存储失败，更不能关闭自动模式——
    // 后面的单线隧道本机相机仍要工作。
    // 只有当配置串确实解析出来、且至少有一台相机应工作、且本机相机名都能解析编号时，才认定为正常跳过；
    // 其余情况（台账线别/行别/车头朝向填错、配置串全0、相机名异常）仍按错误处理，避免静默丢数据。
    int localWork = 0;
    for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
        if (g_cameraInfor[i].isWork == 1) ++localWork;
    if (localWork == 0 && m_mapResolved && m_mapAnyOn && m_mapNameParseOk)
    {
        m_autoSaving = false;
        m_autoSkipCurrent = true;
        for (int tunnelIdx : m_autoGroupIndices)
            if (tunnelIdx >= 0 && tunnelIdx < static_cast<int>(m_tunnelHandled.size())) m_tunnelHandled[tunnelIdx] = 1;
        const QString skippedName = m_autoGroupNames.isEmpty() ? td.tunnelName : m_autoGroupNames;
        statusbar->showMessage(QStringLiteral("隧道 %1：本机无工作相机（由另一台电脑采集），本机跳过，自动模式继续")
                                   .arg(skippedName));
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
    if (!m_autoSaving)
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
                evaluateCoverage(tunnelIdx, m_autoStartMil, endMil, m_autoStartResync);
        }
        else
        {
            evaluateCoverage(idx, m_autoStartMil, endMil, m_autoStartResync);
        }
    }
    stopSaveImage();

    // 写一行csv
    writeCsv();
    m_autoSaving = false;
}
void TunnelDetection::auto_show_slots(int irow, QString strText)
{
    QString text = strText;
    if (isMileageAlarmRow(irow) && strText == QStringLiteral("已检测"))
        text += QStringLiteral("（里程提示：") + m_tunnelAlarm[irow] + QStringLiteral("）");
    ui->tableWidget->item(irow, icow_table_result)->setText(text);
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
    if (g_program_setInfor.ObjectType != QStringLiteral("隧道"))
    {
        // 无砟轨道等连续采集任务沿用原有自动亮度行为。
        context.phase = TunnelExposurePhase::Continuous;
    }
    else if (m_exposureSessionActive)
    {
        if (m_exposureSessionAutomatic)
        {
            if (timerprogress_auto->isActive() && m_idx >= 0 &&
                m_idx < static_cast<int>(gtunnel_ledger_struct.size()) &&
                (m_strMilDir == QStringLiteral("增加") || m_strMilDir == QStringLiteral("减小")))
            {
                const auto& tunnel = gtunnel_ledger_struct.at(m_idx);
                const double mileage = g_program_setInfor.GYK0_or_COR1 == 1
                    ? m_dmil_GYK_Cor : m_dmil_GYK;
                const bool increasing = (m_strMilDir == QStringLiteral("增加"));
                // 自动曝光只在“洞内有效区间”调整：入口后 AutoExposureEnterM 米开始，出口前 AutoExposureExitM 米停止。
                // 收缩区间之外（洞外、洞口附近、存储提前量/延后量覆盖的洞外段）为 Hold 阶段，不调整曝光，
                // 避免GYK里程偏前时在洞外全黑画面里把曝光一路拉高，导致刚进洞2-3秒过曝。
                // 切换有效区间时只改变自动调节门控，不回写旧曝光/增益。
                const double enterKm = std::max(0, g_program_setInfor.AutoExposureEnterM) / 1000.0;
                const double exitKm = std::max(0, g_program_setInfor.AutoExposureExitM) / 1000.0;
                double lo = tunnel.tunnel_startMil; // 小里程端
                double hi = tunnel.tunnel_endMil;   // 大里程端
                if (increasing) { lo += enterKm; hi -= exitKm; }   // 里程增大：小里程端是入口
                else            { hi -= enterKm; lo += exitKm; }   // 里程减小：大里程端是入口
                if (hi > lo)
                {
                    // 把隧道区间向内收缩后交给原有判断；区间外的阶段沿用原逻辑（不调整曝光）
                    context.phase = tunnelExposurePhase(mileage, lo, hi, increasing, 0.0);
                }
                // 否则：隧道太短（不足入口+出口偏移之和），整条隧道不自动调整（Hold），保持当前曝光/增益
            }
        }
        else
        {
            // 手动检测没有可靠的物理洞口事件，操作者的开始/停止就是洞内边界。
            context.phase = TunnelExposurePhase::Learn;
        }
    }
    m_QShowThd->setAutoExposureContext(context);
}

void TunnelDetection::beginAutoExposureSession(unsigned cameraMask)
{
    m_exposureSessionActive = true;
    // 手动采集（包括自动模式运行期间手动启动）没有可靠的洞口事件，按手动曝光规则处理
    m_exposureSessionAutomatic = timerprogress_auto->isActive() && !m_manualAcqActive;
    m_exposureCameraMask = cameraMask;
    ++m_exposureSession;
    updateAutoExposureContext();
}

void TunnelDetection::endAutoExposureSession()
{
    m_exposureSessionActive = false;
    m_exposureCameraMask = 0;
    updateAutoExposureContext();
}

void TunnelDetection::startAcqActionSlot()
{
    if (!startAcqAction->isEnabled() || m_manualAcqActive || m_autoSaving)
        return; // 已在采集：避免快捷键重复触发
    QString zarrError;
    QString zarrSummary;
    if (!configureZarrSession(&zarrError, &zarrSummary))
    {
        QMessageBox::critical(this, QStringLiteral("Zarr 采集预检失败"), zarrError);
        return;
    }
    if (g_program_setInfor.SaveZarr != 0)
    {
        statusbar->showMessage(zarrSummary, 15000);
    }
    // 自动模式运行期间也允许手动开始：不管GYK里程是否在隧道内，立即存储本机所有相机的当前图像
    // （GYK里程不准、自动没有启动存储时的兜底），此时自动模式暂停启停判断，手动停止后自动接管。
    const bool overrideInAuto = timerprogress_auto->isActive();
    if (m_idx == -1 || overrideInAuto)
    {
        QString sdNumber = "01";
        QString sdName = overrideInAuto ? QStringLiteral("手动采集") : QStringLiteral("测试隧道");
        // 建立文件夹
        // 第1级固定根目录
        QString str_path = g_program_setInfor.DataDestPath;
        makeDestDir(str_path);
        // 第2级路局名称
        str_path += "\\";
        str_path += m_bureau_name;
        makeDestDir(str_path);
        // 第3级线路名称
        str_path += "\\";
        str_path += m_strLineName;
        makeDestDir(str_path);
        // 第4级隧道号-隧道名称
        str_path += "\\";
        QString sdhao_sdName = sdNumber;
        sdhao_sdName += "-";
        sdhao_sdName += sdName;
        str_path += sdhao_sdName;
        makeDestDir(str_path);
        // 第5级总的检测开始的时间
        str_path += "\\";
        m_dateTime = QDateTime::currentDateTime();
        str_path += m_dateTime.toString("yyyyMMddHHmmss");
        makeDestDir(str_path);
        // 第6级acq
        str_path += "\\";
        str_path += "acq";
        makeDestDir(str_path);

        // 第一阶段：所有通道先创建写入目标；任一失败则全部回滚，不启动相机。
        QStringList storageErrors;
        for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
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
        if (!storageErrors.isEmpty())
        {
            for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
            {
                if (m_pSaveImg[i] != NULL && g_isSave[i].load()) m_pSaveImg[i]->StopSave();
            }
            const QString error = storageErrors.join(QStringLiteral("\n\n"));
            statusbar->showMessage(error);
            QMessageBox::critical(this, QStringLiteral("开始采集失败"),
                                  QStringLiteral("存储目标创建失败，采集未启动。\n\n%1").arg(error));
            return;
        }
        m_manualAcqActive = true;
        m_manualOverride = overrideInAuto;
        m_manualStartMil = currentMileage();
        m_manualStartResync = m_gykResyncTotal;
        unsigned exposureMask = 0;
        for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
            if (m_pCamera[i] != NULL && g_isSave[i].load()) exposureMask |= 1u << i;
        beginAutoExposureSession(exposureMask);
        for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
        {
            if (m_pCamera[i] != NULL && g_isSave[i].load())
            {
                m_pCamera[i]->StartAcquisition();
                ModernStyle::setChip(label_isSave[i], QStringLiteral("等待数据"), "wait");
            }
        }
    }
    else
    {
        tunnel_data_struct td = gtunnel_ledger_struct.at(m_idx);

        // 建立检测台账
        openCsv();
        // 手动采集记录本机全部相机：自动模式结束后 isWork 可能被清零，这里恢复，避免“本机未匹配到工作相机”
        for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
            g_cameraInfor[i].isWork = 1;
        if (m_idx >= 0 && m_idx < static_cast<int>(m_tunnelAlarm.size()))
            m_tunnelAlarm[m_idx].clear(); // 本次手动采集重新核对，清掉该隧道以前的提示
        m_manualAcqActive = true;
        m_manualOverride = false;
        m_manualStartMil = currentMileage();
        m_manualStartResync = m_gykResyncTotal;
        if (!startSaveImage(td.tunnelNumber, td.tunnelName))
        {
            m_manualAcqActive = false;
        }
    }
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
    str_path += m_bureau_name;
    makeDestDir(str_path);
    // 第3级线路名称
    str_path += "\\";
    str_path += m_strLineName;
    makeDestDir(str_path);
    // 第4级隧道号-隧道名称
    str_path += "\\";
    QString sdhao_sdName = sdNumber;
    sdhao_sdName += "-";
    sdhao_sdName += sdName;
    str_path += sdhao_sdName;
    makeDestDir(str_path);
    // 第5级总的检测开始的时间
    str_path += "\\";
    m_dateTime = QDateTime::currentDateTime();
    str_path += m_dateTime.toString("yyyyMMddHHmmss");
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
        statusbar->showMessage(QStringLiteral("自动采集启动失败：%1")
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
    qInfo() << "Automatic acquisition started:" << sdNumber << sdName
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
        return; // 只停止手动采集；自动存储由自动模式/【停止自动模式】负责
    endAutoExposureSession();
    // 第一阶段先停全部相机，避免等待前一通道 Zarr 收口时后续通道继续采集。
    for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
    {
        if (m_pCamera[i] != NULL) m_pCamera[i]->StopAcquisition();
    }
    // 第二阶段逐通道等待异步写、索引校验和抽样回读完成。
    for (int i = 0; i < g_program_setInfor.CameraNumber; i++)
    {
        if (m_pSaveImg[i] != NULL) m_pSaveImg[i]->StopSave();
    }

    // 手动采集停止：核对本次GYK里程范围与台账隧道范围，不一致则提醒（先于写台账，提示会进“数据备注”）
    evaluateManualCoverage(m_manualStartMil, currentMileage(), m_manualStartResync);
    // 写一行csv（自动模式下的手动覆盖不属于任何台账隧道，不写台账行，避免写入上一个隧道的信息）
    if (!m_manualOverride)
        writeCsv();
    m_manualAcqActive = false;
    m_manualOverride = false;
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
        for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
            if (m_pCamera[i] != NULL) m_pCamera[i]->StopAcquisition();
        for (int i = 0; i < g_program_setInfor.CameraNumber; ++i)
            if (m_pSaveImg[i] != NULL) m_pSaveImg[i]->StopSave();
    }
    endAutoExposureSession();
    m_QShowThd->stopThd();
    m_milDirect->StopCount();
    event->accept();
}
