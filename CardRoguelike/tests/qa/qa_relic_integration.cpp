// QA L0/L1 relic integration probes (task-4, S4).
//
// Purpose: cover relic behaviours that the GUI driver cannot construct reliably
// (save/load paths, multi-hit pen_nib, second-combat accumulation). These tests
// use the real production APIs (GameManager / MapManager / BattleFSM /
// RelicManager) and follow the contract in _dh2-qa/docs/01-遗物测试契约-v0.1.md
// and the rulings in _dh2-qa/docs/05-S2口径确认记录.md.
//
// Rules:
//  - probes for S-01..S-05 and R-X-17 assert the contract's expected values.
//    They are normal assertions (no QEXPECT_FAIL / known failures).
//  - pen_nib counting, lizard_tail reload, and insect HP stay normal assertions.
//
// These are L1 code-level tests: they are NOT GUI evidence. Report tooling must
// label them "non-GUI".
#include <QtTest>

#include <QSignalSpy>
#include <QTemporaryFile>

#include "battle/data/card_database.h"
#include "battle/data/enemy_database.h"
#include "battle/data/relic_database.h"
#include "battle/entities/enemy.h"
#include "battle/entities/player.h"
#include "battle/logic/battlefsm.h"
#include "battle/logic/power_factory.h"
#include "battle/logic/relic_manager.h"
#include "character_factory.h"
#include "game_manager.h"
#include "map/map_manager.h"
#include "map/node_type.h"

namespace {

struct CombatEntry {
    int nodeX = -1;
    int nodeY = -1;
    int standX = -1;
    int standY = -1;
    NodeType type = NodeType::Empty;
};

bool isGridCell(int x, int y)
{
    return x >= 0 && x < 11 && y >= 0 && y < 11;
}

bool findCombatNode(GameManager &gameManager, bool eliteOnly, CombatEntry *entry)
{
    MapManager *map = gameManager.mapManager();
    if (map == nullptr || entry == nullptr) {
        return false;
    }

    static const int dx[4] = {1, -1, 0, 0};
    static const int dy[4] = {0, 0, 1, -1};
    for (int y = 0; y < 11; ++y) {
        for (int x = 0; x < 11; ++x) {
            const NodeType type = map->nodeType(x, y);
            const bool combat = type == NodeType::NormalEnemy || type == NodeType::Elite
                                || type == NodeType::Boss;
            if (!combat || (eliteOnly && type != NodeType::Elite)) {
                continue;
            }
            for (int i = 0; i < 4; ++i) {
                const int standX = x + dx[i];
                const int standY = y + dy[i];
                if (!isGridCell(standX, standY)) {
                    continue;
                }
                entry->nodeX = x;
                entry->nodeY = y;
                entry->standX = standX;
                entry->standY = standY;
                entry->type = type;
                return true;
            }
        }
    }
    return false;
}

// Places the player next to the node and walks into it. This runs the real
// GameManager::movePlayer -> prepareCombatEncounter path, so the encounter is
// populated but combat is not started yet (startCombat is called separately so
// probes can inspect the pre-combat encounter if needed).
bool enterCombatNode(GameManager &gameManager, const CombatEntry &entry)
{
    MapManager *map = gameManager.mapManager();
    if (map == nullptr) {
        return false;
    }
    map->setPlayerPosition(entry.standX, entry.standY);
    if (!map->canMoveTo(entry.nodeX, entry.nodeY)) {
        return false;
    }
    gameManager.movePlayer(entry.nodeX, entry.nodeY);
    return !gameManager.currentEncounterEnemies().isEmpty();
}

bool findSeedWithElite(int *seed, CombatEntry *entry)
{
    for (int candidate = 1; candidate <= 100; ++candidate) {
        GameManager probe;
        probe.startNewGame(QStringLiteral("ironclad"), candidate);
        if (findCombatNode(probe, true, entry)) {
            *seed = candidate;
            return true;
        }
    }
    return false;
}

void makeEnemySurvivable(Enemy *enemy)
{
    if (enemy == nullptr) {
        return;
    }
    enemy->setMaxHp(100000);
    enemy->healToFull();
}

} // namespace

