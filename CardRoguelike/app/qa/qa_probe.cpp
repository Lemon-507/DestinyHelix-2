#include "qa_probe.h"

#include <cstdio>

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QSaveFile>
#include <QtCore/QSysInfo>
#include <QtCore/QThread>
#include <QtCore/QTimeZone>
#include <QtCore/QTimer>
#include <QtGui/QGuiApplication>
#include <QtGui/QScreen>

#include "battle/logic/battlefsm.h"
#include "battle/entities/actor.h"
#include "battle/entities/enemy.h"
#include "battle/entities/player.h"
#include "events/event_database.h"
#include "game_manager.h"
#include "map/map_manager.h"
#include "map/node_type.h"
#include "systems/event_bus.h"
#include "views/main_window.h"

namespace {

QStringList splitIdList(const QString &value)
{
    QStringList ids;
    const QStringList parts = value.split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        const QString trimmed = part.trimmed();
        if (!trimmed.isEmpty()) {
            ids.append(trimmed);
        }
    }
    return ids;
}

QString combatNodeTypeName(NodeType type)
{
    switch (type) {
    case NodeType::Boss:
        return QStringLiteral("boss");
    case NodeType::Elite:
        return QStringLiteral("elite");
    case NodeType::NormalEnemy:
        return QStringLiteral("normal");
    default:
        break;
    }
    return QStringLiteral("other");
}

QJsonArray buffArray(const Actor *actor)
{
    QJsonArray buffs;
    if (actor == nullptr) {
        return buffs;
    }
    const QVector<QPair<QString, int>> entries = actor->buffEntries();
    for (const QPair<QString, int> &entry : entries) {
        QJsonObject buff;
        buff.insert(QStringLiteral("id"), entry.first);
        buff.insert(QStringLiteral("value"), entry.second);
        buffs.append(buff);
    }
    return buffs;
}

void warn(const QString &message)
{
    const QByteArray line = QStringLiteral("QA warning: %1\n").arg(message).toLocal8Bit();
    std::fwrite(line.constData(), 1, static_cast<size_t>(line.size()), stderr);
    std::fflush(stderr);
}

} // namespace

QaProbe::QaProbe(QObject *parent)
    : QObject(parent)
{
}

QaProbe::~QaProbe()
{
    flushEvents();
    if (m_eventsFile != nullptr) {
        delete m_eventsFile;
        m_eventsFile = nullptr;
    }
}

QaProbe &QaProbe::instance()
{
    static QaProbe probe;
    return probe;
}

QaConfig QaProbe::parseArgs(int argc, char *argv[])
{
    QStringList arguments;
    arguments.reserve(argc);
    for (int i = 0; i < argc; ++i) {
        arguments.append(QString::fromLocal8Bit(argv[i]));
    }
    return parseArguments(arguments);
}

QaConfig QaProbe::parseArguments(const QStringList &arguments)
{
    QaConfig config;
    for (int i = 1; i < arguments.size(); ++i) {
        const QString &arg = arguments.at(i);
        if (!arg.startsWith(QStringLiteral("--qa-"))) {
            continue;
        }

        const int equalIndex = arg.indexOf(QLatin1Char('='));
        const QString key = equalIndex >= 0 ? arg.left(equalIndex) : arg;
        const QString value = equalIndex >= 0 ? arg.mid(equalIndex + 1) : QString();

        if (key == QStringLiteral("--qa-dir")) {
            if (value.isEmpty() || !QDir::isAbsolutePath(value)) {
                warn(QStringLiteral("ignoring --qa-dir (must be an absolute path): %1").arg(value));
                continue;
            }
            config.dir = QDir::cleanPath(QDir(value).absolutePath());
        } else if (key == QStringLiteral("--qa-seed")) {
            bool ok = false;
            const uint parsed = value.toUInt(&ok);
            if (!ok) {
                warn(QStringLiteral("ignoring invalid --qa-seed: %1").arg(value));
                continue;
            }
            config.seed = static_cast<int>(parsed & 0x7FFFFFFFu);
        } else if (key == QStringLiteral("--qa-grant")) {
            config.grants = splitIdList(value);
        } else if (key == QStringLiteral("--qa-potion") || key == QStringLiteral("--qa-grant-potion")) {
            config.potions = splitIdList(value);
        } else if (key == QStringLiteral("--qa-deck")) {
            config.deck = splitIdList(value);
        } else if (key == QStringLiteral("--qa-hp")) {
            bool ok = false;
            const int parsed = value.toInt(&ok);
            if (!ok) {
                warn(QStringLiteral("ignoring invalid --qa-hp: %1").arg(value));
                continue;
            }
            config.hp = parsed;
        } else if (key == QStringLiteral("--qa-no-save")) {
            // Reserved by the spec; no behaviour in v0.1/v0.2.
        } else {
            warn(QStringLiteral("ignoring unknown QA argument: %1").arg(arg));
        }
    }

    config.enabled = !config.dir.isEmpty();
    return config;
}

