#include "CorrespondParam/CorrespondParamAPI.h"
#include <QApplication>
#include <QDesktopWidget>
#include <QSettings>
#include <QDir>
#include <QStandardPaths>
#include <QCloseEvent>
#include <cstring>
#include <QDebug>
#include "Dtws.h"
#include "QtControls/PushButton.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "AccountTask.h"
#include "Point/PointAPI.h"
#include "FollowTask.h"
#include "HealTask.h"
#include "SkillTask.h"
#include "CHook/CHookAPI.h"
#include "ClientReceive.h"
#include "CSystem/CSystemAPI.h"
#include "FiveTask.h"
#include "ATask.h"
#include "WaterTask.h"
#include "SmallTask.h"
#include "CStopWatch/CStopWatchAPI.h"
#include "Rect/RectAPI.h"
#include "ConvoyTask.h"
#include "GoFindClickTask.h"
#include "SubmitTask.h"
#include "DtwsParam.h"
#include "StartTask.h"
#include "CloseBeginTask.h"
#include "ClickLoginTask.h"
#include "Config.h"
#include "CKeyboardConfig/CKeyboardConfigAPI.h"
#include "AssignThreadManager/AssignThreadManagerAPI.h"
#include "AssignThreadHelper.h"
#include "GoDestTask.h"
#include "ConvoyDestTask.h"
#include "RaffleTask.h"
#include "PeopleTask.h"
#include "CompetitionPrepareTask.h"

/** Load the business identity on the gateway worker after resident startup. */
static bool loadNetworkIdentity(std::string& name, uint8_t (&device)[16])
{
    name = CSystem::getComputerName();
    if (name.empty()) { return false; }
    const QString root = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    const QString directory = root + QStringLiteral("/xyls/Dtws");
    if (root.isEmpty() || !QDir().mkpath(directory)) { return false; }
    QSettings settings(directory + QStringLiteral("/device.ini"), QSettings::IniFormat);
    if (!settings.contains(QStringLiteral("device")))
    {
        if (!CSystem::secureRandomBytes(device, sizeof(device))) { return false; }
        settings.setValue(QStringLiteral("device"), QByteArray(reinterpret_cast<const char*>(device), sizeof(device)).toHex());
        settings.sync();
    }
    const QByteArray hex = settings.value(QStringLiteral("device")).toByteArray();
    const QByteArray raw = QByteArray::fromHex(hex);
    if (settings.status() != QSettings::NoError || raw.size() != 16 || raw.toHex() != hex.toLower() ||
        raw == QByteArray(16, 0)) { return false; }
    std::memcpy(device, raw.constData(), sizeof(device));
    return true;
}