class QaRelicIntegration : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        CharacterFactory::initialize();
        CardDatabase::instance().load();
        EnemyDatabase::instance().load();
        RelicDatabase::instance().load();
    }

    // R-MB-01/R-MB-06 / 05 Q9 -> S-01 suspected defect probe (expected failure).
    void marbleBag_appliesVulnerableToEnemiesNotPlayer()
    {
        GameManager gameManager;
        gameManager.startNewGame(QStringLiteral("ironclad"), 99);
        gameManager.addRelic(QStringLiteral("marble_bag"));
        QVERIFY(gameManager.player()->hasRelic(QStringLiteral("marble_bag")));

        CombatEntry entry;
        QVERIFY(findCombatNode(gameManager, false, &entry));
        QVERIFY(enterCombatNode(gameManager, entry));
        gameManager.startCombat();

        BattleFSM *fsm = gameManager.battleFsm();
        QVERIFY(fsm != nullptr);
        QVERIFY(!fsm->enemies().isEmpty());

        bool allEnemiesVulnerable = true;
        for (Enemy *enemy : fsm->enemies()) {
            if (enemy == nullptr || !enemy->hasPower(QStringLiteral("vulnerable"))) {
                allEnemiesVulnerable = false;
            }
        }
        const bool playerVulnerable = gameManager.player()->hasPower(QStringLiteral("vulnerable"));
        const bool requirementMet = allEnemiesVulnerable && !playerVulnerable;
        qWarning("S-01 probe actual: enemiesVulnerable=%d playerVulnerable=%d",
                 allEnemiesVulnerable ? 1 : 0, playerVulnerable ? 1 : 0);

        QVERIFY(requirementMet);

        gameManager.finishCombat(true);
    }

    // R-PB-01/R-PB-02 / 05 Q12 area -> S-02 suspected defect probe (expected failure).
    void preparedBackpack_drawsSevenCardOpeningHand()
    {
        GameManager gameManager;
        gameManager.startNewGame(QStringLiteral("ironclad"), 99);
        gameManager.addRelic(QStringLiteral("prepared_backpack"));
        QVERIFY(gameManager.player()->hasRelic(QStringLiteral("prepared_backpack")));

        CombatEntry entry;
        QVERIFY(findCombatNode(gameManager, false, &entry));
        QVERIFY(enterCombatNode(gameManager, entry));
        gameManager.startCombat();

        BattleFSM *fsm = gameManager.battleFsm();
        QVERIFY(fsm != nullptr);
        const int handSize = fsm->hand().size();
        const int drawPile = fsm->drawPileCount();
        qWarning("S-02 probe actual: hand=%d drawPile=%d (expected 7/3)", handSize, drawPile);

        QVERIFY(handSize == 7 && drawPile == 3);

        gameManager.finishCombat(true);
    }

    // R-VJ-01/R-VJ-02 / 05 Q2 -> first combat is a normal assertion (PASS),
    // second combat is the S-03 suspected defect probe (expected failure).
    void vajra_strengthDoesNotAccumulateAcrossCombats()
    {
        GameManager gameManager;
        gameManager.startNewGame(QStringLiteral("ironclad"), 99);
        gameManager.addRelic(QStringLiteral("vajra"));
        QVERIFY(gameManager.player()->hasRelic(QStringLiteral("vajra")));

        CombatEntry entry;
        QVERIFY(findCombatNode(gameManager, false, &entry));
        QVERIFY(enterCombatNode(gameManager, entry));
        gameManager.startCombat();
        QCOMPARE(gameManager.player()->strength(), 1);
        gameManager.finishCombat(true);

        // Walk into (an)other combat node; the same node can be re-entered because
        // it is only marked explored by the reward flow.
        QVERIFY(enterCombatNode(gameManager, entry));
        gameManager.startCombat();
        const int secondCombatStrength = gameManager.player()->strength();
        qWarning("S-03 probe actual: second combat strength=%d (expected 1)", secondCombatStrength);

        QCOMPARE(secondCombatStrength, 1);

        gameManager.finishCombat(true);
    }

    // Same combat-power reset as vajra, for dexterity (smooth_stone).
    void smoothStone_dexterityDoesNotAccumulateAcrossCombats()
    {
        GameManager gameManager;
        gameManager.startNewGame(QStringLiteral("ironclad"), 99);
        gameManager.addRelic(QStringLiteral("smooth_stone"));
        QVERIFY(gameManager.player()->hasRelic(QStringLiteral("smooth_stone")));

        CombatEntry entry;
        QVERIFY(findCombatNode(gameManager, false, &entry));
        QVERIFY(enterCombatNode(gameManager, entry));
        gameManager.startCombat();
        QCOMPARE(gameManager.player()->dexterity(), 1);
        gameManager.finishCombat(true);

        QVERIFY(enterCombatNode(gameManager, entry));
        gameManager.startCombat();
        QCOMPARE(gameManager.player()->dexterity(), 1);
        gameManager.finishCombat(true);
    }

    // R-PN-01/R-PN-02: normal assertions, expected to PASS.
    // 9 strikes -> defend (skill, must not advance the counter) -> 10th strike is
    // doubled (12) -> 11th strike is normal (6).
    void penNib_tenthAttackDoublesExactlyOnce()
    {
        GameManager gameManager;
        gameManager.startNewGame(QStringLiteral("ironclad"), 7);
        gameManager.addRelic(QStringLiteral("pen_nib"));

        CombatEntry entry;
        QVERIFY(findCombatNode(gameManager, false, &entry));
        QVERIFY(enterCombatNode(gameManager, entry));
        gameManager.startCombat();

        BattleFSM *fsm = gameManager.battleFsm();
        QVERIFY(fsm != nullptr);
        QVERIFY(!fsm->enemies().isEmpty());
        Enemy *enemy = fsm->enemies().first();
        QVERIFY(enemy != nullptr);
        makeEnemySurvivable(enemy);

        const Card strike = CardDatabase::instance().getCard(QStringLiteral("strike"));
        const Card defend = CardDatabase::instance().getCard(QStringLiteral("defend"));
        QVERIFY(!strike.id().isEmpty());
        QVERIFY(!defend.id().isEmpty());

        fsm->gainEnergy(1000);

        QVector<int> strikeDamages;
        for (int i = 0; i < 9; ++i) {
            fsm->addCardToHand(strike);
            const int hpBefore = enemy->currentHp();
            const PlayResult result = fsm->playCard(strike, enemy);
            QVERIFY(result.ok);
            strikeDamages.append(hpBefore - enemy->currentHp());
        }
        for (int damage : strikeDamages) {
            QCOMPARE(damage, 6);
        }

        // Interleaved Skill must not advance the "every 10th Attack" counter.
        fsm->addCardToHand(defend);
        QVERIFY(fsm->playCard(defend, gameManager.player()).ok);
        QCOMPARE(gameManager.relicManager()->penNibAttackCount(), 9);

        fsm->addCardToHand(strike);
        int hpBefore = enemy->currentHp();
        QVERIFY(fsm->playCard(strike, enemy).ok);
        const int tenthDamage = hpBefore - enemy->currentHp();
        QCOMPARE(tenthDamage, 12);
        QCOMPARE(gameManager.relicManager()->penNibAttackCount(), 10);
        QVERIFY(!gameManager.player()->penNibDoubleReady());

        fsm->addCardToHand(strike);
        hpBefore = enemy->currentHp();
        QVERIFY(fsm->playCard(strike, enemy).ok);
        const int eleventhDamage = hpBefore - enemy->currentHp();
        QCOMPARE(eleventhDamage, 6);
        QCOMPARE(gameManager.relicManager()->penNibAttackCount(), 11);

        gameManager.finishCombat(true);
    }

    // R-PN-03 / 05 Q4 -> S-04 suspected defect probe (expected failure).
    // Requirement: every damage instance of the 10th Attack card is doubled
    // (Twin Strike: 10 + 10 = 20). Actual: only the first instance is doubled
    // (10 + 5 = 15).
    void penNib_multiHitDoublesEveryInstance()
    {
        GameManager gameManager;
        gameManager.startNewGame(QStringLiteral("ironclad"), 7);
        gameManager.addRelic(QStringLiteral("pen_nib"));

        CombatEntry entry;
        QVERIFY(findCombatNode(gameManager, false, &entry));
        QVERIFY(enterCombatNode(gameManager, entry));
        gameManager.startCombat();

        BattleFSM *fsm = gameManager.battleFsm();
        QVERIFY(fsm != nullptr);
        QVERIFY(!fsm->enemies().isEmpty());
        Enemy *enemy = fsm->enemies().first();
        QVERIFY(enemy != nullptr);
        makeEnemySurvivable(enemy);

        const Card strike = CardDatabase::instance().getCard(QStringLiteral("strike"));
        const Card twinStrike = CardDatabase::instance().getCard(QStringLiteral("twin_strike"));
        QVERIFY(!strike.id().isEmpty());
        QVERIFY(!twinStrike.id().isEmpty());
        QCOMPARE(static_cast<int>(twinStrike.effects().size()), 2);

        fsm->gainEnergy(1000);
        for (int i = 0; i < 9; ++i) {
            fsm->addCardToHand(strike);
            QVERIFY(fsm->playCard(strike, enemy).ok);
        }

        fsm->addCardToHand(twinStrike);
        const int hpBefore = enemy->currentHp();
        QVERIFY(fsm->playCard(twinStrike, enemy).ok);
        const int tenthAttackDamage = hpBefore - enemy->currentHp();
        qWarning("S-04 probe actual: 10th Attack (twin_strike 5+5) total damage=%d (expected 20)",
                 tenthAttackDamage);

        QCOMPARE(tenthAttackDamage, 20);

        gameManager.finishCombat(true);
    }

    // R-OC-05 / R-SAVE-01 / 05 Q12 -> S-05 suspected defect probe (expected failure).
    void oldCoin_reloadDoesNotReplayPickup()
    {
        GameManager gameManager;
        gameManager.startNewGame(QStringLiteral("ironclad"), 123);
        gameManager.addRelic(QStringLiteral("old_coin"));
        QCOMPARE(gameManager.player()->gold(), 399);

        QTemporaryFile tempFile;
        QVERIFY(tempFile.open());
        tempFile.close();
        gameManager.saveGame(tempFile.fileName());

        GameManager loaded;
        loaded.startNewGame(QStringLiteral("ironclad"), 0);
        QVERIFY(loaded.loadGame(tempFile.fileName()));
        QVERIFY(loaded.player()->relicIds().contains(QStringLiteral("old_coin")));
        QCOMPARE(loaded.player()->relicIds().count(QStringLiteral("old_coin")), 1);

        const int goldAfterLoad = loaded.player()->gold();
        qWarning("S-05 probe actual: gold after reload=%d (expected 399, saved 399)", goldAfterLoad);
        QCOMPARE(goldAfterLoad, 399);
    }

    // Loading must rebuild non-pickup triggers: vajra still grants strength and
    // burning_blood still heals when the loaded fight ends.
    void reloadedRelics_stillTriggerAfterLoad()
    {
        GameManager gameManager;
        gameManager.startNewGame(QStringLiteral("ironclad"), 77);
        gameManager.addRelic(QStringLiteral("vajra"));
        Player *player = gameManager.player();
        QVERIFY(player != nullptr);
        player->takeDirectDamage(20);
        const int savedHp = player->currentHp();
        QCOMPARE(player->gold(), 99);

        QTemporaryFile tempFile;
        QVERIFY(tempFile.open());
        tempFile.close();
        gameManager.saveGame(tempFile.fileName());

        GameManager loaded;
        loaded.startNewGame(QStringLiteral("ironclad"), 0);
        QVERIFY(loaded.loadGame(tempFile.fileName()));
        QCOMPARE(loaded.player()->gold(), 99);
        QCOMPARE(loaded.player()->currentHp(), savedHp);
        QVERIFY(loaded.relicManager()->isRegistered(QStringLiteral("burning_blood")));
        QVERIFY(loaded.relicManager()->isRegistered(QStringLiteral("vajra")));

        CombatEntry entry;
        QVERIFY(findCombatNode(loaded, false, &entry));
        QVERIFY(enterCombatNode(loaded, entry));
        loaded.startCombat();
        QCOMPARE(loaded.player()->strength(), 1);

        const int hpBeforeEnd = loaded.player()->currentHp();
        loaded.finishCombat(true);
        QCOMPARE(loaded.player()->currentHp(), qMin(loaded.player()->maxHp(), hpBeforeEnd + 6));
        QCOMPARE(loaded.player()->strength(), 0);
    }

    // R-LT-06 / R-SAVE-02: normal assertions, expected to PASS.
    void lizardTail_consumedRelicDoesNotReappearAfterReload()
    {
        GameManager gameManager;
        gameManager.startNewGame(QStringLiteral("ironclad"), 321);
        gameManager.addRelic(QStringLiteral("lizard_tail"));
        Player *player = gameManager.player();
        QVERIFY(player != nullptr);
        QVERIFY(player->hasRelic(QStringLiteral("lizard_tail")));
        player->healToFull();
        player->takeDirectDamage(player->maxHp());
        QCOMPARE(player->currentHp(), 40);
        QVERIFY(!player->hasRelic(QStringLiteral("lizard_tail")));
        QVERIFY(!gameManager.relicManager()->isRegistered(QStringLiteral("lizard_tail")));

        QTemporaryFile tempFile;
        QVERIFY(tempFile.open());
        tempFile.close();
        gameManager.saveGame(tempFile.fileName());

        GameManager loaded;
        loaded.startNewGame(QStringLiteral("ironclad"), 0);
        QVERIFY(loaded.loadGame(tempFile.fileName()));
        QVERIFY(!loaded.player()->hasRelic(QStringLiteral("lizard_tail")));
        QVERIFY(!loaded.relicManager()->isRegistered(QStringLiteral("lizard_tail")));
        QCOMPARE(loaded.player()->currentHp(), 40);
    }

    // R-IP-01/R-IP-02 / 05 Q5: normal assertion if the integration path is
    // constructible; otherwise QSKIP as BLOCKED (never faked).
    void insectPreservedSpecimen_reducesEliteMaxHp()
    {
        int seed = 0;
        CombatEntry eliteEntry;
        if (!findSeedWithElite(&seed, &eliteEntry)) {
            QSKIP("BLOCKED: no Elite node found in seeds 1..100 (cannot construct integration path)");
        }
        qWarning("insect probe seed=%d elite node=(%d,%d) type=Elite", seed, eliteEntry.nodeX,
                 eliteEntry.nodeY);

        QVector<QPair<QString, int>> baseline;
        {
            GameManager gameManager;
            gameManager.startNewGame(QStringLiteral("ironclad"), seed);
            QVERIFY(enterCombatNode(gameManager, eliteEntry));
            for (Enemy *enemy : gameManager.currentEncounterEnemies()) {
                if (enemy != nullptr) {
                    baseline.append(qMakePair(enemy->enemyId(), enemy->maxHp()));
                }
            }
            gameManager.startCombat();
            gameManager.finishCombat(true);
        }
        QVERIFY(!baseline.isEmpty());

        QVector<QPair<QString, int>> withRelic;
        QVector<int> hpAfterRelic;
        {
            GameManager gameManager;
            gameManager.startNewGame(QStringLiteral("ironclad"), seed);
            gameManager.addRelic(QStringLiteral("insect_preserved_specimen"));
            QVERIFY(gameManager.player()->hasRelic(QStringLiteral("insect_preserved_specimen")));
            QVERIFY(enterCombatNode(gameManager, eliteEntry));
            for (Enemy *enemy : gameManager.currentEncounterEnemies()) {
                if (enemy != nullptr) {
                    withRelic.append(qMakePair(enemy->enemyId(), enemy->maxHp()));
                    hpAfterRelic.append(enemy->currentHp());
                }
            }
            gameManager.startCombat();
            gameManager.finishCombat(true);
        }

        QCOMPARE(withRelic.size(), baseline.size());
        for (int i = 0; i < baseline.size(); ++i) {
            QCOMPARE(withRelic.at(i).first, baseline.at(i).first);
            QCOMPARE(withRelic.at(i).second, baseline.at(i).second * 75 / 100);
            QCOMPARE(hpAfterRelic.at(i), withRelic.at(i).second);
        }
    }

    // R-X-17: player HP hits 0 during their own turn. End Turn and further plays
    // must not crash, and combatEnded(false) is emitted exactly once.
    void playerDeathInOwnTurn_endsCombatWithoutCrash()
    {
        const Card strike = CardDatabase::instance().getCard(QStringLiteral("strike"));
        QVERIFY(!strike.id().isEmpty());

        {
            Player player;
            player.setMaxHp(2);
            player.healToFull();

            Enemy enemy;
            const EnemyData *data = EnemyDatabase::instance().getEnemy(QStringLiteral("cultist"));
            QVERIFY(data != nullptr);
            enemy.loadFromData(*data);
            enemy.setMaxHp(30);
            enemy.healToFull();

            BattleFSM fsm;
            QSignalSpy endedSpy(&fsm, &BattleFSM::combatEnded);
            fsm.startCombat(&player, QVector<Enemy *>{&enemy});
            QCOMPARE(fsm.battleState(), BattleState::PlayerTurn);

            player.takeDirectDamage(2);
            QCOMPARE(player.currentHp(), 0);
            fsm.playerEndTurn();

            QCOMPARE(fsm.battleState(), BattleState::Ended);
            QCOMPARE(endedSpy.count(), 1);
            QCOMPARE(endedSpy.at(0).at(0).toBool(), false);

            fsm.addCardToHand(strike);
            QVERIFY(!fsm.playCard(strike, &enemy).ok);
            fsm.playerEndTurn();
            QCOMPARE(endedSpy.count(), 1);
        }

        {
            Player player;
            player.setMaxHp(3);
            player.healToFull();

            Enemy enemy;
            const EnemyData *data = EnemyDatabase::instance().getEnemy(QStringLiteral("cultist"));
            QVERIFY(data != nullptr);
            enemy.loadFromData(*data);
            enemy.setMaxHp(40);
            enemy.healToFull();
            enemy.addPower(PowerFactory::createPower(QStringLiteral("sharp_hide"), 3, -1));
            QCOMPARE(enemy.getPowerValue(QStringLiteral("sharp_hide")), 3);

            BattleFSM fsm;
            QSignalSpy endedSpy(&fsm, &BattleFSM::combatEnded);
            fsm.startCombat(&player, QVector<Enemy *>{&enemy});
            QCOMPARE(fsm.battleState(), BattleState::PlayerTurn);

            fsm.gainEnergy(5);
            fsm.addCardToHand(strike);
            const PlayResult played = fsm.playCard(strike, &enemy);
            QVERIFY(played.ok);
            QCOMPARE(player.currentHp(), 0);
            QCOMPARE(fsm.battleState(), BattleState::Ended);
            QCOMPARE(endedSpy.count(), 1);
            QCOMPARE(endedSpy.at(0).at(0).toBool(), false);

            fsm.addCardToHand(strike);
            QVERIFY(!fsm.playCard(strike, &enemy).ok);
            fsm.playerEndTurn();
            QCOMPARE(fsm.battleState(), BattleState::Ended);
            QCOMPARE(endedSpy.count(), 1);
        }
    }
};

int runQaRelicIntegrationTests(int argc, char *argv[])
{
    QaRelicIntegration tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "qa_relic_integration.moc"
