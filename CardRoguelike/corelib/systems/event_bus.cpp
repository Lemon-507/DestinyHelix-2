#include "event_bus.h"



EventBus::EventBus(QObject *parent)

    : QObject(parent)

{

}



EventBus &EventBus::instance()

{

    static EventBus bus;

    return bus;

}



void EventBus::triggerShrinkTriggered(int newShrinkCount)

{

    emit shrinkTriggered(newShrinkCount);

}



void EventBus::triggerBattleStarted()

{

    emit battleStarted();

}



void EventBus::triggerPlayerTurnStarted()

{

    emit playerTurnStarted();

}



void EventBus::triggerPlayerTurnEnded()

{

    emit playerTurnEnded();

}



void EventBus::triggerCombatEnded(bool playerWon)

{

    emit combatEnded(playerWon);

}



void EventBus::triggerPlayerReceivedDamage(int damage, Actor *source, Actor *player)

{

    emit playerReceivedDamage(damage, source, player);

}



void EventBus::triggerPotionUsed()

{

    emit potionUsed();

}



void EventBus::triggerPlayerPlayedAttack(int attackCount)

{

    emit playerPlayedAttack(attackCount);

}



void EventBus::triggerFatalDamageReceived(Actor *victim)

{

    emit fatalDamageReceived(victim);

}

void EventBus::triggerDamageResolved(Actor *target, Actor *source, int amount, int hpBefore,
                                     int hpAfter, int blockBefore, int blockAfter, bool direct)

{

    emit damageResolved(target, source, amount, hpBefore, hpAfter, blockBefore, blockAfter, direct);

}

void EventBus::triggerHealResolved(Actor *target, int amount, int hpBefore, int hpAfter)

{

    emit healResolved(target, amount, hpBefore, hpAfter);

}

void EventBus::triggerPowerApplied(Actor *target, const QString &powerId, int value, int delta,
                                   int duration, bool stacked)

{

    emit powerApplied(target, powerId, value, delta, duration, stacked);

}

void EventBus::triggerRelicTriggered(const QString &relicId, const QString &trigger)

{

    emit relicTriggered(relicId, trigger);

}

void EventBus::triggerRelicRemoved(const QString &relicId)

{

    emit relicRemoved(relicId);

}

namespace {

QString s_qaDamageSrc;
QString s_qaHealSrc;
QString s_qaPowerSrc;

} // namespace

QString EventBus::qaDamageSrc()

{

    return s_qaDamageSrc;

}

void EventBus::setQaDamageSrc(const QString &source)

{

    s_qaDamageSrc = source;

}

QString EventBus::qaHealSrc()

{

    return s_qaHealSrc;

}

void EventBus::setQaHealSrc(const QString &source)

{

    s_qaHealSrc = source;

}

QString EventBus::qaPowerSrc()

{

    return s_qaPowerSrc;

}

void EventBus::setQaPowerSrc(const QString &source)

{

    s_qaPowerSrc = source;

}

void EventBus::clearQaHints()

{

    s_qaDamageSrc.clear();

    s_qaHealSrc.clear();

    s_qaPowerSrc.clear();

}


