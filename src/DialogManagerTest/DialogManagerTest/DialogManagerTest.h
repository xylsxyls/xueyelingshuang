#ifndef QTTEST_H
#define QTTEST_H

#include <QtWidgets/QMainWindow>
#include "ui_DialogManagerTest.h"

class COriginalButton;

class DialogManagerTest : public QMainWindow
{
	Q_OBJECT
public:
	DialogManagerTest(QWidget* parent = nullptr);
	~DialogManagerTest();

protected:
	void init();
	bool check();

protected:
	void resizeEvent(QResizeEvent* eve);

private slots:
	void onButtonClicked();

private:
	Ui::DialogManagerTestClass ui;
	COriginalButton* m_button;
};

#endif // QTTEST_H