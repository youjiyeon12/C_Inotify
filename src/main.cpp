#include <QApplication>
#include <QDir>
#include <QLibraryInfo>
#include <QLocale>
#include <QStandardPaths>
#include <QTranslator>

#include "Log.h"
#include "MainWindow.h"

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setApplicationName("부엉이 파일 지킴이");

    // 로그: ~/.local/state/inotify_tracker/tracker.log (감시하는 폴더에는 아무것도 쓰지 않으려고 밖에 둔다)
    // TRACKER_DEBUG=1 로 실행하면 이벤트 하나하나까지 남긴다
    QString stateDir = qEnvironmentVariable("XDG_STATE_HOME", QDir::homePath() + "/.local/state") + "/inotify_tracker";
    QDir().mkpath(stateDir);
    Log::instance().open((stateDir + "/tracker.log").toStdString());
    Log::instance().setDebug(qEnvironmentVariableIsSet("TRACKER_DEBUG"));

    // 폴더 고르기 · 알림 창 같은 Qt 기본 창도 한국어로 (qt6-translations-l10n 있으면)
    QTranslator qtKo;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    QString dir = QLibraryInfo::path(QLibraryInfo::TranslationsPath);
#else
    QString dir = QLibraryInfo::location(QLibraryInfo::TranslationsPath);
#endif
    QLocale::setDefault(QLocale(QLocale::Korean, QLocale::SouthKorea));  // 날짜 · 숫자도 한국어 형식
    if (qtKo.load(QLocale(QLocale::Korean, QLocale::SouthKorea), "qtbase", "_", dir)) app.installTranslator(&qtKo);

    MainWindow w;
    w.show();
    // ./inotify_tracker <폴더> → 그 폴더, 없으면 실행한 폴더에서 시작 (들어간 폴더를 감시)
    w.navigate(argc > 1 ? QString::fromLocal8Bit(argv[1]) : QDir::currentPath());
    return app.exec();
}