LRESULT WINAPI KeyboardHookFun(int nCode, WPARAM wParam, LPARAM lParam)
{
	// 请在这里添加消息处理代码

	g_keyboard.acceptParam(wParam, lParam);

	if (g_config.m_isPrintVkCode)
	{
		qDebug("vkcode = %d", static_cast<int32_t>(CHook::GetVkCode(lParam)));
	}

	if (!g_config.m_hook || g_config.m_textWatch.GetWatchTime() < g_config.m_textWatchTime)
	{
		return CallNextHookEx(CHook::s_hHook, nCode, wParam, lParam);
	}
	
	if (g_keyboard.m_keyDown[DEL])
	{
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		AssignThreadManager::instance().stopAllTask();
		if (g_config.m_network) { g_config.m_network->submit(DTWS_STOP); }
	}
	else if (g_keyboard.m_keyDown['4'])
	{
		if (g_config.m_network) { g_config.m_network->submit(DTWS_FOLLOW); }
	}
	else if (g_keyboard.m_keyDown['T'])
	{
		if (g_config.m_network) { g_config.m_network->submit(DTWS_HEAL); }
	}
	else if (g_keyboard.m_keyHasDown[CTRL] && g_keyboard.m_keyDown[MINUS])
	{
		if (g_config.m_network) { g_config.m_network->submit(DTWS_SUBMIT_PLUS, true); }
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		AssignThreadManager::instance().stopAllTask();
		std::shared_ptr<SubmitTask> spTask(new SubmitTask);
		spTask->setParam(1);
		AssignThreadHelper::postEveryAssignTask(spTask);
	}
	else if (g_keyboard.m_keyDown[MINUS])
	{
		if (g_config.m_network) { g_config.m_network->submit(DTWS_SUBMIT, true); }
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		AssignThreadManager::instance().stopAllTask();
		std::shared_ptr<SubmitTask> spTask(new SubmitTask);
		AssignThreadHelper::postEveryAssignTask(spTask);
	}

	if (g_keyboard.m_keyHasDown[CTRL])
	{
		if (g_keyboard.m_keyDown['1'])
		{
			if (g_config.m_network) { g_config.m_network->submit(DTWS_CONFIRM); }
		}
		else if (g_keyboard.m_keyDown['2'])
		{
			if (g_config.m_network) { g_config.m_network->submit(DTWS_ATTACK); }
		}
		else if (g_keyboard.m_keyDown[KEY + '3'])
		{
			CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
			CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
			AssignThreadManager::instance().stopAllTask();
			std::shared_ptr<CompetitionPrepareTask> spCompetitionPrepareTask(new CompetitionPrepareTask);
			CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->postTask(spCompetitionPrepareTask);
		}
		else if (g_keyboard.m_keyDown[KEY + '4'])
		{
			if (g_config.m_network) { g_config.m_network->submit(DTWS_BINGJIANCUN, true); }
			CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
			CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
			AssignThreadManager::instance().stopAllTask();

			std::shared_ptr<GoDestTask> spTask(new GoDestTask);
			std::vector<std::shared_ptr<CTask>> vecTask;
			int32_t accountIndex = -1;
			while (accountIndex++ != g_config.m_accountCount - 1)
			{
				std::shared_ptr<GoDestTask> spAssignTask(new GoDestTask);
				spAssignTask->setAccountIndex(accountIndex);
				spAssignTask->setParam(g_config.m_isBigLache ? "dongbeiyijun" : "bingleibiaojv",
					g_config.m_isBigLache ? 3 : 2, false);
				vecTask.push_back(spAssignTask);
			}
			AssignThreadManager::instance().postAssignTask(vecTask);
		}
		else if (g_keyboard.m_keyDown[KEY + '5'])
		{
			if (g_config.m_network) { g_config.m_network->submit(DTWS_MUFENGLIN, true); }
			CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
			CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
			AssignThreadManager::instance().stopAllTask();

			std::vector<std::shared_ptr<CTask>> vecTask;
			int32_t accountIndex = -1;
			while (accountIndex++ != g_config.m_accountCount - 1)
			{
				std::shared_ptr<ConvoyDestTask> spAssignTask(new ConvoyDestTask);
				spAssignTask->setAccountIndex(accountIndex);
				spAssignTask->setParam(g_config.m_isBigLache ? "dongbeiyijun" : "bingleibiaojv",
					g_config.m_isBigLache ? 0 : 0);
				vecTask.push_back(spAssignTask);
			}
			AssignThreadManager::instance().postAssignTask(vecTask);
		}
		else if (g_keyboard.m_keyDown[KEY + '6'])
		{
			if (g_config.m_network) { g_config.m_network->submit(DTWS_HUILUODAO, true); }
			CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
			CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
			AssignThreadManager::instance().stopAllTask();

			std::vector<std::shared_ptr<CTask>> vecTask;
			int32_t accountIndex = -1;
			while (accountIndex++ != g_config.m_accountCount - 1)
			{
				std::shared_ptr<ConvoyDestTask> spAssignTask(new ConvoyDestTask);
				spAssignTask->setAccountIndex(accountIndex);
				spAssignTask->setParam(g_config.m_isBigLache ? "dongbeiyijun" : "bingleibiaojv",
					g_config.m_isBigLache ? 1 : 1);
				vecTask.push_back(spAssignTask);
			}
			AssignThreadManager::instance().postAssignTask(vecTask);
		}
		else if (g_keyboard.m_keyDown[KEY + '7'])
		{
			if (g_config.m_network) { g_config.m_network->submit(DTWS_LONGMENSHIKU, true); }
			CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
			CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
			AssignThreadManager::instance().stopAllTask();

			std::vector<std::shared_ptr<CTask>> vecTask;
			int32_t accountIndex = -1;
			while (accountIndex++ != g_config.m_accountCount - 1)
			{
				std::shared_ptr<ConvoyDestTask> spAssignTask(new ConvoyDestTask);
				spAssignTask->setAccountIndex(accountIndex);
				spAssignTask->setParam(g_config.m_isBigLache ? "dongbeiyijun" : "bingleibiaojv",
					g_config.m_isBigLache ? 4 : 3);
				vecTask.push_back(spAssignTask);
			}
			AssignThreadManager::instance().postAssignTask(vecTask);
		}
		else if (g_keyboard.m_keyDown[KEY + '8'])
		{
			if (g_config.m_network) { g_config.m_network->submit(DTWS_DALEIGONG, true); }
			CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
			CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
			AssignThreadManager::instance().stopAllTask();

			std::vector<std::shared_ptr<CTask>> vecTask;
			int32_t accountIndex = -1;
			while (accountIndex++ != g_config.m_accountCount - 1)
			{
				std::shared_ptr<ConvoyDestTask> spAssignTask(new ConvoyDestTask);
				spAssignTask->setAccountIndex(accountIndex);
				spAssignTask->setParam(g_config.m_isBigLache ? "dongbeiyijun" : "pihuoshang",
					g_config.m_isBigLache ? 2 : 0);
				vecTask.push_back(spAssignTask);
			}
			AssignThreadManager::instance().postAssignTask(vecTask);
		}
	}
	if (g_keyboard.m_keyHasDown[ALT])
	{
		if (g_keyboard.m_keyDown['1'])
		{
			if (g_config.m_network) { g_config.m_network->submit(DTWS_ESC); }
		}
		else if (g_keyboard.m_keyDown['2'])
		{
			if (g_config.m_network) { g_config.m_network->submit(DTWS_RISE); }
		}
		else if (g_keyboard.m_keyDown['3'])
		{
			if (g_config.m_network) { g_config.m_network->submit(DTWS_PLANT); }
		}
		else if (g_keyboard.m_keyDown['4'])
		{
			if (g_config.m_network) { g_config.m_network->submit(DTWS_TEAM); }
		}
	}

	// 将事件传递到下一个钩子
	return CallNextHookEx(CHook::s_hHook, nCode, wParam, lParam);
}

