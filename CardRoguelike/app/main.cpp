#include "views/main_window.h"

#include "character_factory.h"
#include "qa/qa_probe.h"

#include <QtCore/QCoreApplication>
#include <QtWidgets/QApplication>

int main(int argc, char *argv[])
{
    Q_INIT_RESOURCE(app);
    CharacterFactory::initialize();

    // QA arguments are parsed before QApplication (spec §1). A second pass after
    // QApplication re-reads them through Qt's unicode-safe argument list so that
    // non-ASCII --qa-dir paths survive on Windows; the pre-app parse still gates
    // whether the probe is enabled at all.
    const QaConfig preAppConfig = QaProbe::parseArgs(argc, argv);

    QApplication app(argc, argv);

    if (preAppConfig.enabled) {
        const QaConfig qaConfig = QaProbe::parseArguments(QCoreApplication::arguments());
        QaProbe::instance().initialize(qaConfig, argc, argv);
    }

    MainWindow window;
    window.show();

    if (QaProbe::instance().active()) {
        QaProbe::instance().markReady();
    }

    return app.exec();
}