void QaProbe::initialize(const QaConfig &config, int argc, char *argv[])
{
    if (!config.enabled || m_initialized) {
        return;
    }

    m_config = config;
    QDir outputDir(m_config.dir);
    if (!outputDir.exists() && !QDir().mkpath(outputDir.absolutePath())) {
        warn(QStringLiteral("cannot create --qa-dir: %1").arg(m_config.dir));
        m_config.enabled = false;
        return;
    }

    m_initialized = true;
    m_clock.start();
    m_startEpochMs = QDateTime::currentMSecsSinceEpoch();

    m_eventsFile = new QFile(outputDir.filePath(QStringLiteral("events.jsonl")));
    if (!m_eventsFile->open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        warn(QStringLiteral("cannot open events.jsonl"));
        delete m_eventsFile;
        m_eventsFile = nullptr;
    }

    connectEventBus();
    writeMeta(argc, argv);

    QJsonObject startPayload;
    startPayload.insert(QStringLiteral("pid"), static_cast<double>(QCoreApplication::applicationPid()));
    startPayload.insert(QStringLiteral("args"), m_config.dir);
    startPayload.insert(QStringLiteral("seed"), m_config.seed);
    startPayload.insert(QStringLiteral("grants"), QJsonArray::fromStringList(m_config.grants));
    startPayload.insert(QStringLiteral("potions"), QJsonArray::fromStringList(m_config.potions));
    startPayload.insert(QStringLiteral("deck"), QJsonArray::fromStringList(m_config.deck));
    startPayload.insert(QStringLiteral("hp"), m_config.hp);
    startPayload.insert(QStringLiteral("timezone"),
                        QString::fromLatin1(QTimeZone::systemTimeZoneId()));
    startPayload.insert(QStringLiteral("qt"), QString::fromLatin1(qVersion()));
    startPayload.insert(QStringLiteral("exe"), QCoreApplication::applicationFilePath());
    QJsonObject screen;
    if (QGuiApplication::primaryScreen() != nullptr) {
        const QRect geometry = QGuiApplication::primaryScreen()->geometry();
        screen.insert(QStringLiteral("w"), geometry.width());
        screen.insert(QStringLiteral("h"), geometry.height());
        screen.insert(QStringLiteral("dpr"), QGuiApplication::primaryScreen()->devicePixelRatio());
    }
    startPayload.insert(QStringLiteral("screen"), screen);
    event(QStringLiteral("probe_start"), startPayload);

    m_timer = new QTimer(this);
    m_timer->setInterval(100);
    connect(m_timer, &QTimer::timeout, this, [this]() {
        ++m_tickCount;
        if (m_tickCount % 10 == 0) {
            // 1 Hz liveness marker; the driver can use it to tell a stale
            // snapshot from a stopped probe.
            QJsonObject heartbeat;
            heartbeat.insert(QStringLiteral("page"), m_page);
            event(QStringLiteral("probe_heartbeat"), heartbeat);
        }
        emit tick();
    });
    m_timer->start();

    connect(qApp, &QCoreApplication::aboutToQuit, this, [this]() {
        shutdown(QStringLiteral("app_quit"));
    });
}

bool QaProbe::active() const
{
    return m_config.enabled && m_initialized && !m_stopped;
}

const QaConfig &QaProbe::config() const
{
    return m_config;
}

qint64 QaProbe::elapsedMs() const
{
    return m_clock.isValid() ? m_clock.elapsed() : 0;
}

void QaProbe::attach(MainWindow *window)
{
    if (!active()) {
        return;
    }

    m_window = window;
    m_page = window != nullptr ? window->qaPageName() : QStringLiteral("menu");

    QJsonObject payload;
    payload.insert(QStringLiteral("from"), QString());
    payload.insert(QStringLiteral("to"), m_page);
    event(QStringLiteral("page"), payload);
}