Dtws::Dtws(QWidget* parent):
	QMainWindow(parent),
	m_account(nullptr),
    m_account2(nullptr),
    m_account3(nullptr),
	m_skill(nullptr),
	m_water(nullptr),
	m_small(nullptr),
	m_muqing(nullptr),
	m_jidi(nullptr),
    m_changshougong(nullptr),
	m_lache(nullptr),
    m_raffle(nullptr),
    m_people(nullptr),
    m_threadId(0),
	m_taskThreadId(0),
    m_networkThreadId(0)
{
	ui.setupUi(this);
	init();
}

Dtws::~Dtws()
{
    shutdown();
}

void Dtws::init()
{
	if (!check())
	{
		return;
	}

    connect(this, &Dtws::networkCommand, this, &Dtws::receiveCommand, Qt::QueuedConnection);
    connect(this, &Dtws::gatewayStatusChanged, this, [this](const QString& message) {
        ui.statusBar->showMessage(message);
    }, Qt::QueuedConnection);
    setWindowTitle(QStringLiteral("Dtws 1.1"));
    ui.statusBar->showMessage(QStringLiteral("正在启动网关 Guard"));
    m_clientReceive.reset(new ClientReceive(loadNetworkIdentity,
        [this](uint64_t generation, uint32_t command, bool stopFirst) {
            emit networkCommand(generation, command, stopFirst);
        }, [this](ClientReceive::Status state, int32_t code) {
            QString message;
            switch (state)
            {
            case ClientReceive::Starting: message = QStringLiteral("正在启动网关 Guard"); break;
            case ClientReceive::StartFailed: message = QStringLiteral("网关 Guard 启动失败（错误 %1），正在重试").arg(code); break;
            case ClientReceive::QueueUnavailable: message = QStringLiteral("Dtws 命令队列初始化失败"); break;
            case ClientReceive::IdentityUnavailable: message = QStringLiteral("无法读取 Dtws 设备标识或计算机名，正在重试"); break;
            case ClientReceive::Connecting: message = QStringLiteral("等待 DtwsServer 连接和注册"); break;
            case ClientReceive::ConnectionFailed: message = QStringLiteral("DtwsServer 连接已结束（状态 %1），正在重试").arg(code); break;
            case ClientReceive::Connected: message = QStringLiteral("已连接 DtwsServer"); break;
            }
            if (code < NI_OK) { qWarning("%s", qPrintable(message)); }
            emit gatewayStatusChanged(message);
        }));
    m_networkThreadId = CTaskThreadManager::instance().init();
    auto worker = CTaskThreadManager::instance().getThreadInterface(m_networkThreadId);
    if (worker && worker->postTask(m_clientReceive)) { g_config.m_network = m_clientReceive.get(); }
    else { ui.statusBar->showMessage(QStringLiteral("网关工作线程启动失败")); }
	QPalette pattle;
	pattle.setColor(QPalette::Background, QColor(100, 0, 0, 255));
	setPalette(pattle);

	g_config.m_textWatch.SetWatchTime(g_config.m_textWatchTime + 1000);

	m_taskThreadId = CTaskThreadManager::instance().init();
	g_config.m_taskThreadId = m_taskThreadId;

	m_threadId = CTaskThreadManager::instance().init();
	g_config.m_threadId = m_threadId;

	const std::string computerName = CSystem::getComputerName();
	if (computerName == THIRD_COMPUTER)
	{
		g_config.m_accountCount = 3;
	}

    const QSize pixels = QApplication::desktop()->screenGeometry(0).size();
    g_config.m_screenPixel = pixels.width() * pixels.height();
    const auto layout = g_config.m_accountConfig.find(g_config.m_screenPixel);
    if (layout != g_config.m_accountConfig.end())
    {
        const auto accounts = layout->second.find(g_config.m_accountCount);
        if (accounts != layout->second.end())
        {
            g_config.m_screen = &accounts->second;
        }
    }

	if (!g_config.m_screen)
    {
        setWindowTitle(QStringLiteral("Dtws - unsupported screen layout"));
        setEnabled(false);
        return;
    }
    if (!m_threadId || !m_taskThreadId || !AssignThreadManager::instance().init(g_config.m_accountCount))
    {
        setEnabled(false);
        shutdown();
        return;
    }

	m_account = new PushButton(this);
	m_account->setText(QStringLiteral("账号"));
	m_account->setBkgColor(QColor(255, 0, 0, 255), QColor(0, 255, 0, 255), QColor(0, 0, 255, 255), QColor(255, 0, 0, 255));
	QObject::connect(m_account, &PushButton::clicked, this, &Dtws::onAccountButtonClicked);

	m_account2 = new PushButton(this);
	m_account2->setText(QStringLiteral("第二批"));
	m_account2->setBkgColor(QColor(255, 0, 0, 255), QColor(0, 255, 0, 255), QColor(0, 0, 255, 255), QColor(255, 0, 0, 255));
	QObject::connect(m_account2, &PushButton::clicked, this, &Dtws::onAccount2ButtonClicked);

	m_account3 = new PushButton(this);
	m_account3->setText(QStringLiteral("第三批"));
	m_account3->setBkgColor(QColor(255, 0, 0, 255), QColor(0, 255, 0, 255), QColor(0, 0, 255, 255), QColor(255, 0, 0, 255));
	QObject::connect(m_account3, &PushButton::clicked, this, &Dtws::onAccount3ButtonClicked);

	m_skill = new PushButton(this);
	m_skill->setText(QStringLiteral("技能"));
	m_skill->setBkgColor(QColor(255, 0, 0, 255), QColor(0, 255, 0, 255), QColor(0, 0, 255, 255), QColor(255, 0, 0, 255));
	QObject::connect(m_skill, &PushButton::clicked, this, &Dtws::onSkillButtonClicked);

	m_water = new PushButton(this);
	m_water->setText(QStringLiteral("采水"));
	m_water->setBkgColor(QColor(255, 0, 0, 255), QColor(0, 255, 0, 255), QColor(0, 0, 255, 255), QColor(255, 0, 0, 255));
	QObject::connect(m_water, &PushButton::clicked, this, &Dtws::onWaterButtonClicked);

	m_small = new PushButton(this);
	m_small->setText(QStringLiteral("缩小"));
	m_small->setBkgColor(QColor(255, 0, 0, 255), QColor(0, 255, 0, 255), QColor(0, 0, 255, 255), QColor(255, 0, 0, 255));
	QObject::connect(m_small, &PushButton::clicked, this, &Dtws::onSmallButtonClicked);

	m_muqing = new PushButton(this);
	m_muqing->setText(QStringLiteral("沐晴凌云寨"));
	m_muqing->setBkgColor(QColor(255, 0, 0, 255), QColor(0, 255, 0, 255), QColor(0, 0, 255, 255), QColor(255, 0, 0, 255));
	QObject::connect(m_muqing, &PushButton::clicked, this, &Dtws::onMuqingButtonClicked);

	m_jidi = new PushButton(this);
	m_jidi->setText(QStringLiteral("基地"));
	m_jidi->setBkgColor(QColor(255, 0, 0, 255), QColor(0, 255, 0, 255), QColor(0, 0, 255, 255), QColor(255, 0, 0, 255));
	QObject::connect(m_jidi, &PushButton::clicked, this, &Dtws::onJidiButtonClicked);

	m_changshougong = new PushButton(this);
	m_changshougong->setText(QStringLiteral("长寿宫"));
	m_changshougong->setBkgColor(QColor(255, 0, 0, 255), QColor(0, 255, 0, 255), QColor(0, 0, 255, 255), QColor(255, 0, 0, 255));
	QObject::connect(m_changshougong, &PushButton::clicked, this, &Dtws::onChangshougongButtonClicked);

	m_lache = new PushButton(this);
	m_lache->setText(QStringLiteral("大车"));
	m_lache->setBkgColor(QColor(255, 0, 0, 255), QColor(0, 255, 0, 255), QColor(0, 0, 255, 255), QColor(255, 0, 0, 255));
	QObject::connect(m_lache, &PushButton::clicked, this, &Dtws::onLacheButtonClicked);

	m_raffle = new PushButton(this);
	m_raffle->setText(QStringLiteral("抽奖"));
	m_raffle->setBkgColor(QColor(255, 0, 0, 255), QColor(0, 255, 0, 255), QColor(0, 0, 255, 255), QColor(255, 0, 0, 255));
	QObject::connect(m_raffle, &PushButton::clicked, this, &Dtws::onRaffleButtonClicked);

	m_people = new PushButton(this);
	m_people->setText(QStringLiteral("加人"));
	m_people->setBkgColor(QColor(255, 0, 0, 255), QColor(0, 255, 0, 255), QColor(0, 0, 255, 255), QColor(255, 0, 0, 255));
	QObject::connect(m_people, &PushButton::clicked, this, &Dtws::onPeopleButtonClicked);

    if (computerName == FIRST_COMPUTER || computerName == WORK_COMPUTER)
    {
        CHook::Init(WH_KEYBOARD_LL, KeyboardHookFun);
    }
}

