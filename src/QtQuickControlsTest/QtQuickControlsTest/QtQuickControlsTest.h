#ifndef QTTEST_H
#define QTTEST_H

#include <QtWidgets/QMainWindow>
#include "ui_QtQuickControlsTest.h"

class COriginalButton;

class QtQuickControlsTest : public QMainWindow
{
	Q_OBJECT
public:
	QtQuickControlsTest(QWidget* parent = nullptr);
	~QtQuickControlsTest();

protected:
	void init();
	bool check();

protected:
	void resizeEvent(QResizeEvent* eve);

private slots:
	void onButtonClicked();

private:
	Ui::QtQuickControlsTestClass ui;
	COriginalButton* m_button;
};

#endif // QTTEST_H