MainWindow *QaProbe::window() const
{
    return m_window;
}

void QaProbe::markReady()
{
    if (!active() || m_readyWritten) {
        return;
    }

    if (m_window != nullptr) {
        m_window->qaFlush();
    }
    writeReady();
    m_readyWritten = true;
}

void QaProbe::shutdown(const QString &reason)
{
    if (!m_initialized || m_stopped) {
        return;
    }

    m_stopped = true;
    if (m_timer != nullptr) {
        m_timer->stop();
    }

    QJsonObject payload;
    payload.insert(QStringLiteral("reason"), reason);
    event(QStringLiteral("probe_stop"), payload);

    flushEvents();
    if (m_eventsFile != nullptr) {
        m_eventsFile->flush();
        m_eventsFile->close();
    }
}

void QaProbe::writeMeta(int argc, char *argv[])
{
    QJsonObject meta;
    meta.insert(QStringLiteral("pid"), static_cast<double>(QCoreApplication::applicationPid()));
    meta.insert(QStringLiteral("started"),
                QDateTime::currentDateTime().toString(Qt::ISODate));
    meta.insert(QStringLiteral("cwd"), QDir::currentPath());
    meta.insert(QStringLiteral("qt"), QString::fromLatin1(qVersion()));
    meta.insert(QStringLiteral("timezone"),
                QString::fromLatin1(QTimeZone::systemTimeZoneId()));
    meta.insert(QStringLiteral("os"), QSysInfo::prettyProductName());

    QJsonArray args;
    for (int i = 0; i < argc; ++i) {
        args.append(QString::fromLocal8Bit(argv[i]));
    }
    meta.insert(QStringLiteral("argv"), args);

    const QString exePath = QCoreApplication::applicationFilePath();
    const QFileInfo exeInfo(exePath);
    QJsonObject exe;
    exe.insert(QStringLiteral("path"), exePath);
    exe.insert(QStringLiteral("size"), static_cast<double>(exeInfo.size()));
    exe.insert(QStringLiteral("mtime"),
               exeInfo.lastModified().toString(Qt::ISODate));
    meta.insert(QStringLiteral("exe"), exe);

    QJsonObject screen;
    QJsonObject available;
    if (QGuiApplication::primaryScreen() != nullptr) {
        const QRect geometry = QGuiApplication::primaryScreen()->geometry();
        const QRect availableGeometry = QGuiApplication::primaryScreen()->availableGeometry();
        screen.insert(QStringLiteral("w"), geometry.width());
        screen.insert(QStringLiteral("h"), geometry.height());
        screen.insert(QStringLiteral("x"), geometry.x());
        screen.insert(QStringLiteral("y"), geometry.y());
        available.insert(QStringLiteral("w"), availableGeometry.width());
        available.insert(QStringLiteral("h"), availableGeometry.height());
        available.insert(QStringLiteral("x"), availableGeometry.x());
        available.insert(QStringLiteral("y"), availableGeometry.y());
        meta.insert(QStringLiteral("dpr"), QGuiApplication::primaryScreen()->devicePixelRatio());
    }
    meta.insert(QStringLiteral("screen"), screen);
    meta.insert(QStringLiteral("screenAvailable"), available);

    QJsonObject qa;
    qa.insert(QStringLiteral("dir"), m_config.dir);
    qa.insert(QStringLiteral("seed"), m_config.seed);
    qa.insert(QStringLiteral("grants"), QJsonArray::fromStringList(m_config.grants));
    qa.insert(QStringLiteral("potions"), QJsonArray::fromStringList(m_config.potions));
    qa.insert(QStringLiteral("deck"), QJsonArray::fromStringList(m_config.deck));
    qa.insert(QStringLiteral("hp"), m_config.hp);
    meta.insert(QStringLiteral("qa"), qa);

    writeAtomic(QStringLiteral("meta.json"), meta);
}

void QaProbe::writeAtomic(const QString &fileName, const QJsonObject &object)
{
    const QString path = QDir(m_config.dir).filePath(fileName);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        warn(QStringLiteral("cannot open %1 for writing").arg(path));
        return;
    }

    file.write(QJsonDocument(object).toJson(QJsonDocument::Compact));
    if (!file.commit()) {
        warn(QStringLiteral("cannot commit %1").arg(path));
    }
}

