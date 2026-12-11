#pragma once
// 隧道图像采集程序 —— 现代浅色主题（第一版，试探性）
// 用法：在主窗口构造函数末尾调用  setStyleSheet(ModernStyle::sheet());
// 颜色集中在 Palette 里，后面想换主题/强调色只改这里。
#include <QColor>
#include <QLabel>
#include <QString>
#include <QStyle>
#include <QVariant>

namespace ModernStyle {

struct Palette {
    const char *bg        = "#F1F5F9"; // 窗口底色
    const char *card      = "#FFFFFF"; // 卡片/面板
    const char *border    = "#E2E8F0"; // 分割线/边框
    const char *text      = "#0F172A"; // 主文字
    const char *textSub   = "#64748B"; // 次要文字
    const char *accent    = "#2563EB"; // 强调色
    const char *accentHov = "#1D4ED8";
    const char *accentLt  = "#DBEAFE"; // 选中/悬停浅色
    const char *dark      = "#0B1220"; // 图像显示区底色
    const char *lcdBg     = "#0F172A";
    const char *lcdFg     = "#34D399";
};

// 台账表行底色（低饱和，替代原来的纯绿/纯黄/亮橙）
inline QColor rowDone()   { return QColor(0xD9, 0xEE, 0xDF); } // 已完成：柔绿
inline QColor rowActive() { return QColor(0xFF, 0xF3, 0xCF); } // 正在检测：柔黄
inline QColor rowAlarm()  { return QColor(0xFC, 0xDD, 0xBC); } // 提示/异常：柔橙

// 设置状态胶囊的文字和状态色。state: idle(默认灰) / warn / ok / wait / saving / error
inline void setChip(QLabel *label, const QString &text, const char *state)
{
    if (!label) return;
    label->setText(text);
    label->setProperty("state", QString::fromLatin1(state));
    label->style()->unpolish(label);
    label->style()->polish(label);
}

inline QString sheet()
{
    const Palette p;
    QString s = QStringLiteral(R"QSS(
* { font-family: "Microsoft YaHei UI", "Segoe UI", sans-serif; font-size: 13px; }
QMainWindow, QDialog { background: @bg@; }
QWidget { color: @text@; }

/* ---------- 菜单栏 / 工具栏 / 状态栏 ---------- */
QMenuBar { background: @card@; border-bottom: 1px solid @border@; padding: 2px 6px; }
QMenuBar::item { padding: 5px 12px; border-radius: 6px; background: transparent; }
QMenuBar::item:selected { background: @accentLt@; }
QMenu { background: @card@; border: 1px solid @border@; padding: 6px; }
QMenu::item { padding: 6px 24px 6px 12px; border-radius: 6px; }
QMenu::item:selected { background: @accentLt@; color: @text@; }
QMenu::item:disabled { color: #94A3B8; }

QToolBar { background: @card@; border: none; border-bottom: 1px solid @border@; padding: 4px 8px; spacing: 6px; }
QToolBar::separator { background: @border@; width: 1px; margin: 8px 6px; }
QToolButton { background: transparent; border: 1px solid transparent; border-radius: 8px; padding: 4px 8px; color: @text@; }
QToolButton:hover { background: @accentLt@; border-color: #BFDBFE; }
QToolButton:pressed { background: #BFDBFE; }
QToolButton:disabled { color: #94A3B8; }

QStatusBar { background: @card@; border-top: 1px solid @border@; color: @textSub@; }
QStatusBar::item { border: none; }

/* ---------- 分组卡片 ---------- */
QGroupBox { background: @card@; border: 1px solid @border@; border-radius: 10px; margin-top: 14px; padding-top: 8px; }
QGroupBox::title { subcontrol-origin: margin; subcontrol-position: top center; padding: 0 10px; color: @textSub@; font-weight: bold; }

/* ---------- 输入控件 ---------- */
QLineEdit { background: #F8FAFC; border: 1px solid @border@; border-radius: 6px; padding: 4px 8px; selection-background-color: @accent@; }
QLineEdit:focus { border-color: @accent@; background: @card@; }
QLineEdit:read-only { color: #334155; }

QRadioButton { spacing: 6px; background: transparent; }
QRadioButton::indicator { width: 14px; height: 14px; border-radius: 8px; border: 2px solid #94A3B8; background: @card@; }
QRadioButton::indicator:hover { border-color: @accent@; }
QRadioButton::indicator:checked { border: 2px solid @accent@;
    background: qradialgradient(cx:0.5, cy:0.5, radius:0.5, fx:0.5, fy:0.5,
                stop:0 @accent@, stop:0.45 @accent@, stop:0.55 @card@, stop:1 @card@); }

/* 默认按钮：白底描边（次要按钮）；主操作按钮在代码里 setProperty("variant","primary") */
QPushButton { background: @card@; color: @text@; border: 1px solid #CBD5E1; border-radius: 8px; padding: 5px 14px; }
QPushButton:hover { background: @accentLt@; border-color: #93C5FD; }
QPushButton:pressed { background: #BFDBFE; }
QPushButton:disabled { background: #F1F5F9; color: #94A3B8; border-color: @border@; }
QPushButton[variant="primary"] { background: @accent@; color: white; border: 1px solid @accent@; font-weight: bold; }
QPushButton[variant="primary"]:hover { background: @accentHov@; border-color: @accentHov@; }
QPushButton[variant="primary"]:pressed { background: #1E40AF; }
QPushButton[variant="primary"]:disabled { background: #CBD5E1; border-color: #CBD5E1; color: #F8FAFC; }

/* ---------- 相机状态区 / 图像显示区 ---------- */
QLabel { background: transparent; }
QLabel#camTitle { font-size: 15px; font-weight: bold; color: @text@; }
QLabel#statusChip { background: #E8ECF1; color: #64748B; border-radius: 10px; padding: 1px 10px; font-size: 13px; font-weight: bold; }
/* 相机状态胶囊：低饱和柔和色，靠 state 属性切换（见 ModernStyle::setChip） */
QLabel#statusChip[state="warn"]   { background: #FBF3D5; color: #8A6D1D; }  /* 未连接：微黄提示 */
QLabel#statusChip[state="ok"]     { background: #E1F0E6; color: #2F6B45; }  /* 已连接：柔绿 */
QLabel#statusChip[state="wait"]   { background: #ECE8F6; color: #5B4F8C; }  /* 等待数据：淡紫 */
QLabel#statusChip[state="saving"] { background: #DDE9F7; color: #2D5A93; }  /* 正在存储：柔蓝 */
QLabel#statusChip[state="error"]  { background: #F7E1E1; color: #99403F; }  /* 存储失败：柔红 */
QLabel#imgView { background: @dark@; border: 1px solid #1E293B; border-radius: 6px; color: #64748B; font-size: 14px; }

/* ---------- 照明/防水盖对话框 ---------- */
QFrame#camCard { background: #F8FAFC; border: 1px solid @border@; border-radius: 10px; }
QLabel#camCardTitle { font-size: 14px; font-weight: bold; color: @text@; }
QLabel#lightControlStatus { background: @card@; border: 1px solid @border@; border-radius: 8px; padding: 8px 12px; color: @textSub@; }
QLabel#lightControlStatus[state="busy"]  { background: #E0F2FE; border-color: #BAE6FD; color: #075985; }
QLabel#lightControlStatus[state="ok"]    { background: #E1F0E6; border-color: #BBE3C9; color: #2F6B45; }
QLabel#lightControlStatus[state="error"] { background: #F7E1E1; border-color: #F0C0C0; color: #99403F; }

QLCDNumber { background: @lcdBg@; color: @lcdFg@; border: 1px solid #1E293B; border-radius: 6px; }

/* ---------- 隧道列表 ---------- */
QTableWidget { background: @card@; border: 1px solid @border@; border-radius: 10px; gridline-color: #EEF2F7; selection-background-color: @accentLt@; selection-color: @text@; }
/* 注意：不要给 ::item 设置 background，否则会盖掉代码里按状态设置的 绿/黄/橙 行颜色 */
QTableWidget::item { padding: 4px; }
QHeaderView::section { background: #F1F5F9; color: #334155; border: none; border-bottom: 1px solid @border@; border-right: 1px solid @border@; padding: 7px 4px; font-weight: bold; }
QTableCornerButton::section { background: #F1F5F9; border: none; }

/* ---------- 滚动条 ---------- */
QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }
QScrollBar::handle:vertical { background: #CBD5E1; border-radius: 4px; min-height: 30px; }
QScrollBar::handle:vertical:hover { background: #94A3B8; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 2px; }
QScrollBar::handle:horizontal { background: #CBD5E1; border-radius: 4px; min-width: 30px; }
QScrollBar::handle:horizontal:hover { background: #94A3B8; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }

QToolTip { background: @text@; color: white; border: none; padding: 5px 8px; }

/* ---------- 通用子界面组件（按属性选择，不绑定业务名称） ---------- */
QGroupBox[uiRole="panel"] { margin-top: 0; padding-top: 0; }
QFrame[uiRole="tile"] { background: #F8FAFC; border: 1px solid @border@; border-radius: 8px; }
QLabel[uiRole="pageTitle"] { font-size: 22px; font-weight: bold; }
QLabel[uiRole="sectionTitle"] { font-size: 15px; font-weight: bold; }
QLabel[uiRole="muted"] { color: @textSub@; font-size: 12px; }
QPushButton[variant="soft"] { background: #EAF1F7; color: #334155; border-color: #CBD5E1; }
QPushButton[variant="soft"]:hover, QPushButton[variant="outline"]:hover { background: #E2E8F0; border-color: #94A3B8; }
QPushButton[variant="soft"]:pressed, QPushButton[variant="outline"]:pressed { background: #CBD5E1; }
QPushButton[variant="soft"]:disabled, QPushButton[variant="outline"]:disabled { background: @bg@; color: #94A3B8; border-color: @border@; }
QPushButton[variant="soft"]:focus, QPushButton[variant="outline"]:focus { border-color: @accent@; }
QPushButton[variant="choice"] { background: @card@; color: @text@; border: 1px solid #CBD5E1; }
QPushButton[variant="choice"]:hover { background: #F1F5F9; border-color: #94A3B8; }
QPushButton[variant="choice"][selected="true"] { background: #CBD5E1; color: #1E293B; border-color: #94A3B8; }
QPushButton[variant="choice"]:pressed { background: #B8C5D4; }
QPushButton[variant="choice"]:focus { border-color: @accent@; }
QPushButton[variant="choice"]:disabled { background: @bg@; color: #94A3B8; border-color: @border@; }
QPushButton[variant="choice"][selected="true"]:disabled { background: #CBD5E1; color: #64748B; border-color: #94A3B8; }
QLabel[uiRole="chip"] { background: #E8ECF1; color: #64748B; border-radius: 8px; padding: 3px 10px; }
QLabel[uiRole="chip"][state="ok"] { background: #E1F0E6; color: #2F6B45; }
QLabel[uiRole="chip"][state="warn"] { background: #FBF3D5; color: #8A6D1D; }
QLabel[uiRole="chip"][state="error"] { background: #F7E1E1; color: #99403F; }
QLabel[uiRole="feedback"] { background: @card@; border: 1px solid @border@; border-radius: 8px; padding: 8px 12px; color: @textSub@; }
QLabel[uiRole="feedback"][state="busy"] { background: #E0F2FE; border-color: #BAE6FD; color: #075985; }
QLabel[uiRole="feedback"][state="ok"] { background: #E1F0E6; border-color: #BBE3C9; color: #2F6B45; }
QLabel[uiRole="feedback"][state="error"] { background: #F7E1E1; border-color: #F0C0C0; color: #99403F; }

)QSS");

    s.replace("@bg@", p.bg).replace("@card@", p.card).replace("@border@", p.border)
     .replace("@textSub@", p.textSub).replace("@text@", p.text)
     .replace("@accentHov@", p.accentHov).replace("@accentLt@", p.accentLt).replace("@accent@", p.accent)
     .replace("@dark@", p.dark).replace("@lcdBg@", p.lcdBg).replace("@lcdFg@", p.lcdFg);
    return s;
}

} // namespace ModernStyle