bool Dtws::check()
{
	return isEnabled();
}

void Dtws::resizeEvent(QResizeEvent* eve)
{
	QMainWindow::resizeEvent(eve);

	if (!m_people || !check())
	{
		return;
	}
	std::vector<PushButton*> vecButton;
	vecButton.push_back(m_account);
	vecButton.push_back(m_account2);
	vecButton.push_back(m_account3);
	vecButton.push_back(m_skill);
	vecButton.push_back(m_water);
	vecButton.push_back(m_small);
	vecButton.push_back(m_muqing);
	vecButton.push_back(m_jidi);
	vecButton.push_back(m_changshougong);
	vecButton.push_back(m_lache);
	vecButton.push_back(m_raffle);
	vecButton.push_back(m_people);

	int32_t cowCount = 4;
	int32_t width = 140;
	int32_t height = 30;
	int32_t space = 10;

	int32_t index = -1;
	while (index++ != vecButton.size() - 1)
	{
		vecButton[index]->setGeometry(index % cowCount * (width + space), index / cowCount * (height + space), width, height);
	}
}

void Dtws::closeEvent(QCloseEvent* eve)
{
    shutdown();
	QMainWindow::closeEvent(eve);
}

void Dtws::onAccountButtonClicked()
{
	showMinimized();
	std::shared_ptr<SleepTask> spSleepTask1(new SleepTask);
	spSleepTask1->setParam(1500);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spSleepTask1);

	std::shared_ptr<StartTask> spStartTask(new StartTask);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spStartTask);

	std::shared_ptr<SleepTask> spSleepTask2(new SleepTask);
	spSleepTask2->setParam(g_config.m_accountCount == 3 ? 25000 : 1000);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spSleepTask2);

	std::shared_ptr<ClickLoginTask> spClickLoginTask(new ClickLoginTask);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spClickLoginTask);

	std::shared_ptr<SmallTask> spSmallTask(new SmallTask);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spSmallTask);

	std::vector<std::pair<std::string, std::string>> vecAccount;
	vecAccount.push_back(std::pair<std::string, std::string>("dtws2shaolin", "yangnan"));
	vecAccount.push_back(std::pair<std::string, std::string>("dtws2hanbingmen", "yangnan"));
	vecAccount.push_back(std::pair<std::string, std::string>("dtws2xiayindao", "yangnan"));
	vecAccount.push_back(std::pair<std::string, std::string>("dtws2baihuaguxi", "yangnan"));
	vecAccount.push_back(std::pair<std::string, std::string>("dtws2baihuayixi", "yangnan"));
	std::shared_ptr<AccountTask> spAccountTask(new AccountTask);
	spAccountTask->setParam(vecAccount);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spAccountTask);

	std::shared_ptr<SleepTask> spSleepTask3(new SleepTask);
	spSleepTask3->setParam(g_config.m_accountCount == 1 ?
		(CSystem::getComputerName() == SECOND_COMPUTER ? 35000 : 20000) : 30000);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spSleepTask3);

	std::shared_ptr<CloseBeginTask> spCloseBeginTask(new CloseBeginTask);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spCloseBeginTask);
}