void QaProbe::writeReady()
{
    QSaveFile file(QDir(m_config.dir).filePath(QStringLiteral("ready.flag")));
    if (!file.open(QIODevice::WriteOnly)) {
        warn(QStringLiteral("cannot write ready.flag"));
        return;
    }
    file.write("READY\n");
    if (!file.commit()) {
        warn(QStringLiteral("cannot commit ready.flag"));
    }
}

void QaProbe::writeState(const QJsonObject &state)
{
    if (!active()) {
        return;
    }
    writeSnapshot(QStringLiteral("state.json"), state);
}

void QaProbe::writeUi(const QJsonObject &ui)
{
    if (!active()) {
        return;
    }
    writeSnapshot(QStringLiteral("ui.json"), ui);
}

void QaProbe::writeSnapshot(const QString &fileName, const QJsonObject &object)
{
    const QString path = QDir(m_config.dir).filePath(fileName);
    const QByteArray payload = QJsonDocument(object).toJson(QJsonDocument::Compact);

    // QSaveFile writes a sibling temp file and renames it over the target only on
    // commit(); a concurrent reader that opened the target without
    // FILE_SHARE_DELETE can make that rename fail with a sharing violation. Retry
    // a few times and keep the old (fully readable) snapshot if all attempts fail.
    constexpr int kAttempts = 3;
    for (int attempt = 1; attempt <= kAttempts; ++attempt) {
        QSaveFile file(path);
        if (file.open(QIODevice::WriteOnly)) {
            file.write(payload);
            if (file.commit()) {
                return;
            }
        }
        QThread::msleep(2);
    }

    // Rate-limit the diagnostic to 1/s so a persistent reader conflict cannot
    // flood events.jsonl; the driver watches for this event to distinguish "probe
    // I/O trouble" from "game stuck".
    const qint64 now = elapsedMs();
    if (now - m_lastIoErrorMs >= 1000) {
        m_lastIoErrorMs = now;
        QJsonObject ioError;
        ioError.insert(QStringLiteral("file"), fileName);
        ioError.insert(QStringLiteral("attempts"), kAttempts);
        ioError.insert(QStringLiteral("page"), m_page);
        event(QStringLiteral("probe_io_error"), ioError);
    }
}

void QaProbe::appendEventLine(const QJsonObject &eventObject)
{
    if (m_eventsFile == nullptr || !m_eventsFile->isOpen()) {
        return;
    }

    m_eventsFile->write(QJsonDocument(eventObject).toJson(QJsonDocument::Compact));
    m_eventsFile->write("\n", 1);
    m_eventsFile->flush();
}

void QaProbe::flushEvents()
{
    if (m_eventsFile != nullptr && m_eventsFile->isOpen()) {
        m_eventsFile->flush();
    }
}

void QaProbe::event(const QString &name, const QJsonObject &payload)
{
    if (!m_initialized || m_eventsFile == nullptr) {
        return;
    }

    QJsonObject object;
    object.insert(QStringLiteral("ts"), static_cast<double>(elapsedMs()));
    object.insert(QStringLiteral("event"), name);
    for (auto it = payload.constBegin(); it != payload.constEnd(); ++it) {
        if (it.key() != QStringLiteral("ts") && it.key() != QStringLiteral("event")) {
            object.insert(it.key(), it.value());
        }
    }
    appendEventLine(object);
}

void QaProbe::onPageChanged(const QString &page)
{
    if (!active() || page == m_page) {
        return;
    }

    QJsonObject payload;
    payload.insert(QStringLiteral("from"), m_page);
    payload.insert(QStringLiteral("to"), page);
    event(QStringLiteral("page"), payload);
    m_page = page;

    if (page == QStringLiteral("death")) {
        event(QStringLiteral("death"));
    }
}

void QaProbe::onNewGame(const QString &character, int seed)
{
    if (!active()) {
        return;
    }

    QJsonObject gm;
    gm.insert(QStringLiteral("grants"), QJsonArray::fromStringList(m_config.grants));
    gm.insert(QStringLiteral("potions"), QJsonArray::fromStringList(m_config.potions));
    gm.insert(QStringLiteral("deck"), QJsonArray::fromStringList(m_config.deck));
    gm.insert(QStringLiteral("hp"), m_config.hp);

    QJsonObject payload;
    payload.insert(QStringLiteral("character"), character);
    payload.insert(QStringLiteral("seed"), seed);
    payload.insert(QStringLiteral("gm"), gm);
    event(QStringLiteral("new_game"), payload);
}

