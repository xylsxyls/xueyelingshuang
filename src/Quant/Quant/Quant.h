#ifndef QTTEST_H
#define QTTEST_H

#include <QtWidgets/QMainWindow>
#include "ui_Quant.h"
#include <memory>
#include <cstdint>

class PushButton;
class ClientReceive;
class Display;
class CompetitionManager;

class Quant : public QMainWindow
{
	Q_OBJECT
public:
	Quant(QWidget* parent = nullptr);
	~Quant();

protected:
	void init();
	bool check();

protected:
	void resizeEvent(QResizeEvent* eve);

private slots:
	void onButtonClicked();
	void onCalcClicked();
	void onCreateFileClicked();
	void onSaveFileClicked();
	void onInitRedisClicked();
	void onProfitClicked();
	void onDisplayResultClicked();
	void onAnalyzeClicked();
	void onCollectClicked();
	void onVerifyClicked();
	void onRunClicked();

private:
	/** 初始化展示相关组件
	*/
	void initDisplay();

	/** 显示所有策略结果
	*/
	void displayAllStrategies();

	void startProgressMonitoring();

private:
	Ui::QuantClass ui;
	std::shared_ptr<ClientReceive> m_clientReceive;
	uint32_t m_networkThread;
	PushButton* m_button;
	PushButton* m_calc;
	PushButton* m_createFile;
	PushButton* m_saveFile;
	PushButton* m_initRedis;
	PushButton* m_profit;
	PushButton* m_displayResult;
	PushButton* m_analyze;
	PushButton* m_collect;
	PushButton* m_verify;
	PushButton* m_run;
	// 新增：竞赛和展示相关成员
	std::shared_ptr<Display> m_display;
	uint32_t m_threadId;
};

#endif // QTTEST_H