void Dtws::onAccount2ButtonClicked()
{
	showMinimized();
	std::shared_ptr<SleepTask> spSleepTask1(new SleepTask);
	spSleepTask1->setParam(1500);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spSleepTask1);

	std::shared_ptr<StartTask> spStartTask(new StartTask);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spStartTask);

	std::shared_ptr<SleepTask> spSleepTask2(new SleepTask);
	spSleepTask2->setParam(g_config.m_accountCount == 3 ? 25000 : 1000);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spSleepTask2);

	std::shared_ptr<ClickLoginTask> spClickLoginTask(new ClickLoginTask);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spClickLoginTask);

	std::shared_ptr<SmallTask> spSmallTask(new SmallTask);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spSmallTask);

	std::vector<std::pair<std::string, std::string>> vecAccount;
	vecAccount.push_back(std::pair<std::string, std::string>("dtws2shaolin22", "Yangnan8"));
	vecAccount.push_back(std::pair<std::string, std::string>("dtws2hanbingmen22", "Yangnan8"));
	vecAccount.push_back(std::pair<std::string, std::string>("dtws2xiayindao22", "Yangnan8"));
	vecAccount.push_back(std::pair<std::string, std::string>("dtws2baihuaguxi22", "Yangnan8"));
	vecAccount.push_back(std::pair<std::string, std::string>("dtws2baihuayixi22", "Yangnan8"));
	std::shared_ptr<AccountTask> spAccountTask(new AccountTask);
	spAccountTask->setParam(vecAccount);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spAccountTask);

	std::shared_ptr<SleepTask> spSleepTask3(new SleepTask);
	spSleepTask3->setParam(g_config.m_accountCount == 1 ? 20000 : 30000);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spSleepTask3);

	std::shared_ptr<CloseBeginTask> spCloseBeginTask(new CloseBeginTask);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spCloseBeginTask);
}