void QaProbe::onRelicAdded(const QString &relicId, const QString &source)
{
    if (!active()) {
        return;
    }
    QJsonObject payload;
    payload.insert(QStringLiteral("relicId"), relicId);
    payload.insert(QStringLiteral("source"), source);
    event(QStringLiteral("relic_added"), payload);
}

void QaProbe::onMapMove(int fromX, int fromY, int toX, int toY, const QString &nodeType,
                        int stepsBefore, int stepsAfter, int shrinkBefore, int shrinkAfter)
{
    if (!active()) {
        return;
    }
    QJsonObject payload;
    payload.insert(QStringLiteral("fromX"), fromX);
    payload.insert(QStringLiteral("fromY"), fromY);
    payload.insert(QStringLiteral("toX"), toX);
    payload.insert(QStringLiteral("toY"), toY);
    payload.insert(QStringLiteral("nodeType"), nodeType);
    payload.insert(QStringLiteral("stepsBefore"), stepsBefore);
    payload.insert(QStringLiteral("stepsAfter"), stepsAfter);
    payload.insert(QStringLiteral("shrinkBefore"), shrinkBefore);
    payload.insert(QStringLiteral("shrinkAfter"), shrinkAfter);
    event(QStringLiteral("map_move"), payload);
}

void QaProbe::onCardPlay(const QString &cardId, int handIndex, int targetEnemyIndex, int cost,
                         int energyAfter)
{
    if (!active()) {
        return;
    }
    QJsonObject payload;
    payload.insert(QStringLiteral("cardId"), cardId);
    payload.insert(QStringLiteral("handIndex"), handIndex);
    payload.insert(QStringLiteral("targetEnemyIndex"), targetEnemyIndex);
    payload.insert(QStringLiteral("cost"), cost);
    payload.insert(QStringLiteral("energyAfter"), energyAfter);
    event(QStringLiteral("card_play"), payload);
}

void QaProbe::onPotionUse(const QString &potionId, const QString &context, int targetEnemyIndex)
{
    if (!active()) {
        return;
    }
    QJsonObject payload;
    payload.insert(QStringLiteral("potionId"), potionId);
    payload.insert(QStringLiteral("context"), context);
    payload.insert(QStringLiteral("targetEnemyIndex"), targetEnemyIndex);
    event(QStringLiteral("potion_use"), payload);
}

void QaProbe::onRewardRoll(const QJsonArray &offers)
{
    if (!active()) {
        return;
    }
    QJsonObject payload;
    payload.insert(QStringLiteral("offers"), offers);
    event(QStringLiteral("reward_roll"), payload);
}

void QaProbe::onRewardClaim(const QJsonObject &payload)
{
    if (!active()) {
        return;
    }
    event(QStringLiteral("reward_claim"), payload);
}

void QaProbe::onShopRoll(const QJsonArray &offers)
{
    if (!active()) {
        return;
    }
    QJsonObject payload;
    payload.insert(QStringLiteral("offers"), offers);
    event(QStringLiteral("shop_roll"), payload);
}

void QaProbe::onShopPurchase(const QJsonObject &payload)
{
    if (!active()) {
        return;
    }
    event(QStringLiteral("shop_purchase"), payload);
}

void QaProbe::onEventTrigger(const EventData &eventData)
{
    if (!active()) {
        return;
    }

    QJsonArray options;
    for (int i = 0; i < eventData.options.size(); ++i) {
        QJsonObject option;
        option.insert(QStringLiteral("index"), i);
        option.insert(QStringLiteral("text"), eventData.options.at(i).text);
        options.append(option);
    }

    QJsonObject payload;
    payload.insert(QStringLiteral("id"), eventData.id);
    payload.insert(QStringLiteral("title"), eventData.name);
    payload.insert(QStringLiteral("options"), options);
    event(QStringLiteral("event_trigger"), payload);
}

