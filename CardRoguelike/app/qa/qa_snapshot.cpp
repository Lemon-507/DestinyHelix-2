#include "views/main_window.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QPoint>
#include <QtCore/QSize>
#include <QtCore/QVariant>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QGraphicsView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QWidget>

#include "battle/data/card_database.h"
#include "battle/entities/actor.h"
#include "battle/entities/card.h"
#include "battle/entities/enemy.h"
#include "battle/entities/player.h"
#include "battle/logic/battlefsm.h"
#include "battle/logic/relic_manager.h"
#include "events/event_database.h"
#include "game_manager.h"
#include "map/map_manager.h"
#include "map/node_type.h"
#include "potions/potion_database.h"
#include "qa/qa_probe.h"
#include "viewmodels/battle_viewmodel.h"
#include "viewmodels/campfire_viewmodel.h"
#include "viewmodels/card_collection_viewmodel.h"
#include "viewmodels/event_viewmodel.h"
#include "viewmodels/map_viewmodel.h"
#include "viewmodels/reward_viewmodel.h"
#include "viewmodels/shop_viewmodel.h"
#include "views/battle_view.h"
#include "views/campfire_view.h"
#include "views/card_collection_view.h"
#include "views/death_view.h"
#include "views/event_view.h"
#include "views/map_cell_item.h"
#include "views/map_view.h"
#include "views/reward_view.h"
#include "views/shop_view.h"
#include "widgets/card_widget.h"
#include "widgets/relic_bar_widget.h"

