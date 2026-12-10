#pragma once



#include <QtCore/QObject>

#include <QtCore/QString>



class Actor;



class EventBus : public QObject

{

    Q_OBJECT



public:

    static EventBus &instance();



    EventBus(const EventBus &) = delete;

    EventBus &operator=(const EventBus &) = delete;

    EventBus(EventBus &&) = delete;

    EventBus &operator=(EventBus &&) = delete;



    void triggerShrinkTriggered(int newShrinkCount);

    void triggerBattleStarted();

    void triggerPlayerTurnStarted();

    void triggerPlayerTurnEnded();

    void triggerCombatEnded(bool playerWon);

    void triggerPlayerReceivedDamage(int damage, Actor *source, Actor *player);

    void triggerPotionUsed();

    void triggerPlayerPlayedAttack(int attackCount);

    void triggerFatalDamageReceived(Actor *victim);

    void triggerDamageResolved(Actor *target, Actor *source, int amount, int hpBefore, int hpAfter,
                               int blockBefore, int blockAfter, bool direct);

    void triggerHealResolved(Actor *target, int amount, int hpBefore, int hpAfter);

    void triggerPowerApplied(Actor *target, const QString &powerId, int value, int delta,
                             int duration, bool stacked);

    void triggerRelicTriggered(const QString &relicId, const QString &trigger);

    void triggerRelicRemoved(const QString &relicId);

    // QA-only context hints. They let the probe attribute generic Actor events to
    // their game-level cause (shrink/event/relic:...). Empty by default: the hints
    // are always cleared again right after the call that set them, and nothing in
    // the game reads them, so behaviour with --qa-dir absent is unchanged.
    static QString qaDamageSrc();
    static void setQaDamageSrc(const QString &source);
    static QString qaHealSrc();
    static void setQaHealSrc(const QString &source);
    static QString qaPowerSrc();
    static void setQaPowerSrc(const QString &source);
    static void clearQaHints();



signals:

    void battleStarted();

    void playerTurnStarted();

    void playerTurnEnded();

    void combatEnded(bool playerWon);

    void shrinkTriggered(int newShrinkCount);

    void playerReceivedDamage(int damage, Actor *source, Actor *player);

    void potionUsed();

    void playerPlayedAttack(int attackCount);

    void fatalDamageReceived(Actor *victim);

    void damageResolved(Actor *target, Actor *source, int amount, int hpBefore, int hpAfter,
                        int blockBefore, int blockAfter, bool direct);

    void healResolved(Actor *target, int amount, int hpBefore, int hpAfter);

    void powerApplied(Actor *target, const QString &powerId, int value, int delta, int duration,
                      bool stacked);

    void relicTriggered(const QString &relicId, const QString &trigger);

    void relicRemoved(const QString &relicId);



private:

    explicit EventBus(QObject *parent = nullptr);

};


