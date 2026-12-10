#include <QtCore/QByteArray>
#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QString>
#include <QtCore/QVector>

#include <vector>

int runSkeletonTests(int argc, char *argv[]);
int runMapShrinkTests(int argc, char *argv[]);
int runCombatTests(int argc, char *argv[]);
int runNodeTests(int argc, char *argv[]);
int runGameManagerTests(int argc, char *argv[]);
int runRelicTests(int argc, char *argv[]);
int runIntegrationTests(int argc, char *argv[]);
int runEnemyTests(int argc, char *argv[]);
int runCardTextTests(int argc, char *argv[]);
int runQaRelicIntegrationTests(int argc, char *argv[]);

namespace {

// QA infrastructure (see _dh2-qa/docs/02-QA接口规格-v0.1.md): every suite runs
// its own QTest::qExec, and QTestLog truncates a shared "-o" file per suite.
// Write one log file per suite instead, so regression evidence is complete.
// Set QA_TEST_LOG_DIR to choose the output directory; defaults to the exe dir.
QVector<QByteArray> g_argStorage;
std::vector<char *> g_argv;

void prepareSuiteArgs(const QString &suiteName)
{
    g_argStorage.clear();
    g_argv.clear();

    QString logDir = qEnvironmentVariable("QA_TEST_LOG_DIR");
    if (logDir.isEmpty()) {
        logDir = QCoreApplication::applicationDirPath();
    }
    QDir().mkpath(logDir);

    g_argStorage.append(QByteArray("CardRoguelikeTests"));
    g_argStorage.append(QByteArray("-o"));
    g_argStorage.append(
        (logDir + QLatin1Char('/') + suiteName + QStringLiteral(".txt,txt")).toLocal8Bit());

    for (QByteArray &arg : g_argStorage) {
        g_argv.push_back(arg.data());
    }
}

int suiteArgc()
{
    return static_cast<int>(g_argv.size());
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    struct Suite {
        const char *name;
        int (*runner)(int, char **);
    };
    const Suite suites[] = {
        {"skeleton", runSkeletonTests},
        {"map_shrink", runMapShrinkTests},
        {"combat", runCombatTests},
        {"nodes", runNodeTests},
        {"game_manager", runGameManagerTests},
        {"relics", runRelicTests},
        {"integration", runIntegrationTests},
        {"enemies", runEnemyTests},
        {"card_text", runCardTextTests},
        {"qa_relics", runQaRelicIntegrationTests},
    };

    int status = 0;
    for (const Suite &suite : suites) {
        prepareSuiteArgs(QString::fromLatin1(suite.name));
        status |= suite.runner(suiteArgc(), g_argv.data());
    }
    return status;
}