void QaProbe::onEventChoice(int optionIndex, const QString &effects,
                            const QStringList &newRelics)
{
    if (!active()) {
        return;
    }

    for (const QString &relicId : newRelics) {
        onRelicAdded(relicId, QStringLiteral("event"));
    }

    QJsonObject payload;
    payload.insert(QStringLiteral("optionIndex"), optionIndex);
    payload.insert(QStringLiteral("effects"), effects);
    event(QStringLiteral("event_choice"), payload);
}

void QaProbe::onCampfireAction(const QString &action, int amount, const QString &cardId)
{
    if (!active()) {
        return;
    }
    QJsonObject payload;
    payload.insert(QStringLiteral("action"), action);
    payload.insert(QStringLiteral("amount"), amount);
    payload.insert(QStringLiteral("cardId"), cardId);
    event(QStringLiteral("campfire_action"), payload);
}

void QaProbe::onSettlement(bool victory, int steps, int gold, int hp)
{
    if (!active()) {
        return;
    }
    QJsonObject payload;
    payload.insert(QStringLiteral("victory"), victory);
    payload.insert(QStringLiteral("steps"), steps);
    payload.insert(QStringLiteral("gold"), gold);
    payload.insert(QStringLiteral("hp"), hp);
    event(QStringLiteral("settlement"), payload);
}

void QaProbe::connectEventBus()
{
    EventBus &bus = EventBus::instance();
    // battle/turn/combat events are delivered one event-loop step later than the
    // game's own synchronous handlers (relic effects on the same EventBus signal),
    // so the recorded snapshots include their aftermath (see analyst finding:
    // GameManager::startCombat only sets the relic battle context after
    // BattleFSM::startCombat has emitted battleStarted).
    connect(&bus, &EventBus::battleStarted, this, &QaProbe::handleBattleStarted,
            Qt::QueuedConnection);
    connect(&bus, &EventBus::playerTurnStarted, this, &QaProbe::handlePlayerTurnStarted,
            Qt::QueuedConnection);
    connect(&bus, &EventBus::playerPlayedAttack, this, &QaProbe::handlePlayerPlayedAttack);
    connect(&bus, &EventBus::combatEnded, this, &QaProbe::handleCombatEnded,
            Qt::QueuedConnection);
    connect(&bus, &EventBus::shrinkTriggered, this, &QaProbe::handleShrinkTriggered);
    connect(&bus, &EventBus::damageResolved, this, &QaProbe::handleDamageResolved);
    connect(&bus, &EventBus::healResolved, this, &QaProbe::handleHealResolved);
    connect(&bus, &EventBus::powerApplied, this, &QaProbe::handlePowerApplied);
    connect(&bus, &EventBus::relicTriggered, this, &QaProbe::handleRelicTriggered);
    connect(&bus, &EventBus::relicRemoved, this, &QaProbe::handleRelicRemoved);
}

int QaProbe::enemyIndexFor(const Actor *actor) const
{
    if (actor == nullptr || m_window == nullptr) {
        return -1;
    }
    GameManager *gameManager = m_window->qaGameManager();
    if (gameManager == nullptr) {
        return -1;
    }

    QVector<Enemy *> enemies;
    if (gameManager->battleFsm() != nullptr) {
        enemies = gameManager->battleFsm()->enemies();
    }
    if (enemies.isEmpty()) {
        enemies = gameManager->currentEncounterEnemies();
    }
    for (int i = 0; i < enemies.size(); ++i) {
        if (static_cast<const Actor *>(enemies.at(i)) == actor) {
            return i;
        }
    }
    return -1;
}

QString QaProbe::actorRef(Actor *actor) const
{
    if (actor == nullptr) {
        return QStringLiteral("none");
    }
    if (m_window != nullptr) {
        GameManager *gameManager = m_window->qaGameManager();
        if (gameManager != nullptr && actor == gameManager->player()) {
            return QStringLiteral("player");
        }
    }
    const int index = enemyIndexFor(actor);
    if (index >= 0) {
        return QStringLiteral("enemy:%1").arg(index);
    }
    return QStringLiteral("actor");
}

int QaProbe::nodeTypeAtPlayer() const
{
    if (m_window == nullptr) {
        return -1;
    }
    GameManager *gameManager = m_window->qaGameManager();
    if (gameManager == nullptr || gameManager->mapManager() == nullptr) {
        return -1;
    }
    MapManager *mapManager = gameManager->mapManager();
    const int x = mapManager->playerX();
    const int y = mapManager->playerY();
    if (x < 0 || y < 0) {
        return -1;
    }
    return static_cast<int>(mapManager->nodeType(x, y));
}