namespace {

QString nodeTypeName(NodeType type)
{
    switch (type) {
    case NodeType::Boss:
        return QStringLiteral("boss");
    case NodeType::Shop:
        return QStringLiteral("shop");
    case NodeType::Campfire:
        return QStringLiteral("campfire");
    case NodeType::Elite:
        return QStringLiteral("elite");
    case NodeType::NormalEnemy:
        return QStringLiteral("normal");
    case NodeType::Event:
        return QStringLiteral("event");
    case NodeType::Empty:
        return QStringLiteral("empty");
    }
    return QStringLiteral("empty");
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

QJsonObject globalRect(const QWidget *widget)
{
    QJsonObject rect;
    if (widget == nullptr) {
        return rect;
    }
    const QPoint topLeft = widget->mapToGlobal(QPoint(0, 0));
    const QSize size = widget->size();
    rect.insert(QStringLiteral("x"), topLeft.x());
    rect.insert(QStringLiteral("y"), topLeft.y());
    rect.insert(QStringLiteral("w"), size.width());
    rect.insert(QStringLiteral("h"), size.height());
    rect.insert(QStringLiteral("cx"), topLeft.x() + size.width() / 2);
    rect.insert(QStringLiteral("cy"), topLeft.y() + size.height() / 2);
    return rect;
}

QJsonObject widgetEntry(QWidget *widget)
{
    QJsonObject entry;
    if (widget == nullptr) {
        return entry;
    }

    QString kind = QStringLiteral("other");
    QString text;
    if (auto *button = qobject_cast<QAbstractButton *>(widget)) {
        kind = QStringLiteral("button");
        text = button->text();
    } else if (auto *label = qobject_cast<QLabel *>(widget)) {
        kind = QStringLiteral("label");
        text = label->text();
    }

    QString cardId = widget->property("cardId").toString();
    int handIndex = -1;
    if (auto *cardWidget = qobject_cast<CardWidget *>(widget)) {
        kind = QStringLiteral("card");
        cardId = cardWidget->cardId();
        handIndex = cardWidget->handIndex();
        if (text.isEmpty()) {
            text = cardWidget->toolTip();
        }
    }

    entry.insert(QStringLiteral("kind"), kind);
    entry.insert(QStringLiteral("class"), QString::fromLatin1(widget->metaObject()->className()));
    entry.insert(QStringLiteral("name"), widget->objectName());
    entry.insert(QStringLiteral("text"), text);
    const QJsonObject rect = globalRect(widget);
    for (auto it = rect.constBegin(); it != rect.constEnd(); ++it) {
        entry.insert(it.key(), it.value());
    }
    entry.insert(QStringLiteral("visible"), widget->isVisible());
    entry.insert(QStringLiteral("enabled"), widget->isEnabled());
    entry.insert(QStringLiteral("cardId"),
                 cardId.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(cardId));
    entry.insert(QStringLiteral("handIndex"), handIndex);
    const QVariant deckIndex = widget->property("deckIndex");
    if (deckIndex.isValid() && deckIndex.canConvert<int>()) {
        entry.insert(QStringLiteral("deckIndex"), deckIndex.toInt());
    }
    return entry;
}

void collectWidgets(QWidget *root, QJsonArray &out)
{
    if (root == nullptr || !root->isVisible()) {
        return;
    }
    const QList<QWidget *> children = root->findChildren<QWidget *>();
    for (QWidget *child : children) {
        if (child == nullptr || !child->isVisible()) {
            continue;
        }
        out.append(widgetEntry(child));
    }
}

QJsonObject statePlayerJson(const Player *player, const BattleFSM *fsm, bool battlePage)
{
    QJsonObject playerJson;
    if (player == nullptr) {
        return playerJson;
    }

    playerJson.insert(QStringLiteral("hp"), player->currentHp());
    playerJson.insert(QStringLiteral("maxHp"), player->maxHp());
    playerJson.insert(QStringLiteral("gold"), player->gold());
    playerJson.insert(QStringLiteral("block"), player->currentBlock());
    playerJson.insert(QStringLiteral("energy"),
                      battlePage && fsm != nullptr ? QJsonValue(fsm->currentEnergy())
                                                   : QJsonValue(QJsonValue::Null));
    playerJson.insert(QStringLiteral("maxEnergy"),
                      battlePage && fsm != nullptr ? QJsonValue(fsm->maxEnergy())
                                                   : QJsonValue(QJsonValue::Null));
    playerJson.insert(QStringLiteral("relics"),
                      QJsonArray::fromStringList(player->relicIds()));

    QJsonArray potions;
    PotionDatabase::instance().load();
    int slot = 0;
    const QHash<QString, int> counts = player->potionCounts();
    for (auto it = counts.constBegin(); it != counts.constEnd(); ++it) {
        if (it.value() <= 0) {
            continue;
        }
        const PotionData potion = PotionDatabase::instance().getPotion(it.key());
        QJsonObject potionJson;
        potionJson.insert(QStringLiteral("id"), it.key());
        potionJson.insert(QStringLiteral("name"),
                          potion.name.isEmpty() ? it.key() : potion.name);
        potionJson.insert(QStringLiteral("slot"), slot);
        potionJson.insert(QStringLiteral("count"), it.value());
        potions.append(potionJson);
        ++slot;
    }
    playerJson.insert(QStringLiteral("potions"), potions);

    QJsonArray deck;
    for (const Card &card : player->deck()) {
        QJsonObject cardJson;
        cardJson.insert(QStringLiteral("id"), card.id());
        cardJson.insert(QStringLiteral("upgraded"), card.isUpgraded());
        deck.append(cardJson);
    }
    playerJson.insert(QStringLiteral("deck"), deck);

    QJsonArray buffs;
    const QVector<QPair<QString, int>> entries = player->buffEntries();
    for (const QPair<QString, int> &entry : entries) {
        QJsonObject buff;
        buff.insert(QStringLiteral("id"), entry.first);
        buff.insert(QStringLiteral("value"), entry.second);
        buffs.append(buff);
    }
    playerJson.insert(QStringLiteral("buffs"), buffs);
    return playerJson;
}

QJsonObject stateEnemyJson(const Enemy *enemy, int index)
{
    QJsonObject entry;
    entry.insert(QStringLiteral("index"), index);
    entry.insert(QStringLiteral("id"), enemy->enemyId());
    entry.insert(QStringLiteral("name"),
                 enemy->data() != nullptr ? enemy->data()->name : enemy->enemyId());
    entry.insert(QStringLiteral("hp"), enemy->currentHp());
    entry.insert(QStringLiteral("maxHp"), enemy->maxHp());
    entry.insert(QStringLiteral("block"), enemy->currentBlock());
    QJsonArray buffs;
    const QVector<QPair<QString, int>> buffEntries = enemy->buffEntries();
    for (const QPair<QString, int> &buffEntry : buffEntries) {
        QJsonObject buff;
        buff.insert(QStringLiteral("id"), buffEntry.first);
        buff.insert(QStringLiteral("value"), buffEntry.second);
        buffs.append(buff);
    }
    entry.insert(QStringLiteral("buffs"), buffs);
    if (enemy->currentHp() > 0) {
        Enemy *mutableEnemy = const_cast<Enemy *>(enemy);
        const EnemyIntentDef intent = mutableEnemy->peekNextIntent();
        entry.insert(QStringLiteral("intent"), intent.displayText());
        entry.insert(QStringLiteral("intentValue"), intent.displayValue(enemy->strength()));
    } else {
        entry.insert(QStringLiteral("intent"), QString());
        entry.insert(QStringLiteral("intentValue"), 0);
    }
    return entry;
}

QString rewardKindName(RewardViewModel::RewardType type)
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

QString shopKindName(ShopViewModel::ItemType type)
{
    switch (type) {
    case ShopViewModel::ItemType::Card:
        return QStringLiteral("card");
    case ShopViewModel::ItemType::Relic:
        return QStringLiteral("relic");
    case ShopViewModel::ItemType::Potion:
        return QStringLiteral("potion");
    }
    return QStringLiteral("card");
}

} // namespace

GameManager *MainWindow::qaGameManager() const
{
    return m_gameManager;
}

QString MainWindow::qaPageName() const
{
    static const char *kNames[] = {"menu",    "map",  "battle", "settlement", "reward",
                                   "death",   "event", "shop",  "campfire",   "card_collection"};
    if (m_stack == nullptr) {
        return QStringLiteral("menu");
    }
    const int index = m_stack->currentIndex();
    if (index < 0 || index >= 10) {
        return QStringLiteral("menu");
    }
    return QString::fromLatin1(kNames[index]);
}

QJsonObject MainWindow::qaBuildState() const
{
    const QaProbe &probe = QaProbe::instance();
    const QString page = qaPageName();

    QJsonObject state;
    state.insert(QStringLiteral("ts"), static_cast<double>(probe.elapsedMs()));
    state.insert(QStringLiteral("page"), page);

    QJsonObject window;
    if (m_stack != nullptr) {
        const QPoint origin = m_stack->mapToGlobal(QPoint(0, 0));
        window.insert(QStringLiteral("x"), origin.x());
        window.insert(QStringLiteral("y"), origin.y());
        window.insert(QStringLiteral("w"), m_stack->width());
        window.insert(QStringLiteral("h"), m_stack->height());
        window.insert(QStringLiteral("dpr"), devicePixelRatioF());
    }
    state.insert(QStringLiteral("window"), window);

    Player *player = m_gameManager != nullptr ? m_gameManager->player() : nullptr;
    MapManager *mapManager = m_gameManager != nullptr ? m_gameManager->mapManager() : nullptr;
    BattleFSM *fsm = m_gameManager != nullptr ? m_gameManager->battleFsm() : nullptr;
    const bool battlePage = page == QStringLiteral("battle") && m_battleViewModel != nullptr;

    QJsonObject runJson;
    runJson.insert(QStringLiteral("started"), player != nullptr);
    runJson.insert(QStringLiteral("seed"),
                   mapManager != nullptr ? QJsonValue(mapManager->mapSeed())
                                         : QJsonValue(QJsonValue::Null));
    runJson.insert(QStringLiteral("character"),
                   m_gameManager != nullptr ? QJsonValue(m_gameManager->characterId())
                                            : QJsonValue(QJsonValue::Null));
    runJson.insert(QStringLiteral("steps"), mapManager != nullptr ? mapManager->totalSteps() : 0);
    runJson.insert(QStringLiteral("shrink"),
                   mapManager != nullptr ? mapManager->currentShrinkCount() : 0);
    runJson.insert(QStringLiteral("nextShrink"),
                   mapManager != nullptr ? mapManager->nextShrinkStep() : 0);
    runJson.insert(QStringLiteral("normalCleared"),
                   m_gameManager != nullptr ? m_gameManager->normalNodesCleared() : 0);
    runJson.insert(QStringLiteral("bossId"),
                   m_gameManager != nullptr ? QJsonValue(m_gameManager->bossEnemyId())
                                            : QJsonValue(QJsonValue::Null));
    QJsonObject gm;
    gm.insert(QStringLiteral("grants"), QJsonArray::fromStringList(probe.config().grants));
    gm.insert(QStringLiteral("potions"), QJsonArray::fromStringList(probe.config().potions));
    gm.insert(QStringLiteral("deck"), QJsonArray::fromStringList(probe.config().deck));
    gm.insert(QStringLiteral("hp"), probe.config().hp);
    runJson.insert(QStringLiteral("gm"), gm);
    state.insert(QStringLiteral("run"), runJson);

    if (player == nullptr) {
        state.insert(QStringLiteral("player"), QJsonValue(QJsonValue::Null));
    } else {
        state.insert(QStringLiteral("player"), statePlayerJson(player, fsm, battlePage));
    }

    if (player == nullptr || mapManager == nullptr || mapManager->playerX() < 0
        || mapManager->playerY() < 0) {
        state.insert(QStringLiteral("map"), QJsonValue(QJsonValue::Null));
    } else {
        const int playerX = mapManager->playerX();
        const int playerY = mapManager->playerY();
        QJsonObject mapJson;
        mapJson.insert(QStringLiteral("x"), playerX);
        mapJson.insert(QStringLiteral("y"), playerY);
        mapJson.insert(QStringLiteral("inShrinkZone"),
                       m_mapViewModel != nullptr && m_mapViewModel->isInShrinkZone(playerX, playerY));
        QJsonArray cells;
        for (int y = 0; y < 11; ++y) {
            for (int x = 0; x < 11; ++x) {
                const MapNode node = mapManager->nodeAt(x, y);
                QJsonObject cell;
                cell.insert(QStringLiteral("x"), x);
                cell.insert(QStringLiteral("y"), y);
                cell.insert(QStringLiteral("type"), nodeTypeName(node.type));
                cell.insert(QStringLiteral("explored"), node.explored);
                cell.insert(QStringLiteral("enemyId"), node.enemyId);
                cell.insert(QStringLiteral("isPlayer"), x == playerX && y == playerY);
                cell.insert(QStringLiteral("isStart"),
                            m_mapViewModel != nullptr && m_mapViewModel->isStartNode(x, y));
                cell.insert(QStringLiteral("inShrinkZone"),
                            m_mapViewModel != nullptr && m_mapViewModel->isInShrinkZone(x, y));
                cells.append(cell);
            }
        }
        mapJson.insert(QStringLiteral("cells"), cells);
        state.insert(QStringLiteral("map"), mapJson);
    }

    if (!battlePage || fsm == nullptr) {
        state.insert(QStringLiteral("battle"), QJsonValue(QJsonValue::Null));
    } else {
        QJsonObject battleJson;
        battleJson.insert(QStringLiteral("active"),
                          fsm->battleState() != BattleState::Idle
                              && fsm->battleState() != BattleState::Ended);
        QString nodeType = QStringLiteral("other");
        if (mapManager != nullptr && mapManager->playerX() >= 0 && mapManager->playerY() >= 0) {
            nodeType =
                combatNodeTypeName(mapManager->nodeType(mapManager->playerX(), mapManager->playerY()));
        }
        battleJson.insert(QStringLiteral("nodeType"), nodeType);
        battleJson.insert(QStringLiteral("turn"), fsm->turnNumber());
        battleJson.insert(QStringLiteral("shrinkCountInCombat"), fsm->shrinkCount());
        QJsonArray enemies;
        const QVector<Enemy *> encounter = fsm->enemies();
        for (int i = 0; i < encounter.size(); ++i) {
            if (encounter.at(i) != nullptr) {
                enemies.append(stateEnemyJson(encounter.at(i), i));
            }
        }
        battleJson.insert(QStringLiteral("enemies"), enemies);

        QJsonArray hand;
        const QVector<Card> cards = fsm->hand();
        for (int i = 0; i < cards.size(); ++i) {
            const Card &card = cards.at(i);
            QJsonObject entry;
            entry.insert(QStringLiteral("index"), i);
            entry.insert(QStringLiteral("id"), card.id());
            entry.insert(QStringLiteral("cost"), card.cost());
            entry.insert(QStringLiteral("affordable"),
                         card.isPlayable() && card.cost() <= fsm->currentEnergy());
            QString targetType = QStringLiteral("enemy");
            if (card.data().target == TargetType::Self) {
                targetType = QStringLiteral("self");
            } else if (card.data().target == TargetType::AllEnemies) {
                targetType = QStringLiteral("allEnemies");
            }
            entry.insert(QStringLiteral("targetType"), targetType);
            hand.append(entry);
        }
        battleJson.insert(QStringLiteral("hand"), hand);
        battleJson.insert(QStringLiteral("drawPile"), fsm->drawPileCount());
        battleJson.insert(QStringLiteral("discardPile"), fsm->discardPileCount());
        battleJson.insert(QStringLiteral("exhaustPile"), fsm->exhaustPileCount());

        QJsonObject relicState;
        RelicManager *relicManager =
            m_gameManager != nullptr ? m_gameManager->relicManager() : nullptr;
        relicState.insert(QStringLiteral("penNibAttacks"),
                          relicManager != nullptr ? relicManager->penNibAttackCount() : 0);
        relicState.insert(QStringLiteral("penNibDoubleReady"),
                          player != nullptr && player->penNibDoubleReady());
        battleJson.insert(QStringLiteral("relicState"), relicState);
        state.insert(QStringLiteral("battle"), battleJson);
    }

    if (page == QStringLiteral("reward") && m_rewardViewModel != nullptr) {
        QJsonObject rewardJson;
        QJsonArray offers;
        const QVector<RewardViewModel::RewardOffer> &rewardOffers = m_rewardViewModel->offers();
        for (int i = 0; i < rewardOffers.size(); ++i) {
            const RewardViewModel::RewardOffer &offer = rewardOffers.at(i);
            QJsonObject entry;
            entry.insert(QStringLiteral("index"), i);
            entry.insert(QStringLiteral("kind"), rewardKindName(offer.type));
            entry.insert(QStringLiteral("name"), offer.buttonText);
            entry.insert(QStringLiteral("itemId"), offer.itemId);
            entry.insert(QStringLiteral("goldAmount"), offer.goldAmount);
            entry.insert(QStringLiteral("claimed"), offer.claimed);
            entry.insert(QStringLiteral("granted"), offer.granted);
            offers.append(entry);
        }
        rewardJson.insert(QStringLiteral("offers"), offers);
        state.insert(QStringLiteral("reward"), rewardJson);
    } else {
        state.insert(QStringLiteral("reward"), QJsonValue(QJsonValue::Null));
    }

    if (page == QStringLiteral("shop") && m_shopViewModel != nullptr) {
        QJsonObject shopJson;
        QJsonArray offers;
        const auto appendSlots = [&offers](const QVector<ShopViewModel::ShopSlot> &slotList,
                                           const QString &kind) {
            for (int i = 0; i < slotList.size(); ++i) {
                const ShopViewModel::ShopSlot &slot = slotList.at(i);
                QJsonObject entry;
                entry.insert(QStringLiteral("kind"), kind);
                entry.insert(QStringLiteral("index"), i);
                entry.insert(QStringLiteral("itemId"), slot.itemId);
                entry.insert(QStringLiteral("name"), slot.displayName);
                entry.insert(QStringLiteral("price"), slot.price);
                entry.insert(QStringLiteral("sold"), slot.sold);
                offers.append(entry);
            }
        };
        appendSlots(m_shopViewModel->cardSlots(), QStringLiteral("card"));
        appendSlots(m_shopViewModel->relicSlots(), QStringLiteral("relic"));
        appendSlots(m_shopViewModel->potionSlots(), QStringLiteral("potion"));
        shopJson.insert(QStringLiteral("offers"), offers);
        QJsonObject deleteCard;
        deleteCard.insert(QStringLiteral("price"), m_shopViewModel->cardDeletionPrice());
        deleteCard.insert(QStringLiteral("available"), m_shopViewModel->canDeleteCard());
        deleteCard.insert(QStringLiteral("usedThisVisit"), m_shopViewModel->hasDeletedThisVisit());
        shopJson.insert(QStringLiteral("deleteCard"), deleteCard);
        state.insert(QStringLiteral("shop"), shopJson);
    } else {
        state.insert(QStringLiteral("shop"), QJsonValue(QJsonValue::Null));
    }

    if (page == QStringLiteral("event") && m_eventViewModel != nullptr) {
        const EventData &eventData = m_eventViewModel->eventData();
        QJsonObject eventJson;
        eventJson.insert(QStringLiteral("id"), eventData.id);
        eventJson.insert(QStringLiteral("title"), eventData.name);
        QJsonArray options;
        for (int i = 0; i < eventData.options.size(); ++i) {
            QJsonObject option;
            option.insert(QStringLiteral("index"), i);
            option.insert(QStringLiteral("text"), eventData.options.at(i).text);
            option.insert(QStringLiteral("available"), m_eventViewModel->isOptionAvailable(i));
            options.append(option);
        }
        eventJson.insert(QStringLiteral("options"), options);
        eventJson.insert(QStringLiteral("optionSelected"), m_eventViewModel->optionSelected());
        eventJson.insert(QStringLiteral("finished"), m_eventViewModel->optionSelected());
        eventJson.insert(QStringLiteral("pendingCardSelection"),
                         m_eventViewModel->hasPendingCardSelection());
        state.insert(QStringLiteral("event"), eventJson);
    } else {
        state.insert(QStringLiteral("event"), QJsonValue(QJsonValue::Null));
    }

    if (page == QStringLiteral("campfire") && m_campfireViewModel != nullptr && player != nullptr) {
        QJsonObject campfireJson;
        campfireJson.insert(QStringLiteral("healAmount"), (player->maxHp() * 30) / 100);
        campfireJson.insert(QStringLiteral("canHeal"), player->currentHp() < player->maxHp());
        campfireJson.insert(QStringLiteral("canUpgrade"), m_campfireViewModel->canUpgrade());
        state.insert(QStringLiteral("campfire"), campfireJson);
    } else {
        state.insert(QStringLiteral("campfire"), QJsonValue(QJsonValue::Null));
    }

    return state;
}

QJsonObject MainWindow::qaBuildUi() const
{
    const QaProbe &probe = QaProbe::instance();
    const QString page = qaPageName();

    QJsonObject ui;
    ui.insert(QStringLiteral("ts"), static_cast<double>(probe.elapsedMs()));
    ui.insert(QStringLiteral("page"), page);

    QJsonObject window;
    if (m_stack != nullptr) {
        const QPoint origin = m_stack->mapToGlobal(QPoint(0, 0));
        window.insert(QStringLiteral("x"), origin.x());
        window.insert(QStringLiteral("y"), origin.y());
        window.insert(QStringLiteral("w"), m_stack->width());
        window.insert(QStringLiteral("h"), m_stack->height());
    }
    ui.insert(QStringLiteral("window"), window);

    QJsonArray widgets;
    if (m_stack != nullptr) {
        collectWidgets(m_stack->currentWidget(), widgets);
    }
    if (m_statusBar != nullptr && m_statusBar->isVisible()) {
        collectWidgets(m_statusBar, widgets);
    }
    if (m_relicBar != nullptr && m_relicBar->isVisible()) {
        collectWidgets(m_relicBar, widgets);
    }
    ui.insert(QStringLiteral("widgets"), widgets);

    if (page == QStringLiteral("menu")) {
        QJsonObject menu;
        menu.insert(QStringLiteral("newGame"), globalRect(m_newGameButton));
        ui.insert(QStringLiteral("menu"), menu);
    }

    if (page == QStringLiteral("map") && m_mapView != nullptr && m_mapViewModel != nullptr) {
        QJsonArray mapCells;
        MapManager *mapManager = m_gameManager != nullptr ? m_gameManager->mapManager() : nullptr;
        const int playerX = m_mapViewModel->playerX();
        const int playerY = m_mapViewModel->playerY();
        for (int y = 0; y < 11 && y < m_mapView->m_cells.size(); ++y) {
            for (int x = 0; x < 11 && x < m_mapView->m_cells.at(y).size(); ++x) {
                MapCellItem *cell = m_mapView->m_cells.at(y).at(x);
                if (cell == nullptr || m_mapView->m_graphicsView == nullptr) {
                    continue;
                }
                const QPointF sceneCenter = cell->scenePos() + cell->boundingRect().center();
                const QPoint viewportPoint = m_mapView->m_graphicsView->mapFromScene(sceneCenter);
                const QPoint globalPoint =
                    m_mapView->m_graphicsView->viewport()->mapToGlobal(viewportPoint);

                QJsonObject entry;
                entry.insert(QStringLiteral("x"), x);
                entry.insert(QStringLiteral("y"), y);
                entry.insert(QStringLiteral("cx"), globalPoint.x());
                entry.insert(QStringLiteral("cy"), globalPoint.y());
                entry.insert(QStringLiteral("w"),
                             static_cast<int>(cell->boundingRect().width()));
                entry.insert(QStringLiteral("h"),
                             static_cast<int>(cell->boundingRect().height()));
                if (mapManager != nullptr) {
                    const MapNode node = mapManager->nodeAt(x, y);
                    entry.insert(QStringLiteral("type"), nodeTypeName(node.type));
                    entry.insert(QStringLiteral("explored"), node.explored);
                    entry.insert(QStringLiteral("enemyId"), node.enemyId);
                } else {
                    entry.insert(QStringLiteral("type"), QStringLiteral("empty"));
                    entry.insert(QStringLiteral("explored"), false);
                    entry.insert(QStringLiteral("enemyId"), QString());
                }
                entry.insert(QStringLiteral("isPlayer"), x == playerX && y == playerY);
                entry.insert(QStringLiteral("isStart"), m_mapViewModel->isStartNode(x, y));
                bool clickable = false;
                if (playerX < 0 || playerY < 0) {
                    clickable = m_mapViewModel->isStartNode(x, y);
                } else {
                    clickable = m_mapViewModel->canMoveTo(x, y);
                }
                entry.insert(QStringLiteral("clickable"), clickable);
                mapCells.append(entry);
            }
        }
        ui.insert(QStringLiteral("mapCells"), mapCells);
    }

    if (page == QStringLiteral("battle") && m_battleView != nullptr) {
        QJsonObject battle;

        QJsonArray hand;
        for (int i = 0; i < m_battleView->m_cardSlots.size(); ++i) {
            CardWidget *cardWidget = m_battleView->m_cardSlots.at(i);
            if (cardWidget == nullptr || !cardWidget->isVisible() || cardWidget->cardId().isEmpty()) {
                continue;
            }
            QJsonObject entry = globalRect(cardWidget);
            entry.insert(QStringLiteral("handIndex"), cardWidget->handIndex());
            entry.insert(QStringLiteral("cardId"), cardWidget->cardId());
            bool affordable = false;
            BattleFSM *fsm = m_gameManager != nullptr ? m_gameManager->battleFsm() : nullptr;
            if (fsm != nullptr) {
                const QVector<Card> cards = fsm->hand();
                const int handIndex = cardWidget->handIndex();
                if (handIndex >= 0 && handIndex < cards.size()) {
                    affordable = cards.at(handIndex).isPlayable()
                                 && cards.at(handIndex).cost() <= fsm->currentEnergy();
                }
            }
            entry.insert(QStringLiteral("affordable"), affordable);
            hand.append(entry);
        }
        battle.insert(QStringLiteral("hand"), hand);

        QJsonArray enemyTargets;
        QVector<Enemy *> encounter;
        BattleFSM *battleFsm = m_gameManager != nullptr ? m_gameManager->battleFsm() : nullptr;
        if (battleFsm != nullptr) {
            encounter = battleFsm->enemies();
        } else if (m_gameManager != nullptr) {
            encounter = m_gameManager->currentEncounterEnemies();
        }
        for (int i = 0; i < m_battleView->m_enemyGroups.size(); ++i) {
            QLabel *art = m_battleView->m_enemyGroups.at(i).artPlaceholder;
            if (art == nullptr || !art->isVisible()) {
                continue;
            }
            QJsonObject entry = globalRect(art);
            entry.insert(QStringLiteral("index"), i);
            bool alive = false;
            QString id;
            if (i < encounter.size() && encounter.at(i) != nullptr) {
                alive = encounter.at(i)->currentHp() > 0;
                id = encounter.at(i)->enemyId();
            }
            entry.insert(QStringLiteral("alive"), alive);
            entry.insert(QStringLiteral("id"), id);
            enemyTargets.append(entry);
        }
        battle.insert(QStringLiteral("enemyTargets"), enemyTargets);

        battle.insert(QStringLiteral("endTurn"), globalRect(m_battleView->m_endTurnButton));

        QJsonArray potionSlots;
        if (m_battleViewModel != nullptr) {
            for (int i = 0; i < 3; ++i) {
                if (m_potionSlots[i] == nullptr || m_potionSlotIds[i].isEmpty()
                    || !m_potionSlots[i]->isVisible()) {
                    continue;
                }
                QJsonObject entry = globalRect(m_potionSlots[i]);
                entry.insert(QStringLiteral("index"), i);
                entry.insert(QStringLiteral("potionId"), m_potionSlotIds[i]);
                entry.insert(QStringLiteral("usable"),
                             m_battleViewModel->canUsePotion(m_potionSlotIds[i]));
                potionSlots.append(entry);
            }
        }
        battle.insert(QStringLiteral("potionSlots"), potionSlots);

        QJsonObject playerArea;
        if (m_battleView->m_portraitView != nullptr) {
            const QPoint center =
                m_battleView->m_portraitView->mapToGlobal(
                    m_battleView->m_portraitView->rect().center());
            playerArea.insert(QStringLiteral("cx"), center.x());
            playerArea.insert(QStringLiteral("cy"), center.y());
        }
        battle.insert(QStringLiteral("playerArea"), playerArea);

        QJsonObject piles;
        piles.insert(QStringLiteral("draw"), globalRect(m_battleView->m_drawPileButton));
        piles.insert(QStringLiteral("discard"), globalRect(m_battleView->m_discardPileButton));
        battle.insert(QStringLiteral("piles"), piles);
        ui.insert(QStringLiteral("battle"), battle);
    }

    if (page == QStringLiteral("reward") && m_rewardView != nullptr) {
        QJsonObject reward;
        QJsonArray items;
        const QVector<RewardViewModel::RewardOffer> *offers =
            m_rewardViewModel != nullptr ? &m_rewardViewModel->offers() : nullptr;
        for (int i = 0; i < m_rewardView->m_rewardSlots.size(); ++i) {
            QPushButton *slot = m_rewardView->m_rewardSlots.at(i);
            if (slot == nullptr || !slot->isVisible()) {
                continue;
            }
            const int typeIndex = slot->property("rewardType").toInt();
            QJsonObject entry = globalRect(slot);
            entry.insert(QStringLiteral("index"), i);
            QString kind = QStringLiteral("gold");
            QString itemId;
            if (typeIndex >= 0 && typeIndex <= 3) {
                const auto type = static_cast<RewardViewModel::RewardType>(typeIndex);
                kind = rewardKindName(type);
                if (offers != nullptr) {
                    for (const RewardViewModel::RewardOffer &offer : *offers) {
                        if (offer.type == type && !offer.itemId.isEmpty()) {
                            itemId = offer.itemId;
                            break;
                        }
                    }
                }
            }
            entry.insert(QStringLiteral("kind"), kind);
            entry.insert(QStringLiteral("itemId"), itemId);
            entry.insert(QStringLiteral("text"), slot->text());
            items.append(entry);
        }
        reward.insert(QStringLiteral("items"), items);
        reward.insert(QStringLiteral("back"), globalRect(m_rewardView->m_backButton));
        ui.insert(QStringLiteral("reward"), reward);
    }

    if (page == QStringLiteral("shop") && m_shopView != nullptr) {
        QJsonObject shop;
        const auto collectSlots = [](const QVector<QPushButton *> &buttons,
                                     const QVector<QLabel *> &costLabels,
                                     const QString &kind,
                                     const QVector<ShopViewModel::ShopSlot> *slotList) {
            QJsonArray array;
            for (int i = 0; i < buttons.size(); ++i) {
                QPushButton *button = buttons.at(i);
                if (button == nullptr || !button->isVisible()) {
                    continue;
                }
                QJsonObject entry;
                const QPoint topLeft = button->mapToGlobal(QPoint(0, 0));
                entry.insert(QStringLiteral("index"), i);
                entry.insert(QStringLiteral("kind"), kind);
                entry.insert(QStringLiteral("cx"), topLeft.x() + button->width() / 2);
                entry.insert(QStringLiteral("cy"), topLeft.y() + button->height() / 2);
                entry.insert(QStringLiteral("w"), button->width());
                entry.insert(QStringLiteral("h"), button->height());
                entry.insert(QStringLiteral("enabled"), button->isEnabled());
                QString itemId;
                int price = 0;
                bool sold = false;
                if (slotList != nullptr && i < slotList->size()) {
                    itemId = slotList->at(i).itemId;
                    price = slotList->at(i).price;
                    sold = slotList->at(i).sold;
                }
                entry.insert(QStringLiteral("itemId"), itemId);
                entry.insert(QStringLiteral("price"), price);
                entry.insert(QStringLiteral("sold"), sold);
                entry.insert(QStringLiteral("text"), button->text());
                Q_UNUSED(costLabels);
                array.append(entry);
            }
            return array;
        };
        QVector<ShopViewModel::ShopSlot> cardSlots;
        QVector<ShopViewModel::ShopSlot> relicSlots;
        QVector<ShopViewModel::ShopSlot> potionSlots;
        if (m_shopViewModel != nullptr) {
            cardSlots = m_shopViewModel->cardSlots();
            relicSlots = m_shopViewModel->relicSlots();
            potionSlots = m_shopViewModel->potionSlots();
        }
        shop.insert(QStringLiteral("cards"),
                    collectSlots(m_shopView->m_cardButtons, m_shopView->m_cardCostLabels,
                                 QStringLiteral("card"), &cardSlots));
        shop.insert(QStringLiteral("relics"),
                    collectSlots(m_shopView->m_relicButtons, m_shopView->m_relicCostLabels,
                                 QStringLiteral("relic"), &relicSlots));
        shop.insert(QStringLiteral("potions"),
                    collectSlots(m_shopView->m_potionButtons, m_shopView->m_potionCostLabels,
                                 QStringLiteral("potion"), &potionSlots));
        QJsonObject deleteCard = globalRect(m_shopView->m_deleteCardButton);
        deleteCard.insert(QStringLiteral("enabled"),
                          m_shopView->m_deleteCardButton != nullptr
                              && m_shopView->m_deleteCardButton->isEnabled());
        shop.insert(QStringLiteral("deleteCard"), deleteCard);
        shop.insert(QStringLiteral("leave"), globalRect(m_shopView->m_leaveButton));
        ui.insert(QStringLiteral("shop"), shop);
    }

    if (page == QStringLiteral("campfire") && m_campfireView != nullptr) {
        QJsonObject campfire;
        campfire.insert(QStringLiteral("rest"), globalRect(m_campfireView->m_restButton));
        QJsonObject upgrade = globalRect(m_campfireView->m_upgradeButton);
        upgrade.insert(QStringLiteral("enabled"),
                       m_campfireView->m_upgradeButton != nullptr
                           && m_campfireView->m_upgradeButton->isEnabled());
        campfire.insert(QStringLiteral("upgrade"), upgrade);
        ui.insert(QStringLiteral("campfire"), campfire);
    }

    if (page == QStringLiteral("event") && m_eventView != nullptr) {
        QJsonObject event;
        QJsonArray options;
        for (int i = 0; i < m_eventView->m_optionButtons.size(); ++i) {
            QPushButton *button = m_eventView->m_optionButtons.at(i);
            if (button == nullptr || !button->isVisible()) {
                continue;
            }
            QJsonObject entry = globalRect(button);
            entry.insert(QStringLiteral("index"), i);
            entry.insert(QStringLiteral("text"), button->text());
            entry.insert(QStringLiteral("enabled"), button->isEnabled());
            options.append(entry);
        }
        event.insert(QStringLiteral("options"), options);
        event.insert(QStringLiteral("exit"), globalRect(m_eventView->m_exitButton));
        ui.insert(QStringLiteral("event"), event);
    }

    if (page == QStringLiteral("settlement")) {
        QJsonObject settlement;
        settlement.insert(QStringLiteral("return"), globalRect(m_menuReturnButton));
        ui.insert(QStringLiteral("settlement"), settlement);
    }

    if (page == QStringLiteral("death") && m_deathView != nullptr) {
        QJsonObject death;
        death.insert(QStringLiteral("return"), globalRect(m_deathView->m_menuButton));
        ui.insert(QStringLiteral("death"), death);
    }

    if (page == QStringLiteral("card_collection") && m_cardCollectionView != nullptr) {
        QJsonObject collection;
        QJsonArray cards;
        for (int i = 0; i < m_cardCollectionView->m_cardSlots.size(); ++i) {
            QPushButton *slot = m_cardCollectionView->m_cardSlots.at(i);
            if (slot == nullptr || !slot->isVisible()) {
                continue;
            }
            QJsonObject entry = globalRect(slot);
            entry.insert(QStringLiteral("index"), i);
            entry.insert(QStringLiteral("deckIndex"), slot->property("deckIndex").toInt());
            entry.insert(QStringLiteral("cardId"), slot->property("cardId").toString());
            entry.insert(QStringLiteral("text"), slot->text());
            entry.insert(QStringLiteral("enabled"), slot->isEnabled());
            cards.append(entry);
        }
        collection.insert(QStringLiteral("cards"), cards);
        collection.insert(QStringLiteral("exit"),
                          globalRect(m_cardCollectionView->m_exitButton));
        collection.insert(QStringLiteral("selectionMode"),
                          m_cardCollectionView->m_selectionMode);
        ui.insert(QStringLiteral("card_collection"), collection);
    }

    return ui;
}

void MainWindow::qaFlush()
{
    QaProbe &probe = QaProbe::instance();
    if (!probe.active()) {
        return;
    }
    probe.writeState(qaBuildState());
    probe.writeUi(qaBuildUi());
}

void MainWindow::qaAfterNewGame()
{
    QaProbe &probe = QaProbe::instance();
    if (!probe.active() || m_gameManager == nullptr || m_gameManager->player() == nullptr) {
        return;
    }

    Player *player = m_gameManager->player();
    const QaConfig &config = probe.config();
    const QString character =
        m_gameManager->characterId().isEmpty() ? QStringLiteral("ironclad")
                                               : m_gameManager->characterId();
    const int seed = m_gameManager->mapManager() != nullptr
                         ? m_gameManager->mapManager()->mapSeed()
                         : -1;

    probe.onNewGame(character, seed);

    const QStringList startingRelics = player->relicIds();
    for (const QString &relicId : startingRelics) {
        probe.onRelicAdded(relicId, QStringLiteral("character"));
    }

    // --qa-deck: replace the starting deck, before relic grants (spec §10).
    if (!config.deck.isEmpty()) {
        CardDatabase::instance().load();
        player->clearDeck();
        QJsonArray cards;
        for (const QString &spec : config.deck) {
            QString cardId = spec;
            bool upgraded = false;
            const int colon = spec.lastIndexOf(QLatin1Char(':'));
            if (colon > 0) {
                const QString suffix = spec.mid(colon + 1);
                if (suffix == QStringLiteral("1") || suffix == QStringLiteral("true")) {
                    upgraded = true;
                    cardId = spec.left(colon);
                }
            }
            Card card = CardDatabase::instance().getCard(cardId);
            if (card.id().isEmpty()) {
                continue;
            }
            player->addCardToDeck(card);
            bool upgradedOk = false;
            if (upgraded) {
                upgradedOk = player->upgradeCard(player->deck().size() - 1);
            }
            QJsonObject cardJson;
            cardJson.insert(QStringLiteral("id"), cardId);
            cardJson.insert(QStringLiteral("upgraded"), upgradedOk);
            cards.append(cardJson);
        }
        QJsonObject payload;
        payload.insert(QStringLiteral("cards"), cards);
        payload.insert(QStringLiteral("source"), QStringLiteral("gm"));
        probe.event(QStringLiteral("deck_set"), payload);
    }

    // --qa-grant: registration through the real GameManager::addRelic path.
    for (const QString &relicId : config.grants) {
        const bool hadRelic = player->relicIds().contains(relicId);
        m_gameManager->addRelic(relicId);
        if (!hadRelic && player->relicIds().contains(relicId)) {
            probe.onRelicAdded(relicId, QStringLiteral("gm"));
        }
    }

    // --qa-potion: grant up to three potions (spec §10).
    if (!config.potions.isEmpty()) {
        int totalPotions = 0;
        const QHash<QString, int> counts = player->potionCounts();
        for (auto it = counts.constBegin(); it != counts.constEnd(); ++it) {
            totalPotions += it.value();
        }
        for (const QString &potionId : config.potions) {
            if (totalPotions >= 3) {
                break;
            }
            player->addPotion(potionId, 1);
            ++totalPotions;
            QJsonObject payload;
            payload.insert(QStringLiteral("potionId"), potionId);
            payload.insert(QStringLiteral("source"), QStringLiteral("gm"));
            probe.event(QStringLiteral("potion_granted"), payload);
        }
    }

    // --qa-hp: clamp to [1, maxHp] after grants (relics may change max HP).
    if (config.hp >= 0) {
        const int clamped = qBound(1, config.hp, player->maxHp());
        player->setCurrentHp(clamped);
    }

    if (m_mapViewModel != nullptr) {
        m_mapViewModel->refreshFromGameManager();
    }
    refreshPlayerPanel();
    refreshMapHud();
}
