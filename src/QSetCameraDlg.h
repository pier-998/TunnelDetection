#ifndef QSETCAMERADLG_H
#define QSETCAMERADLG_H

#include <QDialog>
#include <QRadioButton>
#include <QLineEdit>
#include <QTimer>
#include "Globals.h"
#include "Camera.h"

class QLabel;
class QScrollArea;
class QShowEvent;

namespace Ui {
class QSetCameraDlg;
}

class QSetCameraDlg : public QDialog
{
    Q_OBJECT

public:
    explicit QSetCameraDlg(QWidget *parent = nullptr);
    ~QSetCameraDlg();

    	QLineEdit *LineEdit_us[MAXCAMNUM];
	QLineEdit *LineEdit_gain[MAXCAMNUM];
	QLineEdit *LineEdit_Frequency[MAXCAMNUM];
	QLineEdit *LineEdit_DeqShow[MAXCAMNUM]; 
	QLineEdit *LineEdit_DeqSave[MAXCAMNUM];
	QLineEdit *LineEdit_DeqSet[MAXCAMNUM];
	QTimer *timerprogress_freg;
	QTimer *timerprogress_deque;

	// 亮度模式开关（手动/自动亮度），总开关写全局 g_autoBrightnessEnabled
	QRadioButton *m_radioManual;
	QRadioButton *m_radioAuto;
	int m_autoStatusRefreshCounter = 0;

    void refreshLimitLabels();
	void show_us();
	void show_gain();
	void show_Frequency();
	void setCamera(ICamera *pDel[]);
	ICamera* m_cam[MAXCAMNUM];
	void set_camera_us(int icam, int ivalue);
	void set_camera_gain(int icam, int ivalue);
	void set_camera_freg(int icam, int ivalue);

private slots :
	void pb_setus_Button();//
	void pb_setgain_Button();//
	void pb_setfreg_Button();//
	void timerUpDate_freg(); //自动更新行频
	void timerUpDate_deque(); //自动更新2个队列
	void onBrightnessModeChanged(); //手动/自动亮度切换
    
protected:
    void showEvent(QShowEvent *event) override;

private:
    void rebuildCameraCards();
    void refreshCameraConfig();
    void fitCameraWindow();
    QScrollArea *m_scroll = nullptr;
    int m_cardCount = 0;
    QLabel *m_name[MAXCAMNUM] = {};
    QLabel *m_exposureRange[MAXCAMNUM] = {};
    QLabel *m_gainRange[MAXCAMNUM] = {};
    bool saveManualCameraValue(int cameraIndex, const char *valueName, const QString &value);
    Ui::QSetCameraDlg *ui;
};

#endif // QSETCAMERADLG_H