void Dtws::onAccount3ButtonClicked()
{
	showMinimized();
	std::shared_ptr<SleepTask> spSleepTask1(new SleepTask);
	spSleepTask1->setParam(1500);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spSleepTask1);

	std::shared_ptr<StartTask> spStartTask(new StartTask);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spStartTask);

	std::shared_ptr<SleepTask> spSleepTask2(new SleepTask);
	spSleepTask2->setParam(g_config.m_accountCount == 3 ? 25000 : 1000);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spSleepTask2);

	std::shared_ptr<ClickLoginTask> spClickLoginTask(new ClickLoginTask);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spClickLoginTask);

	std::shared_ptr<SmallTask> spSmallTask(new SmallTask);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spSmallTask);

	std::vector<std::pair<std::string, std::string>> vecAccount;
	vecAccount.push_back(std::pair<std::string, std::string>("dtws2shaolin33", "Yangnan8"));
	vecAccount.push_back(std::pair<std::string, std::string>("dtws2tianshameng", "yangnan"));
	vecAccount.push_back(std::pair<std::string, std::string>("dtws2xiayindao33", "Yangnan8"));
	vecAccount.push_back(std::pair<std::string, std::string>("dtws2baihuaguxi33", "Yangnan8"));
	vecAccount.push_back(std::pair<std::string, std::string>("dtws2baihuayixi33", "Yangnan8"));
	std::shared_ptr<AccountTask> spAccountTask(new AccountTask);
	spAccountTask->setParam(vecAccount);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spAccountTask);

	std::shared_ptr<SleepTask> spSleepTask3(new SleepTask);
	spSleepTask3->setParam(g_config.m_accountCount == 1 ? 20000 : 30000);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spSleepTask3);

	std::shared_ptr<CloseBeginTask> spCloseBeginTask(new CloseBeginTask);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spCloseBeginTask);
}