void QaProbe::handleBattleStarted()
{
    if (!active() || m_window == nullptr) {
        return;
    }
    GameManager *gameManager = m_window->qaGameManager();
    if (gameManager == nullptr || gameManager->battleFsm() == nullptr) {
        return;
    }
    BattleFSM *fsm = gameManager->battleFsm();

    QJsonArray enemies;
    for (Enemy *enemy : fsm->enemies()) {
        if (enemy == nullptr) {
            continue;
        }
        QJsonObject entry;
        entry.insert(QStringLiteral("id"), enemy->enemyId());
        entry.insert(QStringLiteral("name"),
                     enemy->data() != nullptr ? enemy->data()->name : enemy->enemyId());
        entry.insert(QStringLiteral("hp"), enemy->currentHp());
        entry.insert(QStringLiteral("maxHp"), enemy->maxHp());
        entry.insert(QStringLiteral("buffs"), buffArray(enemy));
        enemies.append(entry);
    }

    QJsonObject payload;
    QString nodeType = QStringLiteral("other");
    if (gameManager->mapManager() != nullptr) {
        const int x = gameManager->mapManager()->playerX();
        const int y = gameManager->mapManager()->playerY();
        if (x >= 0 && y >= 0) {
            nodeType = combatNodeTypeName(gameManager->mapManager()->nodeType(x, y));
        }
    }
    payload.insert(QStringLiteral("nodeType"), nodeType);
    payload.insert(QStringLiteral("shrinkCount"), fsm->shrinkCount());
    payload.insert(QStringLiteral("enemies"), enemies);
    event(QStringLiteral("battle_start"), payload);
    m_battleActive = true;
}

void QaProbe::handlePlayerPlayedAttack(int attackCount)
{
    if (!active()) {
        return;
    }
    QJsonObject payload;
    payload.insert(QStringLiteral("count"), attackCount);
    event(QStringLiteral("attack_count"), payload);
}

void QaProbe::handlePlayerTurnStarted()
{
    if (!active() || m_window == nullptr || !m_battleActive) {
        return;
    }
    GameManager *gameManager = m_window->qaGameManager();
    if (gameManager == nullptr || gameManager->battleFsm() == nullptr) {
        return;
    }
    BattleFSM *fsm = gameManager->battleFsm();

    QJsonArray enemies;
    const QVector<Enemy *> encounter = fsm->enemies();
    for (int i = 0; i < encounter.size(); ++i) {
        Enemy *enemy = encounter.at(i);
        if (enemy == nullptr) {
            continue;
        }
        QJsonObject entry;
        entry.insert(QStringLiteral("index"), i);
        const EnemyIntentDef intent = enemy->peekNextIntent();
        entry.insert(QStringLiteral("intent"), intent.displayText());
        entry.insert(QStringLiteral("intentValue"), intent.displayValue(enemy->strength()));
        entry.insert(QStringLiteral("hp"), enemy->currentHp());
        enemies.append(entry);
    }

    Player *player = gameManager->player();
    QJsonObject payload;
    payload.insert(QStringLiteral("turn"), fsm->turnNumber());
    payload.insert(QStringLiteral("playerHp"), player != nullptr ? player->currentHp() : 0);
    payload.insert(QStringLiteral("playerBlock"), player != nullptr ? player->currentBlock() : 0);
    payload.insert(QStringLiteral("energy"), fsm->currentEnergy());
    payload.insert(QStringLiteral("enemies"), enemies);
    event(QStringLiteral("turn_start"), payload);
}

void QaProbe::handleCombatEnded(bool playerWon)
{
    if (!active() || m_window == nullptr || !m_battleActive) {
        return;
    }
    m_battleActive = false;

    GameManager *gameManager = m_window->qaGameManager();
    const Player *player = gameManager != nullptr ? gameManager->player() : nullptr;
    QJsonObject payload;
    payload.insert(QStringLiteral("won"), playerWon);
    payload.insert(QStringLiteral("turns"),
                   gameManager != nullptr && gameManager->battleFsm() != nullptr
                       ? gameManager->battleFsm()->turnNumber()
                       : 0);
    payload.insert(QStringLiteral("hpAfter"), player != nullptr ? player->currentHp() : 0);
    payload.insert(QStringLiteral("relics"),
                   player != nullptr ? QJsonArray::fromStringList(player->relicIds()) : QJsonArray());
    event(QStringLiteral("combat_end"), payload);
}

