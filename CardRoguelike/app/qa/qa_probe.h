#pragma once

#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QStringList>

class Actor;
class MainWindow;
class QTimer;
struct EventData;

// QA probe configuration parsed from the command line (see
// _dh2-qa/docs/02-QA接口规格-v0.1.md §1).  When `enabled` is false the probe
// must have zero side effects (spec R11): no timers, no EventBus connections,
// no files, no changed game flow.
struct QaConfig {
    bool enabled = false;
    QString dir;
    int seed = -1;          // -1 => keep the game's own random seed
    QStringList grants;     // --qa-grant=vajra,anchor  (GM pre-condition)
    QStringList potions;    // --qa-potion=fire_potion (GM pre-condition, v0.2 §10)
    QStringList deck;       // --qa-deck=strike:1,defend (GM pre-condition, v0.2 §10)
    int hp = -1;            // -1 => untouched                (GM pre-condition)
};

// Singleton that owns the QA output directory and the event stream.
class QaProbe : public QObject
{
    Q_OBJECT

public:
    static QaProbe &instance();

    static QaConfig parseArgs(int argc, char *argv[]);
    static QaConfig parseArguments(const QStringList &arguments);

    void initialize(const QaConfig &config, int argc, char *argv[]);
    bool active() const;
    const QaConfig &config() const;
    qint64 elapsedMs() const;

    void attach(MainWindow *window);
    MainWindow *window() const;

    // Called from main() once the main window has been shown.
    void markReady();
    void shutdown(const QString &reason);

    // --- events -----------------------------------------------------------
    void event(const QString &name, const QJsonObject &payload = QJsonObject());
    void onPageChanged(const QString &page);
    void onNewGame(const QString &character, int seed);
    void onRelicAdded(const QString &relicId, const QString &source);
    void onMapMove(int fromX, int fromY, int toX, int toY, const QString &nodeType,
                   int stepsBefore, int stepsAfter, int shrinkBefore, int shrinkAfter);
    void onCardPlay(const QString &cardId, int handIndex, int targetEnemyIndex, int cost,
                    int energyAfter);
    void onPotionUse(const QString &potionId, const QString &context, int targetEnemyIndex);
    void onRewardRoll(const QJsonArray &offers);
    void onRewardClaim(const QJsonObject &payload);
    void onShopRoll(const QJsonArray &offers);
    void onShopPurchase(const QJsonObject &payload);
    void onEventTrigger(const EventData &eventData);
    void onEventChoice(int optionIndex, const QString &effects, const QStringList &newRelics);
    void onCampfireAction(const QString &action, int amount, const QString &cardId);
    void onSettlement(bool victory, int steps, int gold, int hp);

    // --- snapshots (built by MainWindow, written here) --------------------
    void writeState(const QJsonObject &state);
    void writeUi(const QJsonObject &ui);

signals:
    void tick();

private:
    explicit QaProbe(QObject *parent = nullptr);
    ~QaProbe() override;

    void writeMeta(int argc, char *argv[]);
    void writeAtomic(const QString &fileName, const QJsonObject &object);
    // Atomic snapshot writer with retry; keeps the previous readable snapshot if
    // every attempt fails and reports a probe_io_error event (E4 robustness).
    void writeSnapshot(const QString &fileName, const QJsonObject &object);
    void appendEventLine(const QJsonObject &event);
    void connectEventBus();
    void writeReady();

    void handleBattleStarted();
    void handlePlayerTurnStarted();
    void handlePlayerPlayedAttack(int attackCount);
    void handleCombatEnded(bool playerWon);
    void handleShrinkTriggered(int newShrinkCount);
    void handleDamageResolved(Actor *target, Actor *source, int amount, int hpBefore, int hpAfter,
                              int blockBefore, int blockAfter, bool direct);
    void handleHealResolved(Actor *target, int amount, int hpBefore, int hpAfter);
    void handlePowerApplied(Actor *target, const QString &powerId, int value, int delta,
                            int duration, bool stacked);
    void handleRelicTriggered(const QString &relicId, const QString &trigger);
    void handleRelicRemoved(const QString &relicId);

    QString actorRef(Actor *actor) const;
    int enemyIndexFor(const Actor *actor) const;
    int nodeTypeAtPlayer() const;
    void flushEvents();

    QaConfig m_config;
    QElapsedTimer m_clock;
    bool m_initialized = false;
    bool m_stopped = false;
    bool m_readyWritten = false;
    qint64 m_startEpochMs = 0;
    MainWindow *m_window = nullptr;
    QTimer *m_timer = nullptr;
    class QFile *m_eventsFile = nullptr;
    QString m_page;
    int m_lastShrinkCount = 0;
    int m_pendingShrinkDamage = 0;
    bool m_battleActive = false;
    int m_tickCount = 0;
    qint64 m_lastIoErrorMs = -1000000;
};
