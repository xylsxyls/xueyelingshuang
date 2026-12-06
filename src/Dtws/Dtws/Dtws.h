#ifndef QTTEST_H
#define QTTEST_H

#include <QtWidgets/QMainWindow>
#include <memory>
#include "ui_Dtws.h"

class PushButton;
class ClientReceive;

class Dtws : public QMainWindow
{
	Q_OBJECT
public:
	Dtws(QWidget* parent = nullptr);
	~Dtws();

protected:
	void init();
    void shutdown();
	bool check();

protected:
	void resizeEvent(QResizeEvent* eve);
	void closeEvent(QCloseEvent* eve);

Q_SIGNALS:
    void gatewayStatusChanged(QString message);
	void networkCommand(quint64 generation, uint command, bool stopFirst);

private slots:
    void receiveCommand(quint64 generation, uint command, bool stopFirst);
	void onAccountButtonClicked();
	void onAccount2ButtonClicked();
	void onAccount3ButtonClicked();
	void onSkillButtonClicked();
	void onWaterButtonClicked();
	void onSmallButtonClicked();
	void onMuqingButtonClicked();
	void onJidiButtonClicked();
	void onChangshougongButtonClicked();
	void onLacheButtonClicked();
	void onChangeLacheText();
	void onRaffleButtonClicked();
	void onPeopleButtonClicked();

private:
	Ui::DtwsClass ui;
	PushButton* m_account;
	PushButton* m_account2;
	PushButton* m_account3;
	PushButton* m_skill;
	PushButton* m_water;
	PushButton* m_small;
	PushButton* m_muqing;
	PushButton* m_jidi;
	PushButton* m_changshougong;
	PushButton* m_lache;
	PushButton* m_raffle;
	PushButton* m_people;
	uint32_t m_threadId;
	uint32_t m_taskThreadId;
	uint32_t m_networkThreadId;
    std::shared_ptr<ClientReceive> m_clientReceive;
};

#endif // QTTEST_H
