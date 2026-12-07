#pragma once
#include <QHash>
#include <QMainWindow>
#include <QSet>
#include <memory>
#include <optional>
#include <string>
#include <thread>

#include "LiveFeed.h"
#include "Tracker.h"
#include "Watcher.h"

class CharacterStage;
class FileBrowser;
class HardwarePanel;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QSocketNotifier;
class QStackedWidget;
class QTextEdit;
class QTimer;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;
    // 탐색기로 그 폴더에 간다. 감시 폴더 안이면 감시는 그대로, 밖이면 그 폴더를 새로 감시한다 (섞는 방식)
    void navigate(const QString& path);

private slots:
    void onInotifyReady();

private:
    enum Page { PageBrowser = 0, PageLive = 1, PageChanges = 2 };
    QWidget* buildHeader();
    QWidget* buildSidebar();
    QWidget* buildBar();
    void showPage(int page);

    void chooseFolder();
    void goUp();
    void refreshAll();
    void openFile(const QString& path);
    void openFolder(const QString& path);  // 이 폴더를 새 감시 폴더로 (기준도 새로)
    bool watchFolder(const QString& canon);  // 크기 확인 후 openFolder. 너무 커서 안 하면 false
    void narrowWatch(const QString& here);   // 감시를 하위 폴더로 좁힌다 (그 안의 기준 · 변경사항 유지)
    void watchHere(const QString& here);     // "이 폴더 감시하기": 하위면 좁히고, 밖이면 새로 감시
    bool insideRoot(const QString& path) const;
    void rootRenamed(const QString& newRoot);  // 감시 폴더 이름이 바뀜: 새 이름으로 계속 감시
    void rootGone();                           // 감시 폴더가 지워짐 · 다른 곳으로 옮겨짐: 감시를 멈추고 알린다
    void toggleWatch();
    void startWatch();
    void stopWatch();
    bool attachWatcher();      // inotify 감시를 걸고 알림을 연결 (말풍선 · 새로고침 없이)
    void applyTrackignore();   // .trackignore가 바뀜: 새 목록으로 감시를 다시 걸고 기준도 새로
    bool watching() const { return watcher_.fd() >= 0; }
    void addEventRow(const FeedItem& item, qint64 when);
    void updateEventRow(QListWidgetItem* it, const FeedItem& item);
    QListWidgetItem* findEventRow(quint64 id) const;
    void applyFilter();  // 실시간 목록: 종류 거르기 + 검색어
    void applySearch();  // 검색어를 세 페이지 모두에 적용

    void refreshStatus();
    void showChangeDiff();
    void resetBaseline();
    // 기준 잡기는 따로 도는 스레드에서 (큰 폴더에서도 화면이 멈추지 않게). fresh = 폴더를 새로 열면서 잡는 것
    void startBaseline(bool fresh);
    void finishBaseline(Tracker::Baseline&& b, quint64 gen, qint64 started, bool fresh);
    void cancelBaseline();
    QString baselineProgressText() const;
    void showBaselineProgress();
    // 빼고 보는(무거운) 폴더 목록 창. 줄마다 "이 폴더도 감시하기"
    void showExcluded();
    void watchAlso(const QString& rel);
    void startSubBaseline();  // 다시 넣은 폴더(pendingSubs_)만 기준을 잡아 끼워 넣는다
    void finishSubBaseline(std::vector<std::pair<std::string, Tracker::Baseline>>&& res, quint64 gen);
    void renderDiff(const std::string& rel, char status, const std::optional<std::string>& before,
                    const std::optional<std::string>& after);
    void updateWatchButton();
    void updateRootLabel();

    Tracker tracker_;
    Watcher watcher_;
    LiveFeed feed_;
    QSocketNotifier* notifier_ = nullptr;
    QTimer* statusTimer_ = nullptr;
    QTimer* ignoreTimer_ = nullptr;  // .trackignore 저장은 이벤트가 몇 번 오니 모아서 한 번만 반영
    qint64 baseTime_ = 0;
    std::thread baseJob_;                          // 기준 잡는 스레드
    std::shared_ptr<Tracker::Progress> progress_;  // 그 진행 상황 (없으면 안 도는 중)
    quint64 jobGen_ = 0;                           // 늦게 끝난 옛 작업 결과를 버리려고 매번 올린다
    QTimer* progressTimer_ = nullptr;
    enum JobKind { JobNone, JobFresh, JobReset, JobSub };
    JobKind jobKind_ = JobNone;
    QStringList pendingSubs_;                    // 다시 넣었는데 아직 기준에 안 들어간 폴더
    QHash<QString, QStringList> alsoWatch_;      // 감시 폴더 → 다시 넣은 폴더 (그 폴더를 다시 열어도 유지, 앱 켜 둔 동안만)
    QSet<QString> deletedSinceBase_, recreated_;  // 지웠다 다시 만든 파일 표시용
    QHash<QString, char> lastChanges_;            // 기준 이후 바뀐 것 (탐색기 표시용)

    CharacterStage* stage_ = nullptr;
    HardwarePanel* hardware_ = nullptr;
    FileBrowser* browser_ = nullptr;
    QLineEdit* pathEdit_ = nullptr;
    QLineEdit* search_ = nullptr;
    QLabel* rootLabel_ = nullptr;
    QLabel* baseLabel_ = nullptr;
    QListWidget* quick_ = nullptr;
    QPushButton* upBtn_ = nullptr;
    QPushButton* watchBtn_ = nullptr;
    QPushButton* switchBtn_ = nullptr;  // 감시 밖을 볼 때만: "이 폴더 감시하기"
    QPushButton* segBrowser_ = nullptr;
    QPushButton* segLive_ = nullptr;
    QPushButton* segChanges_ = nullptr;
    QStackedWidget* pages_ = nullptr;     // 탐색기 / 실시간 목록 / 변경사항
    QStackedWidget* controls_ = nullptr;  // 오른쪽 위 버튼들 (페이지마다 다름)
    QComboBox* filter_ = nullptr;
    QListWidget* events_ = nullptr;
    QListWidget* changes_ = nullptr;
    QTextEdit* diffView_ = nullptr;
};