void Dtws::onSkillButtonClicked()
{
	showMinimized();
	std::shared_ptr<SkillTask> spSkillTask(new SkillTask);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spSkillTask);
}

void Dtws::onWaterButtonClicked()
{
	showMinimized();
	CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
	CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
	AssignThreadManager::instance().stopAllTask();
	std::shared_ptr<WaterTask> spTask(new WaterTask);
	AssignThreadHelper::postEveryAssignTask(spTask);
}

void Dtws::onSmallButtonClicked()
{
	showMinimized();
	std::shared_ptr<SmallTask> spSmallTask(new SmallTask);
	CTaskThreadManager::instance().getThreadInterface(m_threadId)->postTask(spSmallTask);
}

void Dtws::onMuqingButtonClicked()
{
	g_config.m_muqing = !g_config.m_muqing;
	m_muqing->setText(g_config.m_muqing ? QStringLiteral("沐晴凌云寨") : QStringLiteral("沐晴百花医"));
}

void Dtws::onJidiButtonClicked()
{
	showMinimized();
	CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
	CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
	AssignThreadManager::instance().stopAllTask();

	if (CSystem::getComputerName() == FIRST_COMPUTER)
	{
		if (g_config.m_network) { g_config.m_network->submit(DTWS_JIDI); }
	}

	std::vector<std::shared_ptr<CTask>> vecTask;
	int32_t accountIndex = -1;
	while (accountIndex++ != g_config.m_accountCount - 1)
	{
		std::shared_ptr<GoDestTask> spAssignTask(new GoDestTask);
		spAssignTask->setAccountIndex(accountIndex);
		spAssignTask->setParam("ganquangujieyinren", 0, true);
		vecTask.push_back(spAssignTask);
	}
	AssignThreadManager::instance().postAssignTask(vecTask);
}

