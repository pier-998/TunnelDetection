#pragma once
// 隧道图像采集程序 —— 现代浅色主题（第一版，试探性）
// 用法：在主窗口构造函数末尾调用  setStyleSheet(ModernStyle::sheet());
// 颜色集中在 Palette 里，后面想换主题/强调色只改这里。
#include <QString>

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
QLabel#statusChip { background: #E2E8F0; color: #475569; border-radius: 10px; padding: 1px 10px; font-size: 14px; font-weight: bold; }
QLabel#imgView { background: @dark@; border: 1px solid #1E293B; border-radius: 6px; color: #64748B; font-size: 14px; }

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
)QSS");

    s.replace("@bg@", p.bg).replace("@card@", p.card).replace("@border@", p.border)
     .replace("@textSub@", p.textSub).replace("@text@", p.text)
     .replace("@accentHov@", p.accentHov).replace("@accentLt@", p.accentLt).replace("@accent@", p.accent)
     .replace("@dark@", p.dark).replace("@lcdBg@", p.lcdBg).replace("@lcdFg@", p.lcdFg);
    return s;
}

} // namespace ModernStyle