void QaProbe::handleShrinkTriggered(int newShrinkCount)
{
    if (!active()) {
        return;
    }

    QJsonObject payload;
    payload.insert(QStringLiteral("before"), m_lastShrinkCount);
    payload.insert(QStringLiteral("after"), newShrinkCount);
    payload.insert(QStringLiteral("damage"), m_pendingShrinkDamage);
    event(QStringLiteral("shrink"), payload);
    m_lastShrinkCount = newShrinkCount;
    m_pendingShrinkDamage = 0;
}

void QaProbe::handleDamageResolved(Actor *target, Actor *source, int amount, int hpBefore,
                                   int hpAfter, int blockBefore, int blockAfter, bool direct)
{
    if (!active()) {
        return;
    }

    QString src;
    if (qobject_cast<Enemy *>(source) != nullptr) {
        src = QStringLiteral("enemy");
    } else if (qobject_cast<Player *>(source) != nullptr) {
        src = QStringLiteral("card");
    } else {
        src = EventBus::instance().qaDamageSrc();
        if (src.isEmpty()) {
            src = direct ? QStringLiteral("power") : QStringLiteral("event");
        }
    }

    if (src == QStringLiteral("shrink")) {
        m_pendingShrinkDamage += amount;
    }

    QJsonObject payload;
    payload.insert(QStringLiteral("dst"), actorRef(target));
    payload.insert(QStringLiteral("amount"), amount);
    payload.insert(QStringLiteral("hpBefore"), hpBefore);
    payload.insert(QStringLiteral("hpAfter"), hpAfter);
    payload.insert(QStringLiteral("blockBefore"), blockBefore);
    payload.insert(QStringLiteral("blockAfter"), blockAfter);
    payload.insert(QStringLiteral("src"), src);
    payload.insert(QStringLiteral("direct"), direct);
    event(QStringLiteral("damage"), payload);
}

void QaProbe::handleHealResolved(Actor *target, int amount, int hpBefore, int hpAfter)
{
    if (!active()) {
        return;
    }

    QString src = EventBus::instance().qaHealSrc();
    if (src.isEmpty()) {
        src = QStringLiteral("other");
    }

    QJsonObject payload;
    payload.insert(QStringLiteral("dst"), actorRef(target));
    payload.insert(QStringLiteral("amount"), amount);
    payload.insert(QStringLiteral("hpBefore"), hpBefore);
    payload.insert(QStringLiteral("hpAfter"), hpAfter);
    payload.insert(QStringLiteral("src"), src);
    event(QStringLiteral("heal"), payload);
}

void QaProbe::handlePowerApplied(Actor *target, const QString &powerId, int value, int delta,
                                 int duration, bool stacked)
{
    if (!active()) {
        return;
    }

    QString source = EventBus::instance().qaPowerSrc();
    if (source.isEmpty()) {
        source = QStringLiteral("unknown");
    }

    QJsonObject payload;
    payload.insert(QStringLiteral("target"), actorRef(target));
    payload.insert(QStringLiteral("powerId"), powerId);
    payload.insert(QStringLiteral("value"), value);
    payload.insert(QStringLiteral("delta"), delta);
    payload.insert(QStringLiteral("duration"), duration);
    payload.insert(QStringLiteral("stacked"), stacked);
    payload.insert(QStringLiteral("source"), source);
    event(QStringLiteral("power_applied"), payload);
}

void QaProbe::handleRelicTriggered(const QString &relicId, const QString &trigger)
{
    if (!active()) {
        return;
    }
    QJsonObject payload;
    payload.insert(QStringLiteral("relicId"), relicId);
    payload.insert(QStringLiteral("trigger"), trigger);
    event(QStringLiteral("relic_trigger"), payload);
}

void QaProbe::handleRelicRemoved(const QString &relicId)
{
    if (!active()) {
        return;
    }
    QJsonObject payload;
    payload.insert(QStringLiteral("relicId"), relicId);
    event(QStringLiteral("relic_removed"), payload);
}