void Dtws::onChangshougongButtonClicked()
{
	showMinimized();
	CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
	CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
	AssignThreadManager::instance().stopAllTask();

	if (CSystem::getComputerName() == FIRST_COMPUTER)
	{
		if (g_config.m_network) { g_config.m_network->submit(DTWS_CHANGSHOUGONG); }
	}

	std::vector<std::shared_ptr<CTask>> vecTask;
	int32_t accountIndex = -1;
	while (accountIndex++ != g_config.m_accountCount - 1)
	{
		std::shared_ptr<GoDestTask> spAssignTask(new GoDestTask);
		spAssignTask->setAccountIndex(accountIndex);
		spAssignTask->setParam("pingkouzhenren", 0, false);
		vecTask.push_back(spAssignTask);
	}
	AssignThreadManager::instance().postAssignTask(vecTask);
}

void Dtws::onLacheButtonClicked()
{
	if (CSystem::getComputerName() == FIRST_COMPUTER)
	{
		g_config.m_isBigLache = !g_config.m_isBigLache;
		m_lache->setText(g_config.m_isBigLache ? QStringLiteral("大车") : QStringLiteral("小车"));
		if (g_config.m_network) { g_config.m_network->submit(g_config.m_isBigLache ? DTWS_DACHE : DTWS_XIAOCHE); }
	}
}

void Dtws::onChangeLacheText()
{
	m_lache->setText(g_config.m_isBigLache ? QStringLiteral("大车") : QStringLiteral("小车"));
}

void Dtws::onRaffleButtonClicked()
{
	showMinimized();
	CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
	CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
	AssignThreadManager::instance().stopAllTask();

	if (CSystem::getComputerName() == FIRST_COMPUTER)
	{
		if (g_config.m_network) { g_config.m_network->submit(DTWS_RAFFLE); }
	}

	std::shared_ptr<RaffleTask> spTask(new RaffleTask);
	AssignThreadHelper::postEveryAssignTask(spTask);
}

void Dtws::onPeopleButtonClicked()
{
	showMinimized();
	CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
	CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
	AssignThreadManager::instance().stopAllTask();

	std::shared_ptr<PeopleTask> spTask(new PeopleTask);
	AssignThreadHelper::postEveryAssignTask(spTask);
}
void Dtws::shutdown()
{
    if (!m_taskThreadId && !m_threadId && !m_networkThreadId)
    {
        return;
    }
    CHook::Uninit();
    if (m_clientReceive)
    {
        m_clientReceive->stopTask();
    }
    auto& manager = CTaskThreadManager::instance();
    if (m_networkThreadId)
    {
        manager.uninit(m_networkThreadId);
        m_networkThreadId = 0;
    }
    auto task = manager.getThreadInterface(m_taskThreadId);
    auto actions = manager.getThreadInterface(m_threadId);
    if (task) { task->stopAllTask(); }
    if (actions) { actions->stopAllTask(); }
    AssignThreadManager::instance().stopAllTask();
    if (m_taskThreadId) { manager.uninit(m_taskThreadId); }
    if (m_threadId) { manager.uninit(m_threadId); }
    AssignThreadManager::instance().uninit();
    m_taskThreadId = m_threadId = 0;
    g_config.m_taskThreadId = g_config.m_threadId = 0;
    g_config.m_network = nullptr;
    m_clientReceive.reset();
}
