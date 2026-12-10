#include "reward_viewmodel.h"

#include "battle/entities/player.h"
#include "game_manager.h"
#include "qa/qa_probe.h"
#include "utils/item_tooltips.h"

namespace {

QString rewardKindId(RewardOfferKind kind)
{
    switch (kind) {
    case RewardOfferKind::Gold:
        return QStringLiteral("gold");
    case RewardOfferKind::Potion:
        return QStringLiteral("potion");
    case RewardOfferKind::Card:
        return QStringLiteral("card");
    case RewardOfferKind::Relic:
        return QStringLiteral("relic");
    }
    return QStringLiteral("gold");
}

QString rewardTypeId(RewardViewModel::RewardType type)
{
    switch (type) {
    case RewardViewModel::RewardType::Gold:
        return QStringLiteral("gold");
    case RewardViewModel::RewardType::Potion:
        return QStringLiteral("potion");
    case RewardViewModel::RewardType::Card:
        return QStringLiteral("card");
    case RewardViewModel::RewardType::Relic:
        return QStringLiteral("relic");
    }
    return QStringLiteral("gold");
}

QJsonArray rewardOffersJson(const QVector<RewardViewModel::RewardOffer> &offers)
{
    QJsonArray array;
    for (int i = 0; i < offers.size(); ++i) {
        const RewardViewModel::RewardOffer &offer = offers.at(i);
        QJsonObject entry;
        entry.insert(QStringLiteral("index"), i);
        entry.insert(QStringLiteral("kind"), rewardTypeId(offer.type));
        entry.insert(QStringLiteral("name"), offer.buttonText);
        entry.insert(QStringLiteral("itemId"), offer.itemId);
        entry.insert(QStringLiteral("goldAmount"), offer.goldAmount);
        entry.insert(QStringLiteral("granted"), offer.granted);
        entry.insert(QStringLiteral("claimed"), offer.claimed);
        array.append(entry);
    }
    return array;
}

RewardViewModel::RewardType toRewardType(RewardOfferKind kind)
{
    switch (kind) {
    case RewardOfferKind::Potion:
        return RewardViewModel::RewardType::Potion;
    case RewardOfferKind::Card:
        return RewardViewModel::RewardType::Card;
    case RewardOfferKind::Relic:
        return RewardViewModel::RewardType::Relic;
    case RewardOfferKind::Gold:
    default:
        return RewardViewModel::RewardType::Gold;
    }
}

QString tooltipFor(const RewardOfferData &offer)
{
    switch (offer.kind) {
    case RewardOfferKind::Potion:
        return ItemTooltips::forPotion(offer.itemId);
    case RewardOfferKind::Card:
        return ItemTooltips::forCard(offer.itemId);
    case RewardOfferKind::Relic:
        return ItemTooltips::forRelic(offer.itemId);
    case RewardOfferKind::Gold:
    default:
        return {};
    }
}

} // namespace

RewardViewModel::RewardViewModel(GameManager *gameManager, QObject *parent)
    : QObject(parent)
    , m_gameManager(gameManager)
{
    if (m_gameManager != nullptr) {
        m_gameManager->rollRewards();
    }
    refreshFromGameManager();
    QaProbe::instance().onRewardRoll(rewardOffersJson(m_offers));
}

const QVector<RewardViewModel::RewardOffer> &RewardViewModel::offers() const
{
    return m_offers;
}

void RewardViewModel::refreshFromGameManager()
{
    m_offers.clear();
    if (m_gameManager == nullptr) {
        return;
    }

    for (const RewardOfferData &data : m_gameManager->rewardOffers()) {
        RewardOffer offer;
        offer.type = toRewardType(data.kind);
        offer.buttonText = data.displayName;
        offer.granted = data.granted;
        offer.claimed = data.claimed;
        offer.goldAmount = data.goldAmount;
        offer.itemId = data.itemId;
        if (data.granted && !data.itemId.isEmpty()) {
            offer.tooltip = tooltipFor(data);
        }
        m_offers.append(offer);
    }
    emit offersChanged();
}

bool RewardViewModel::claimReward(RewardType type)
{
    if (m_gameManager == nullptr) {
        return false;
    }

    const QVector<RewardOfferData> &offers = m_gameManager->rewardOffers();
    int offerIndex = -1;
    for (int i = 0; i < offers.size(); ++i) {
        if (toRewardType(offers.at(i).kind) == type) {
            offerIndex = i;
            break;
        }
    }
    if (offerIndex < 0) {
        return false;
    }

    const RewardOfferData claimedOffer = offers.at(offerIndex);
    if (!m_gameManager->claimReward(offerIndex)) {
        return false;
    }

    QaProbe &probe = QaProbe::instance();
    if (probe.active()) {
        const Player *player = m_gameManager->player();
        QJsonObject payload;
        payload.insert(QStringLiteral("index"), offerIndex);
        payload.insert(QStringLiteral("kind"), rewardKindId(claimedOffer.kind));
        payload.insert(QStringLiteral("itemId"), claimedOffer.itemId);
        payload.insert(QStringLiteral("goldAmount"), claimedOffer.goldAmount);
        payload.insert(QStringLiteral("goldAfter"), player != nullptr ? player->gold() : 0);
        probe.onRewardClaim(payload);
        if (claimedOffer.kind == RewardOfferKind::Relic && !claimedOffer.itemId.isEmpty()) {
            probe.onRelicAdded(claimedOffer.itemId, QStringLiteral("reward"));
        }
    }

    refreshFromGameManager();
    return true;
}
